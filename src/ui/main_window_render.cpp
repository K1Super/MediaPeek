#include "ui/main_window.h"

#include <algorithm>

#include "diagnostics/perf_log.h"
#include "platform/path_utils.h"
#include "render/ui_renderer.h"
#include "ui/video_presenter.h"
#include "ui/window_text.h"
#include "video/playback/presentation_clock.h"

namespace mediapeek {
namespace {

void ClientSize(HWND hwnd, uint32_t& width, uint32_t& height) {
    RECT client{};
    GetClientRect(hwnd, &client);
    width = static_cast<uint32_t>(client.right - client.left);
    height = static_cast<uint32_t>(client.bottom - client.top);
}

}  // namespace

void MainWindow::Render() {
    if (!servicesReady_ || hwnd_ == nullptr) {
        return;
    }
    UpdateVideoBarAnimation();
    uint32_t width = 0;
    uint32_t height = 0;
    ClientSize(hwnd_, width, height);
    if (width == 0 || height == 0) {
        return;
    }

    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    const bool videoActive = video != nullptr && video->Active();
    const bool videoSession = mediaSession_ && mediaSession_->CurrentIsVideo();
    const float videoBottomInset =
        videoEditController_ ? videoEditController_->CropReservedPixels() : 0.0f;
    if (videoActive) {
        video->PrepareFrame(width, height, static_cast<uint32_t>(TopBarHeight()),
                            static_cast<uint32_t>(videoBottomInset));
    }

    if (!renderer_.BeginFrame()) {
        HandleDeviceLost();
        return;
    }

    const bool preview = editController_ && editController_->HasPreview();
    if (videoActive) {
        video->Draw(renderer_, TopBarHeight(), videoBottomInset,
                    videoEditController_ ? videoEditController_->PreviewCrop() : nullptr);
    } else if (!videoSession) {
        viewState_.SetViewport(
            std::max(1.0f, static_cast<float>(width)),
            std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
            ViewportTop(), ContentMargin());
        if (const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr) {
            D2D1_MATRIX_3X2_F transform = viewState_.Transform();
            if (preview) {
                transform = editController_->PreviewMatrix() * transform;
            }
            renderer_.DrawImage(*image, transform,
                                preview ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC
                                        : D2D1_INTERPOLATION_MODE_LINEAR);
        }
    }
    if (videoSession) {
        if (videoEditController_) {
            videoEditController_->DrawOverlay(renderer_.d2d_context(),
                                              static_cast<float>(width),
                                              static_cast<float>(height), TopBarHeight());
        }
    } else if (editController_) {
        editController_->DrawOverlay(renderer_.d2d_context(), static_cast<float>(width),
                                     static_cast<float>(height), TopBarHeight());
    }

    ChromePaintState chrome;
    chrome.width = static_cast<float>(width);
    chrome.height = static_cast<float>(height);
    chrome.dpiScale = dpiScale_;
    chrome.active = chrome_.active();
    chrome.maximized = IsZoomed(hwnd_) != FALSE;
    chrome.fullscreen = fullscreen_;
    chrome.hasMedia = mediaSession_ && !mediaSession_->current_path().empty();
    const bool suppressBar =
        videoEditController_ && videoEditController_->SuppressStandardBar();
    chrome.videoActive = videoActive && !suppressBar;
    if (suppressBar) {
        // 编辑底栏接管底部区域时清空标准栏交互状态，避免退出编辑后残留。
        volumePopup_ = false;
        volumeDragging_ = false;
        videoHover_ = VideoBarHit::None;
        videoPressed_ = VideoBarHit::None;
        videoHint_.SetTarget(-1);
        if (videoBarShown_ || videoBarOpacity_ > 0.0f) {
            videoBarShown_ = false;
            videoBarAnimating_ = false;
            videoBarOpacity_ = 0.0f;
            KillTimer(hwnd_, kVideoBarIdleTimerId);
        }
    }
    chrome.title = chrome.hasMedia ? GetFileName(mediaSession_->current_path()) : L"MediaPeek";
    const bool editOverlayBusy =
        editController_ && (editController_->cropping() || editController_->saving());
    counter_.SetText(editOverlayBusy ? std::wstring{} : IndexText());
    chrome.counter = counter_.text();
    chrome.counterOpacity = counter_.opacity();
    chrome.status = status_.text();
    chrome.statusError = status_.error();
    chrome.statusOpacity = status_.opacity();
    chrome.bottomInset = VideoBarHeight();
    chrome.hovered = chrome_.hovered();
    chrome.pressed = chrome_.pressed();
    chrome.videoHover = videoHover_;
    chrome.videoPressed = videoPressed_;
    chrome.volumePopup = volumePopup_;
    chrome.videoBarOpacity = videoBarOpacity_;
    chrome.videoHintVisible = videoHint_.Visible();
    if (videoActive) {
        const VideoPresenter::PlaybackState playback = video->GetPlaybackState();
        chrome.paused = playback.paused;
        chrome.position = playback.position;
        chrome.duration = playback.duration;
        chrome.positionText = playback.positionText;
        chrome.durationText = playback.durationText;
        chrome.volume = video->Volume();
        chrome.muted = video->Muted();
        chrome.repeat = video->RepeatEnabled();
    }
    uiRenderer_.DrawChrome(chrome);

    const bool useVideoPresent =
        videoActive && presentationClock_ && presentationClock_->running();
    if (useVideoPresent) {
        const PresentResult result = renderer_.EndFrameNoWait();
        if (result == PresentResult::Presented) {
            if (pausePresentPending_) {
                PerfRecordSample("pause_input_to_present_ms", pausePresentStopwatch_.ElapsedMs());
                pausePresentPending_ = false;
            }
            if (seekPresentPending_) {
                PerfRecordSample("seek_input_to_present_ms", seekPresentStopwatch_.ElapsedMs());
                seekPresentPending_ = false;
            }
            if (!firstPresentLogged_) {
                firstPresentLogged_ = true;
                PerfLogEvent("first_present", lifecycleStopwatch_.ElapsedMs());
            }
            if (videoActive) {
                video->ReportSwap();
            }
        } else if (result == PresentResult::StillDrawing) {
            presentationClock_->RequestPresent(1000);
        } else if (result == PresentResult::Occluded) {
            // 窗口被遮挡时停止时钟；激活/恢复可见后再重新武装。
            presentationClock_->Stop();
        } else if (result == PresentResult::DeviceLost) {
            HandleDeviceLost();
        } else {
            SetStatus(L"画面呈现失败", true);
        }
    } else if (!renderer_.EndFrame()) {
        HandleDeviceLost();
    } else {
        if (pausePresentPending_) {
            PerfRecordSample("pause_input_to_present_ms", pausePresentStopwatch_.ElapsedMs());
            pausePresentPending_ = false;
        }
        if (seekPresentPending_) {
            PerfRecordSample("seek_input_to_present_ms", seekPresentStopwatch_.ElapsedMs());
            seekPresentPending_ = false;
        }
        if (!firstPresentLogged_) {
            firstPresentLogged_ = true;
            PerfLogEvent("first_present", lifecycleStopwatch_.ElapsedMs());
        }
        if (videoActive) {
            video->ReportSwap();
        }
    }
    // 动画未结束时链接下一帧，形成与呈现节拍同步的连续动画。
    RequestVideoBarAnimationFrame();
}

std::wstring MainWindow::IndexText() const {
    const FolderIndex* index = mediaSession_ ? mediaSession_->index() : nullptr;
    if (index == nullptr || !index->TargetFound()) {
        return {};
    }
    const size_t total = index->VisibleCount();
    if (total <= 1) {
        return {};
    }
    return std::to_wstring(index->VisibleOrdinal()) + L" / " + std::to_wstring(total);
}

void MainWindow::HandleDeviceLost() {
    if (!renderer_.IsDeviceLost()) {
        SetStatus(L"渲染器未就绪", true);
        return;
    }
    SetStatus(L"图形设备已重置，正在恢复", true);
    if (presentationClock_) {
        presentationClock_->Stop();
    }
    uint32_t width = 0;
    uint32_t height = 0;
    ClientSize(hwnd_, width, height);
    if (mediaSession_) {
        mediaSession_->PrepareForDeviceReset();
    }
    uiRenderer_.Shutdown();
    renderer_.Shutdown();
    if (!renderer_.Initialize(hwnd_, width, height)) {
        FailAndCloseRenderer(L"图形设备恢复失败，窗口即将关闭");
        return;
    }
    if (!uiRenderer_.Initialize(renderer_.d2d_context(), instance_)) {
        FailAndCloseRenderer(L"界面渲染器恢复失败，窗口即将关闭");
        return;
    }
    uiRenderer_.SetDpiScale(dpiScale_);
    if (editController_) {
        editController_->Reinitialize(renderer_.d2d_context());
    }
    if (videoEditController_) {
        videoEditController_->Reinitialize(renderer_.d2d_context());
    }
    if (mediaSession_) {
        mediaSession_->ReloadAfterDeviceReset();
    }
    if (videoEditController_) {
        videoEditController_->OnVideoRestored();
    }
    if (presentationClock_ && mediaSession_ && mediaSession_->VideoActive()) {
        presentationClock_->Start(renderer_.frame_latency_waitable());
    }
    RequestRender();
}

void MainWindow::FailAndCloseRenderer(const wchar_t* text) {
    MessageBoxW(hwnd_, text, L"MediaPeek", MB_ICONERROR | MB_OK);
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

}  // namespace mediapeek
