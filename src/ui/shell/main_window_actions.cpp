#include "ui/shell/main_window.h"

namespace mediapeek {

void MainWindow::ToggleFullscreen() {
    if (fullscreen_) {
        ExitFullscreen();
    } else {
        EnterFullscreen();
    }
}

void MainWindow::EnterFullscreen() {
    WindowChrome::EnterFullscreen(hwnd_, savedWindowRect_, savedStyle_, fullscreen_);
    chrome_.ResetHover();
    chrome_.CancelPressed();
    captionDoubleClickSwallowUp_ = false;
    captionClickGuard_ = false;
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    RefitIfNeeded();
    RequestRender();
}

void MainWindow::ExitFullscreen() {
    if (!fullscreen_) {
        return;
    }
    WindowChrome::ExitFullscreen(hwnd_, savedWindowRect_, savedStyle_, fullscreen_);
    RefitIfNeeded();
    RequestRender();
}

}  // namespace mediapeek
