#include "ui/main_window.h"

#include <algorithm>
#include <utility>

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
    if (mediaSession_) {
        mediaSession_->Open(path, true);
    }
}

void MainWindow::OnSessionEvent(MediaSession::Event event) {
    switch (event) {
        case MediaSession::Event::Opened:
        case MediaSession::Event::ContentCleared:
            viewState_ = ViewState{};
            UpdateTitle();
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
            [this] {
                if (mediaSession_) {
                    mediaSession_->ReloadCurrentSilently();
                }
            })) {
        editController_.reset();
        return false;
    }
    editController_->SetDpiScale(dpiScale_);
    mediaSession_->SetNavigationGuard(
        [this] { return editController_ == nullptr || editController_->CanLeave(); });
    return true;
}

void MainWindow::ShutdownEditController() {
    if (editController_) {
        editController_->Shutdown();
        editController_.reset();
    }
}

}  // namespace mediapeek
