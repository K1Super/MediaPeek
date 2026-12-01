#include "ui/main_window.h"

#include <algorithm>

#include "diagnostics/perf_log.h"
#include "platform/path_utils.h"
#include "render/ui_renderer.h"
#include "ui/video_presenter.h"
#include "ui/window_text.h"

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
    uint32_t width = 0;
    uint32_t height = 0;
    ClientSize(hwnd_, width, height);
    if (width == 0 || height == 0) {
        return;
    }

    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    const bool videoActive = video != nullptr && video->Active();
    if (videoActive) {
        video->PrepareFrame(width, height, static_cast<uint32_t>(TopBarHeight()));
    }

    if (!renderer_.BeginFrame()) {
        HandleDeviceLost();
        return;
    }

    const bool preview = editController_ && editController_->HasPreview();
    if (videoActive) {
        video->Draw(renderer_, TopBarHeight());
    } else {
        viewState_.SetViewport(std::max(1.0f, static_cast<float>(width)),
                               std::max(1.0f, static_cast<float>(height)), ViewportTop(),
                               ContentMargin());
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
    if (editController_) {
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
    chrome.videoActive = videoActive;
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
    if (videoActive) {
        const VideoPresenter::PlaybackState playback = video->GetPlaybackState();
        chrome.paused = playback.paused;
        chrome.position = playback.position;
        chrome.duration = playback.duration;
        chrome.timeText = playback.timeText;
    }
    uiRenderer_.DrawChrome(chrome);

    if (!renderer_.EndFrame()) {
        HandleDeviceLost();
    } else {
        if (!firstPresentLogged_) {
            firstPresentLogged_ = true;
            PerfLogEvent("first_present", lifecycleStopwatch_.ElapsedMs());
        }
        if (videoActive) {
            video->ReportSwap();
        }
    }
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
    if (mediaSession_) {
        mediaSession_->ReloadAfterDeviceReset();
    }
    RequestRender();
}

void MainWindow::FailAndCloseRenderer(const wchar_t* text) {
    MessageBoxW(hwnd_, text, L"MediaPeek", MB_ICONERROR | MB_OK);
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

}  // namespace mediapeek
