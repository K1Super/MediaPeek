// 视频编辑探针生命周期：延迟调度、可取消工作线程与结果应用。
// 与裁剪/导出逻辑分离，避免主控制器继续膨胀。

#include "ui/video_edit/video_edit_controller.h"

#include <chrono>
#include <mutex>
#include <utility>

#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/perf.h"
#include "foundation/diagnostics/perf_log.h"
#include "ui/session/media_session.h"
#include "ui/video/video_presenter.h"

namespace mediapeek {

void VideoEditController::OnMediaOpened() {
    if (!session_.CurrentIsVideo() || session_.current_path().empty()) {
        OnMediaCleared();
        return;
    }
    currentPath_ = session_.current_path();
    ++generation_;
    ResetSessionState();
    probe_ = {};
    probeReady_ = false;
    if (VideoPresenter* video = session_.video()) {
        // 显示尺寸优先由 mpv 观察属性提供；探针延迟执行，避免与首帧解码争用。
        video->SetSourceDisplaySize(0, 0);
        video->ClearPlaybackRange();
        video->SetCropCanvas(false);
    }
    QueueProbe(currentPath_, generation_, 800);
    RequestRender();
}

void VideoEditController::OnMediaCleared() {
    ++generation_;
    currentPath_.clear();
    if (probeContext_) {
        std::lock_guard<std::mutex> lock(probeContext_->requestMutex);
        if (probeContext_->activeCancel) {
            probeContext_->activeCancel->store(true);
        }
        if (probeContext_->request) {
            probeContext_->request->cancel->store(true);
            probeContext_->request.reset();
        }
    }
    if (VideoPresenter* video = session_.video()) {
        video->SetCropCanvas(false);
    }
    ResetSessionState();
    probe_ = {};
    probeReady_ = false;
    RequestRender();
}

void VideoEditController::QueueProbe(const std::wstring& path, uint64_t generation,
                                     uint64_t delayMs) {
    if (!probeContext_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(probeContext_->requestMutex);
        if (probeContext_->activeCancel) {
            probeContext_->activeCancel->store(true);
        }
        if (probeContext_->request) {
            probeContext_->request->cancel->store(true);
        }
        ProbeRequest request;
        request.path = path;
        request.generation = generation;
        request.readyAt = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(delayMs);
        request.cancel = std::make_shared<std::atomic<bool>>(false);
        probeContext_->request = std::move(request);
    }
    probeContext_->requestCv.notify_one();
}

void VideoEditController::ProbeWorker(std::shared_ptr<ProbeContext> context) {
    while (!context->stop.load()) {
        ProbeRequest request;
        {
            std::unique_lock<std::mutex> lock(context->requestMutex);
            for (;;) {
                if (context->stop.load()) {
                    break;
                }
                if (!context->request) {
                    context->requestCv.wait_for(lock, std::chrono::milliseconds(50));
                    continue;
                }
                const auto readyAt = context->request->readyAt;
                if (std::chrono::steady_clock::now() < readyAt) {
                    context->requestCv.wait_until(lock, readyAt, [&context, readyAt] {
                        return context->stop.load() || !context->request ||
                               context->request->readyAt != readyAt;
                    });
                    continue;
                }
                request = std::move(*context->request);
                context->request.reset();
                break;
            }
            if (context->stop.load()) {
                break;
            }
        }
        if (!request.cancel || request.cancel->load()) {
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(context->requestMutex);
            context->activeCancel = request.cancel;
        }
        if (request.cancel->load()) {
            std::lock_guard<std::mutex> lock(context->requestMutex);
            if (context->activeCancel == request.cancel) {
                context->activeCancel.reset();
            }
            continue;
        }
        VideoProbeInfo result;
        std::wstring error;
        Stopwatch probeStopwatch;
        ProbeVideoFile(request.path, request.generation, result, error, request.cancel.get());
        PerfLogTagged("probe_ms", request.generation, probeStopwatch.ElapsedMs());
        {
            std::lock_guard<std::mutex> lock(context->requestMutex);
            if (context->activeCancel == request.cancel) {
                context->activeCancel.reset();
            }
        }
        if (request.cancel->load()) {
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(context->resultMutex);
            context->result = std::move(result);
            context->resultReady = true;
        }
        PostMessageW(context->hwnd, WM_APP_VIDEO_PROBE,
                     static_cast<WPARAM>(request.generation), 0);
    }
    context->done.store(true);
}

bool VideoEditController::HandleProbeMessage() {
    if (!probeContext_) {
        return true;
    }
    VideoProbeInfo result;
    {
        std::lock_guard<std::mutex> lock(probeContext_->resultMutex);
        if (!probeContext_->resultReady) {
            return true;
        }
        result = probeContext_->result;
        probeContext_->resultReady = false;
    }
    if (result.token.generation != generation_ || result.token.path != currentPath_) {
        return true;
    }
    probe_ = std::move(result);
    probeReady_ = true;
    if (VideoPresenter* video = session_.video(); video != nullptr && probe_.editable) {
        video->SetSourceDisplaySize(probe_.displayWidth, probe_.displayHeight);
    }
    RequestRender();
    return true;
}

}  // namespace mediapeek
