#include "ui/video_edit/video_edit_controller.h"

#include <objbase.h>

#include <utility>

#include "foundation/messages/app_messages.h"
#include "foundation/platform/file_commit.h"
#include "foundation/platform/path_utils.h"
#include "foundation/platform/temp_journal.h"
#include "ui/session/media_session.h"
#include "ui/video/video_presenter.h"
#include "domain/video/export/video_transcoder.h"

namespace mediapeek {

void VideoEditController::HandleFreezeDone(bool ok) {
    if (!exporting_ || exportPhase_ != ExportPhase::Preparing) {
        return;
    }
    if (!ok) {
        exporting_ = false;
        exportPhase_ = ExportPhase::None;
        mode_ = Mode::None;
        afterExportAction_ = nullptr;
        SetStatus(L"无法释放源文件，导出已取消", true);
        RequestRender();
        return;
    }
    exportContext_ = std::make_shared<ExportContext>();
    exportContext_->hwnd = hwnd_;
    exportContext_->sourcePath = currentPath_;
    exportContext_->generation = generation_;
    exportContext_->overwrite = freezeOverwrite_;
    exportContext_->target = freezeTarget_;
    exportContext_->state = state_;
    exportPhase_ = ExportPhase::Running;
    exportPercent_ = 0;
    const std::shared_ptr<ExportContext> context = exportContext_;
    exportThread_ = std::thread(ExportWorker, context);
    RequestRender();
}

void VideoEditController::HandleExportFinished() {
    if (!exportContext_ || exportPhase_ != ExportPhase::Running) {
        return;
    }
    ExportResult result;
    {
        std::lock_guard<std::mutex> lock(exportContext_->resultMutex);
        if (!exportContext_->resultReady) {
            return;
        }
        result = exportContext_->result;
        exportContext_->resultReady = false;
    }
    WaitForThread(exportThread_, exportContext_->done, 3000);
    exportContext_.reset();
    pendingExportResult_ = result;
    exportPhase_ = ExportPhase::Resuming;
    VideoPresenter* video = session_.video();
    if (video == nullptr) {
        HandleResumeDone(true);
        return;
    }
    const bool reopenNewSource = result.ok && result.overwrite;
    StopResumeTimeout();
    resumeTimeoutThread_ = std::jthread([this](std::stop_token stopToken) {
        for (int tick = 0; tick < 60 && !stopToken.stop_requested(); ++tick) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!stopToken.stop_requested()) {
            PostMessageW(hwnd_, WM_APP_VIDEO_RESUME_TIMEOUT, 0, 0);
        }
    });
    const bool accepted = video->RequestResumeAfterExport(
        reopenNewSource, reopenNewSource ? 0.0 : exportResumePosition_,
        reopenNewSource ? false : exportResumePlaying_,
        [this](bool ok) { HandleResumeDone(ok); });
    if (!accepted) {
        HandleResumeDone(false);
    }
    RequestRender();
}

void VideoEditController::StopResumeTimeout() {
    if (resumeTimeoutThread_.joinable()) {
        resumeTimeoutThread_.request_stop();
        resumeTimeoutThread_.join();
    }
}

void VideoEditController::HandleResumeDone(bool ok) {
    StopResumeTimeout();
    if (!pendingExportResult_) {
        return;
    }
    const ExportResult result = *pendingExportResult_;
    pendingExportResult_.reset();
    exporting_ = false;
    exportPhase_ = ExportPhase::None;
    mode_ = Mode::None;
    VideoPresenter* video = session_.video();
    if (result.ok) {
        if (!ok) {
            afterExportAction_ = nullptr;
            SetStatus(L"已导出，但视频恢复失败", true);
            RequestRender();
            return;
        }
        state_ = {};
        dirty_ = false;
        if (result.overwrite) {
            probe_ = {};
            probeReady_ = false;
            ++generation_;
            if (!currentPath_.empty()) {
                QueueProbe(currentPath_, generation_);
            }
        }
        if (video != nullptr) {
            video->ClearPlaybackRange();
        }
        SetStatus(L"已导出", false);
        std::function<void()> afterExport = std::move(afterExportAction_);
        afterExportAction_ = nullptr;
        if (afterExport) {
            afterExport();
        }
    } else {
        afterExportAction_ = nullptr;
        if (video != nullptr) {
            video->ClearPlaybackRange();
            ApplyTrimRangeToPresenter();
        }
        SetStatus(result.cancelled ? L"已取消导出"
                                   : (result.error.empty() ? L"导出失败" : result.error),
                  !result.cancelled);
    }
    RequestRender();
}

void VideoEditController::ExportWorker(std::shared_ptr<ExportContext> context) {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ExportResult result;
    result.overwrite = context->overwrite;
    result.target = context->target;
    std::wstring error;
    {
        SourceLock sourceLock;
        VideoProbeInfo exportProbe;
        VideoExportRequest request;
        VideoExportOutcome outcome;
        std::wstring tempPath;
        if (context->cancel.load()) {
            result.cancelled = true;
        } else if (!sourceLock.Open(context->sourcePath, error)) {
            result.error = error;
        } else if (!ProbeVideoFile(context->sourcePath, context->generation, exportProbe,
                                   error)) {
            result.error = error.empty() ? L"无法重新读取视频信息" : error;
        } else if (!BuildVideoExportRequest(context->sourcePath, context->target, exportProbe,
                                             context->state, request, error)) {
            result.error = error;
        } else {
            // 目标与源为同一文件时由导出计划强制转为覆盖，禁止落入 CommitNewFile。
            result.overwrite = request.overwrite;
            tempPath = MakeSiblingTempPath(context->target, L"edit", L".mp4");
            if (tempPath.empty()) {
                result.error = L"无法创建临时文件路径";
            } else {
                request.tempPath = tempPath;
                if (!TempJournal::Record(tempPath, error)) {
                    result.error = error;
                } else {
                    const bool ok = ExecuteVideoTranscode(
                        request, context->cancel,
                        [&context](int percent) {
                            PostMessageW(context->hwnd, WM_APP_VIDEO_EXPORT_PROGRESS,
                                         percent, 0);
                        },
                        outcome);
                    if (context->cancel.load()) {
                        result.cancelled = true;
                    } else if (!ok) {
                        result.cancelled = outcome.cancelled;
                        if (!outcome.cancelled) {
                            result.error = outcome.error.empty() ? L"视频导出失败"
                                                                 : outcome.error;
                        }
                    } else if (result.overwrite) {
                        result.ok = CommitOverwrite(sourceLock, tempPath, error);
                        if (!result.ok) {
                            result.error = error;
                        }
                    } else {
                        result.ok = CommitNewFile(tempPath, context->target, error);
                        if (!result.ok) {
                            result.error = error;
                        }
                    }
                    bool journalResolved = result.ok;
                    if (!result.ok) {
                        if (DeleteFileW(tempPath.c_str()) != FALSE ||
                            GetLastError() == ERROR_FILE_NOT_FOUND) {
                            journalResolved = true;
                        }
                    }
                    if (journalResolved) {
                        TempJournal::Forget(tempPath);
                    }
                }
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(context->resultMutex);
        context->result = result;
        context->resultReady = true;
    }
    context->done.store(true);
    PostMessageW(context->hwnd, WM_APP_VIDEO_EXPORT_FINISHED, 0, 0);
    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
}

}  // namespace mediapeek
