#include "ui/video_presenter.h"

#include <d2d1helper.h>

#include <algorithm>
#include <utility>

#include "app/app_messages.h"
#include "diagnostics/perf_log.h"
#include "ui/video_layout.h"

namespace mediapeek {

VideoPresenter::VideoPresenter(HWND notifyWindow, D3DContext& renderer,
                               StatusCallback statusCallback, RenderCallback renderCallback)
    : notifyWindow_(notifyWindow),
      renderer_(renderer),
      statusCallback_(std::move(statusCallback)),
      renderCallback_(std::move(renderCallback)) {}

VideoPresenter::~VideoPresenter() {
    if (engine_) {
        engine_->Stop();
    }
}

bool VideoPresenter::EnsureEngine(std::wstring& error) {
    if (engine_) {
        return true;
    }
    Stopwatch initStopwatch;
    auto engine = std::make_unique<MpvVideoEngine>(notifyWindow_, WM_APP_VIDEO_FRAME,
                                                   WM_APP_VIDEO_EVENT);
    if (!engine->Initialize(renderer_.device(), error)) {
        return false;
    }
    engine_ = std::move(engine);
    PerfLogEvent("video_engine_init", initStopwatch.ElapsedMs());
    return true;
}

bool VideoPresenter::Open(const std::wstring& path) {
    openStopwatch_.Restart();
    firstFrameLogged_ = false;
    bitmapErrorReported_ = false;

    // 切换视频时保留上一帧作为占位，等新视频首帧就绪后再交换，避免白屏或黑屏闪烁。
    const bool keepFrame = active_ && bitmap_ != nullptr;
    awaitingFirstFrame_ = keepFrame;
    seeking_ = false;
    if (!keepFrame) {
        bitmap_.reset();
        spareBitmap_.reset();
    }
    currentPath_ = path;
    active_ = true;

    std::wstring error;
    if (!EnsureEngine(error) || !engine_->Open(path, error)) {
        active_ = false;
        awaitingFirstFrame_ = false;
        bitmap_.reset();
        spareBitmap_.reset();
        if (statusCallback_) {
            statusCallback_(error.empty() ? L"视频加载失败" : error, true);
        }
        if (renderCallback_) {
            renderCallback_();
        }
        return false;
    }
    if (renderCallback_) {
        renderCallback_();
    }
    return true;
}

void VideoPresenter::Stop() {
    if (engine_) {
        engine_->Stop();
    }
    active_ = false;
    seeking_ = false;
    awaitingFirstFrame_ = false;
    bitmap_.reset();
    spareBitmap_.reset();
    bitmapErrorReported_ = false;
    currentPath_.clear();
}

void VideoPresenter::ResetForDeviceLost() {
    engine_.reset();
    bitmap_.reset();
    spareBitmap_.reset();
    active_ = false;
    seeking_ = false;
    awaitingFirstFrame_ = false;
    bitmapErrorReported_ = false;
}

bool VideoPresenter::ReopenAfterDeviceLost() {
    if (currentPath_.empty()) {
        return false;
    }
    const std::wstring path = currentPath_;
    return Open(path);
}

bool VideoPresenter::Paused() const {
    return engine_ != nullptr && (engine_->IsPaused() || engine_->IsEofReached());
}

double VideoPresenter::Position() const {
    return engine_ != nullptr ? engine_->PositionSeconds() : 0.0;
}

double VideoPresenter::Duration() const {
    return engine_ != nullptr ? engine_->DurationSeconds() : 0.0;
}

std::wstring VideoPresenter::StatusText() const {
    return engine_ != nullptr ? engine_->StatusText() : std::wstring();
}

VideoPresenter::PlaybackState VideoPresenter::GetPlaybackState() const {
    PlaybackState state;
    if (engine_ == nullptr) {
        return state;
    }
    state.paused = Paused();
    state.position = engine_->PositionSeconds();
    state.duration = engine_->DurationSeconds();
    state.timeText = MpvVideoEngine::FormatTimeText(state.position, state.duration);
    return state;
}

void VideoPresenter::PrepareFrame(uint32_t width, uint32_t height, uint32_t topBarHeight) {
    if (!active_ || !engine_ || width == 0 || height <= topBarHeight) {
        return;
    }
    const uint32_t contentHeight = height - topBarHeight;

    if (awaitingFirstFrame_) {
        if (!spareBitmap_ || spareBitmap_->width != width ||
            spareBitmap_->height != contentHeight) {
            std::wstring error;
            spareBitmap_ = renderer_.CreateRenderTargetBitmap(width, contentHeight, error);
            if (!spareBitmap_) {
                if (!bitmapErrorReported_ && statusCallback_) {
                    bitmapErrorReported_ = true;
                    statusCallback_(error, true);
                }
                return;
            }
            bitmapErrorReported_ = false;
        }
        engine_->RenderFrame(spareBitmap_->texture.Get(), false);
        if (engine_->HasRenderedFrame()) {
            std::swap(bitmap_, spareBitmap_);
            awaitingFirstFrame_ = false;
            if (!firstFrameLogged_) {
                firstFrameLogged_ = true;
                PerfLogEvent("video_first_frame_total", openStopwatch_.ElapsedMs());
            }
        }
        renderer_.ResetContextState();
        return;
    }

    if (!bitmap_ || bitmap_->width != width || bitmap_->height != contentHeight) {
        std::wstring error;
        std::unique_ptr<ImageBitmap> bitmap =
            renderer_.CreateRenderTargetBitmap(width, contentHeight, error);
        if (!bitmap) {
            bitmap_.reset();
            if (!bitmapErrorReported_ && statusCallback_) {
                bitmapErrorReported_ = true;
                statusCallback_(error, true);
            }
            return;
        }
        bitmap_ = std::move(bitmap);
        bitmapErrorReported_ = false;
        engine_->RenderFrame(bitmap_->texture.Get(), true);
    } else {
        engine_->RenderFrame(bitmap_->texture.Get(), false);
    }
    if (!firstFrameLogged_ && engine_->HasRenderedFrame()) {
        firstFrameLogged_ = true;
        PerfLogEvent("video_first_frame_total", openStopwatch_.ElapsedMs());
    }
    renderer_.ResetContextState();
}

void VideoPresenter::Draw(D3DContext& renderer, float topBarHeight) const {
    if (!active_ || !bitmap_) {
        return;
    }
    renderer.DrawImage(*bitmap_, D2D1::Matrix3x2F::Translation(0.0f, topBarHeight));
}

void VideoPresenter::ReportSwap() {
    if (engine_) {
        engine_->ReportSwap();
    }
}

void VideoPresenter::OnFrameMessage() {
    if (engine_) {
        engine_->ConsumeFrameNotification();
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::OnEventMessage(int eventId) {
    if (engine_ == nullptr) {
        if (renderCallback_) {
            renderCallback_();
        }
        return;
    }
    if (eventId == kVideoLoadErrorEvent) {
        std::wstring error;
        if (engine_->ConsumeLoadError(error)) {
            active_ = false;
            awaitingFirstFrame_ = false;
            bitmap_.reset();
            spareBitmap_.reset();
            if (statusCallback_) {
                statusCallback_(std::move(error), true);
            }
        }
    } else if (eventId == MPV_EVENT_END_FILE) {
        if (statusCallback_) {
            statusCallback_(L"播放结束", false);
        }
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::TogglePause() {
    if (engine_ && active_) {
        engine_->TogglePause();
        if (renderCallback_) {
            renderCallback_();
        }
    }
}

void VideoPresenter::SeekRelative(double seconds) {
    if (engine_ && active_) {
        engine_->SeekRelative(seconds);
        if (renderCallback_) {
            renderCallback_();
        }
    }
}

void VideoPresenter::ChangeVolume(double delta) {
    if (engine_) {
        engine_->ChangeVolume(delta);
    }
}

void VideoPresenter::ToggleMute() {
    if (engine_) {
        engine_->ToggleMute();
    }
}

void VideoPresenter::SeekAt(float clientX, uint32_t clientWidth, float dpiScale, bool exact) {
    if (!active_ || !engine_) {
        return;
    }
    const double ratio = ComputeVideoSeekRatio(clientX, clientWidth, dpiScale);
    const double duration = engine_->DurationSeconds();
    if (duration > 0.0) {
        engine_->SeekAbsolute(duration * ratio, exact);
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::BeginSeek(float clientX, uint32_t clientWidth, float dpiScale) {
    if (!active_) {
        return;
    }
    seeking_ = true;
    SeekAt(clientX, clientWidth, dpiScale, false);
}

void VideoPresenter::UpdateSeek(float clientX, uint32_t clientWidth, float dpiScale, bool exact) {
    if (!active_ || !seeking_) {
        return;
    }
    SeekAt(clientX, clientWidth, dpiScale, exact);
}

void VideoPresenter::EndSeek(float clientX, uint32_t clientWidth, float dpiScale) {
    if (!active_ || !seeking_) {
        return;
    }
    SeekAt(clientX, clientWidth, dpiScale, true);
    seeking_ = false;
}

void VideoPresenter::CancelSeek() {
    seeking_ = false;
}

}  // namespace mediapeek
