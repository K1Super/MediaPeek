#include "ui/image_edit/image_viewport_input.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

float DpiScaleFor(HWND hwnd) {
    return std::max(1.0f, static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f);
}

}  // namespace

ImageViewportInput::ImageViewportInput(HWND hwnd, MediaSession& session,
                                       ViewState& viewState,
                                       std::function<void()> requestRender)
    : hwnd_(hwnd),
      session_(session),
      viewState_(viewState),
      requestRender_(std::move(requestRender)) {}

bool ImageViewportInput::HandleWheel(short delta, LPARAM lParam) {
    if (delta == 0) {
        return true;
    }
    const bool leftButtonHeld = (GetKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (leftButtonHeld || (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        wheelAccumulator_ = 0;
        if (!viewState_.HasImage()) {
            return true;
        }
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &point);
        const float factor =
            static_cast<float>(std::pow(1.15, static_cast<double>(delta) / 120.0));
        viewState_.ZoomAt(static_cast<float>(point.x), static_cast<float>(point.y), factor);
        if (requestRender_) {
            requestRender_();
        }
        return true;
    }

    if (session_.current_path().empty()) {
        return true;
    }
    if ((delta > 0 && wheelAccumulator_ < 0) || (delta < 0 && wheelAccumulator_ > 0)) {
        wheelAccumulator_ = 0;
    }
    wheelAccumulator_ += delta;
    while (wheelAccumulator_ >= WHEEL_DELTA) {
        wheelAccumulator_ -= WHEEL_DELTA;
        session_.GoPrevious();
    }
    while (wheelAccumulator_ <= -WHEEL_DELTA) {
        wheelAccumulator_ += WHEEL_DELTA;
        session_.GoNext();
    }
    return true;
}

bool ImageViewportInput::HandleLButtonDown(int x, int y) {
    if (!viewState_.HasImage()) {
        return false;
    }
    SetCapture(hwnd_);
    dragging_ = true;
    lastMouse_.x = x;
    lastMouse_.y = y;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    return true;
}

bool ImageViewportInput::HandleMouseMove(int x, int y) {
    if (!dragging_) {
        return false;
    }
    viewState_.PanBy(static_cast<float>(x - lastMouse_.x),
                     static_cast<float>(y - lastMouse_.y));
    lastMouse_.x = x;
    lastMouse_.y = y;
    if (requestRender_) {
        requestRender_();
    }
    return true;
}

bool ImageViewportInput::HandleLButtonUp() {
    if (!dragging_) {
        return false;
    }
    dragging_ = false;
    ReleaseCapture();
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    return true;
}

bool ImageViewportInput::HandleDoubleClick() {
    if (!viewState_.HasImage()) {
        return false;
    }
    if (viewState_.IsFitMode()) {
        viewState_.SetActualSize();
    } else {
        viewState_.FitToViewport();
    }
    if (requestRender_) {
        requestRender_();
    }
    return true;
}

bool ImageViewportInput::HandleKeyDown(WPARAM key) {
    switch (key) {
        case VK_LEFT:
        case VK_UP:
        case VK_PRIOR:
            session_.GoPrevious();
            return true;
        case VK_RIGHT:
        case VK_DOWN:
        case VK_NEXT:
            session_.GoNext();
            return true;
        case VK_OEM_PLUS:
        case VK_ADD:
            ZoomBy(1.15f);
            return true;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:
            ZoomBy(1.0f / 1.15f);
            return true;
        case '0':
            viewState_.FitToViewport();
            if (requestRender_) {
                requestRender_();
            }
            return true;
        case '1':
            viewState_.SetActualSize();
            if (requestRender_) {
                requestRender_();
            }
            return true;
        case 'R':
            viewState_.RotateClockwise();
            if (requestRender_) {
                requestRender_();
            }
            return true;
        default:
            return false;
    }
}

bool ImageViewportInput::UpdateCursor() const {
    if (dragging_) {
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return true;
    }
    return false;
}

void ImageViewportInput::CancelDrag() {
    if (dragging_) {
        dragging_ = false;
        ReleaseCapture();
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    }
}

void ImageViewportInput::ZoomBy(float factor) {
    if (!viewState_.HasImage()) {
        return;
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const float scale = DpiScaleFor(hwnd_);
    const float topBar = 56.0f * scale;
    const float width = static_cast<float>(client.right - client.left);
    const float height = static_cast<float>(client.bottom - client.top);
    const float centerX = width * 0.5f;
    const float centerY = topBar + (height - topBar) * 0.5f;
    viewState_.ZoomAt(centerX, centerY, factor);
    if (requestRender_) {
        requestRender_();
    }
}

}  // namespace mediapeek
