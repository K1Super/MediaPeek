#include "ui/main_window.h"

#include <algorithm>
#include <utility>

#include "diagnostics/video_switch_trace.h"

namespace mediapeek {
namespace {

void ClientSize(HWND hwnd, uint32_t& width, uint32_t& height) {
    RECT client{};
    GetClientRect(hwnd, &client);
    width = static_cast<uint32_t>(client.right - client.left);
    height = static_cast<uint32_t>(client.bottom - client.top);
}

}  // namespace

void MainWindow::OpenPath(const std::wstring& path) {
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kVideoNavigationTimerId);
    }
    videoNavigation_.Clear();
    if (mediaSession_) {
        mediaSession_->Open(path, true);
    }
}

void MainWindow::OnSessionEvent(MediaSession::Event event) {
    switch (event) {
        case MediaSession::Event::Opened:
        case MediaSession::Event::ContentCleared:
            ClosePropertyPanel();
            CloseVideoPopups();
            // 媒体已切换，未决的关闭确认失去上下文，按取消收起。
            if (modalDialog_ && modalDialog_->active()) {
                modalDialog_->End();
                modalResultHandler_ = nullptr;
            }
            // 媒体已切换，重新计入图形异常统计，避免旧文件的历史影响新文件。
            lastLostMediaPath_.clear();
            sameMediaLossCount_ = 0;
            if (editController_) {
                editController_->OnMediaOpened();
            }
            if (mediaSession_ && mediaSession_->CurrentIsVideo()) {
                ShowVideoBar();
            } else {
                HideVideoBar();
            }
            viewState_ = ViewState{};
            if (videoEditController_) {
                if (mediaSession_ && mediaSession_->CurrentIsVideo()) {
                    videoEditController_->OnMediaOpened();
                } else {
                    videoEditController_->OnMediaCleared();
                }
            }
            UpdateTitle();
            VideoSwitchTrace::Mark("title");
            RequestRender();
            break;
        case MediaSession::Event::ImageReady: {
            const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr;
            if (image != nullptr) {
                uint32_t width = 0;
                uint32_t height = 0;
                ClientSize(hwnd_, width, height);
                viewState_.SetViewport(
                    std::max(1.0f, static_cast<float>(width)),
                    std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
                    ViewportTop(), ContentMargin());
                viewState_.SetImage(image->width, image->height);
            }
            if (editController_) {
                editController_->OnImageReady();
            }
            UpdateTitle();
            RequestRender();
            break;
        }
        case MediaSession::Event::ImageReloaded: {
            const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr;
            if (image != nullptr) {
                uint32_t width = 0;
                uint32_t height = 0;
                ClientSize(hwnd_, width, height);
                viewState_.SetViewport(
                    std::max(1.0f, static_cast<float>(width)),
                    std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
                    ViewportTop(), ContentMargin());
                viewState_.SetContentSize(image->width, image->height);
            }
            if (editController_) {
                editController_->OnImageReloaded();
            }
            UpdateTitle();
            RequestRender();
            break;
        }
        case MediaSession::Event::IndexReady:
        case MediaSession::Event::DeleteFinished:
            UpdateTitle();
            RequestRender();
            break;
    }
}

bool MainWindow::InitializeEditController() {
    if (!mediaSession_) {
        return false;
    }
    editController_ = std::make_unique<EditController>(hwnd_, *mediaSession_, viewState_);
    if (!editController_->Initialize(
            instance_, renderer_.d2d_context(), [this] { RequestRender(); },
            [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
            [this](DialogRequest request, std::function<void(int)> onResult) {
                return ShowModalDialog(std::move(request), std::move(onResult));
            },
            [this] {
                if (mediaSession_) {
                    mediaSession_->ReloadCurrentSilently();
                }
            })) {
        editController_.reset();
        return false;
    }
    editController_->SetDpiScale(dpiScale_);
    mediaSession_->SetNavigationGuard([this](MediaSession::NavigationAction proceed) {
        if (editController_ && !editController_->CanLeave(proceed)) {
            return false;
        }
        if (videoEditController_ && !videoEditController_->CanLeave(proceed)) {
            return false;
        }
        return true;
    });
    return true;
}

void MainWindow::ShutdownEditController() {
    if (editController_) {
        editController_->Shutdown();
        editController_.reset();
    }
}

bool MainWindow::InitializeVideoEditController() {
    if (!mediaSession_) {
        return false;
    }
    videoEditController_ = std::make_unique<VideoEditController>(hwnd_, *mediaSession_);
    if (!videoEditController_->Initialize(
            renderer_.d2d_context(), [this] { RequestRender(); },
            [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
            [this](DialogRequest request, std::function<void(int)> onResult) {
                return ShowModalDialog(std::move(request), std::move(onResult));
            })) {
        videoEditController_.reset();
        return false;
    }
    videoEditController_->SetDpiScale(dpiScale_);
    return true;
}

void MainWindow::ShutdownVideoEditController() {
    if (videoEditController_) {
        videoEditController_->Shutdown();
        videoEditController_.reset();
    }
}

}  // namespace mediapeek
