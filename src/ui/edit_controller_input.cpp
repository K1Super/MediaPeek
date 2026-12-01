#include "ui/edit_controller.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "app/app_messages.h"

namespace mediapeek {

bool EditController::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_APP_EDIT_PROGRESS) {
        if (saving_) {
            savePercent_ = std::clamp(static_cast<int>(wParam), 0, 100);
            saveStatus_ = L"正在保存…";
            RequestRender();
        }
        return true;
    }
    if (message == WM_APP_EDIT_FINISHED) {
        HandleSaveFinished(reinterpret_cast<SaveResult*>(lParam));
        return true;
    }
    if (session_.VideoActive()) {
        return HandleVideoDockMessage(message, wParam, lParam);
    }
    if (!hasSource_) {
        return false;
    }
    if (cropping_) {
        return HandleCropMessage(message, wParam, lParam);
    }
    return HandleToolbarMessage(message, wParam, lParam);
}

bool EditController::HandleVideoDockMessage(UINT message, WPARAM, LPARAM lParam) {
    const EditOverlayLayout layout = Layout();
    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const EditOverlayHit hit =
                HitTestEditOverlay(layout, EditPopup::None, false, x, y);
            const EditAction next = hit.insideToolbar ? hit.action : EditAction::None;
            if (next != hoverAction_) {
                hoverAction_ = next;
                RequestRender();
            }
            return hit.insideToolbar;
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const EditOverlayHit hit =
                HitTestEditOverlay(layout, EditPopup::None, false, x, y);
            if (hit.insideToolbar) {
                if (hit.action != EditAction::None) {
                    pressedAction_ = hit.action;
                    ApplyAction(hit.action);
                    RequestRender();
                }
                return true;
            }
            return false;
        }
        case WM_LBUTTONUP: {
            pressedAction_ = EditAction::None;
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const EditOverlayHit hit =
                HitTestEditOverlay(layout, EditPopup::None, false, x, y);
            return hit.insideToolbar;
        }
        case WM_LBUTTONDBLCLK: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const EditOverlayHit hit =
                HitTestEditOverlay(layout, EditPopup::None, false, x, y);
            return hit.insideToolbar;
        }
        case WM_MOUSEWHEEL: {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &point);
            const EditOverlayHit hit =
                HitTestEditOverlay(layout, EditPopup::None, false,
                                   static_cast<float>(point.x),
                                   static_cast<float>(point.y));
            return hit.insideToolbar;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) {
                return false;
            }
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            const EditOverlayHit hit =
                HitTestEditOverlay(layout, EditPopup::None, false,
                                   static_cast<float>(point.x),
                                   static_cast<float>(point.y));
            if (hit.insideToolbar) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return true;
            }
            return false;
        }
        case WM_CAPTURECHANGED:
            pressedAction_ = EditAction::None;
            return false;
        default:
            return false;
    }
}

bool EditController::HandleToolbarMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (session_.reload_pending()) {
        return false;
    }
    const EditOverlayLayout layout = Layout();
    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (angleDragging_) {
                SetAngleFromTrack(layout, x);
                return true;
            }
            UpdateHover(x, y);
            const EditOverlayHit hit = HitTestEditOverlay(layout, popup_, saving_, x, y);
            return hit.insideToolbar || hit.insidePopup;
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (popup_ != EditPopup::None) {
                const EditOverlayHit hit =
                    HitTestEditOverlay(layout, popup_, saving_, x, y);
                if (hit.insidePopup) {
                    if (popup_ == EditPopup::Angle &&
                        PointInRect(layout.angleTrack, x, y)) {
                        angleDragging_ = true;
                        SetAngleFromTrack(layout, x);
                        SetCapture(hwnd_);
                    }
                    if (hit.action != EditAction::None) {
                        ApplyAction(hit.action);
                    }
                    return true;
                }
                popup_ = EditPopup::None;
                closeAfterSave_ = false;
                RequestRender();
                return true;
            }
            const EditOverlayHit hit = HitTestEditOverlay(layout, popup_, saving_, x, y);
            if (hit.insideToolbar) {
                if (hit.action != EditAction::None) {
                    pressedAction_ = hit.action;
                    ApplyAction(hit.action);
                    RequestRender();
                }
                return true;
            }
            return false;
        }
        case WM_LBUTTONUP: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (angleDragging_) {
                angleDragging_ = false;
                ReleaseCapture();
                return true;
            }
            pressedAction_ = EditAction::None;
            const EditOverlayHit hit = HitTestEditOverlay(layout, popup_, saving_, x, y);
            return hit.insideToolbar || hit.insidePopup;
        }
        case WM_LBUTTONDBLCLK: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const EditOverlayHit hit = HitTestEditOverlay(layout, popup_, saving_, x, y);
            return hit.insideToolbar || hit.insidePopup;
        }
        case WM_MOUSEWHEEL: {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &point);
            const EditOverlayHit hit = HitTestEditOverlay(
                layout, popup_, saving_, static_cast<float>(point.x),
                static_cast<float>(point.y));
            // 右侧工具条不拦截滚轮：悬浮在导航栏上方时仍执行正常的切换与缩放。
            return hit.insidePopup;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT point{};
                GetCursorPos(&point);
                ScreenToClient(hwnd_, &point);
                const EditOverlayHit hit =
                    HitTestEditOverlay(layout, popup_, saving_, static_cast<float>(point.x),
                                       static_cast<float>(point.y));
                if (hit.insideToolbar || hit.insidePopup) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return true;
                }
            }
            return false;
        }
        case WM_CAPTURECHANGED:
            angleDragging_ = false;
            return false;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE && popup_ != EditPopup::None) {
                popup_ = EditPopup::None;
                closeAfterSave_ = false;
                RequestRender();
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool EditController::HandleCropMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const EditOverlayLayout layout = Layout();
    const float topBar = topBarHeight_;
    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (angleDragging_) {
                SetAngleFromTrack(layout, x);
                return true;
            }
            if (y < topBar) {
                return false;
            }
            if (cropDragging_) {
                const D2D1_POINT_2F point = viewState_.ScreenToContent(x, y);
                const float deltaX = point.x - cropDragLast_.x;
                const float deltaY = point.y - cropDragLast_.y;
                const float aspect = CropAspectPreset(cropPreset_, cropCanvasWidth_,
                                                      cropCanvasHeight_);
                const float minSize = std::max(8.0f, std::min(cropCanvasWidth_,
                                                              cropCanvasHeight_) * 0.02f);
                cropRect_ = ResizeCrop(cropRect_, cropDragHit_, deltaX, deltaY, aspect,
                                       cropCanvasWidth_, cropCanvasHeight_, minSize);
                cropDragLast_ = point;
                RequestRender();
                return true;
            }
            int transform = -1;
            for (int index = 0; index < 5; ++index) {
                if (PointInRect(layout.cropTransforms[index], x, y)) {
                    transform = index;
                    break;
                }
            }
            int ratio = -1;
            for (int index = 0; index < 6; ++index) {
                if (PointInRect(layout.cropRatios[index], x, y)) {
                    ratio = index;
                    break;
                }
            }
            int button = 0;
            if (PointInRect(layout.cropCancel, x, y)) {
                button = 1;
            } else if (PointInRect(layout.cropApply, x, y)) {
                button = 2;
            }
            CropHit hit = CropHit::None;
            if (transform < 0 && ratio < 0 && button == 0 && PointInRect(layout.content, x, y)) {
                const D2D1_POINT_2F point = viewState_.ScreenToContent(x, y);
                const float tolerance = 9.0f / std::max(0.02f, viewState_.Zoom());
                hit = HitTestCrop(cropRect_, point.x, point.y, tolerance);
            }
            bool changed = transform != hoverCropTransform_ || ratio != hoverCropRatio_ ||
                           button != hoverCropButton_ || hit != hoverCropHit_;
            hoverCropTransform_ = transform;
            hoverCropRatio_ = ratio;
            hoverCropButton_ = button;
            hoverCropHit_ = hit;
            if (popup_ != EditPopup::None) {
                const EditOverlayHit popupHit =
                    HitTestEditOverlay(layout, popup_, saving_, x, y);
                if (popupHit.action != hoverAction_) {
                    hoverAction_ = popupHit.action;
                    changed = true;
                }
            }
            if (changed) {
                RequestRender();
            }
            return true;
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (y < topBar) {
                return false;
            }
            // 底栏控件先于弹层判定：弹层打开时点击底栏应一次生效，而不是先被用来关闭弹层。
            for (int index = 0; index < 5; ++index) {
                if (PointInRect(layout.cropTransforms[index], x, y)) {
                    if (popup_ != EditPopup::None && index != 1) {
                        popup_ = EditPopup::None;
                        hoverAction_ = EditAction::None;
                    }
                    const EditAction actions[5] = {
                        EditAction::RotateLeft,     EditAction::ToggleAngle,
                        EditAction::RotateRight,    EditAction::FlipHorizontal,
                        EditAction::FlipVertical,
                    };
                    ApplyAction(actions[index]);
                    return true;
                }
            }
            for (int index = 0; index < 6; ++index) {
                if (PointInRect(layout.cropRatios[index], x, y)) {
                    popup_ = EditPopup::None;
                    hoverAction_ = EditAction::None;
                    const EditAction actions[6] = {
                        EditAction::CropAspectFree,       EditAction::CropAspectOriginal,
                        EditAction::CropAspectSquare,     EditAction::CropAspectFourThree,
                        EditAction::CropAspectThreeTwo,   EditAction::CropAspectSixteenNine,
                    };
                    ApplyAction(actions[index]);
                    return true;
                }
            }
            if (PointInRect(layout.cropCancel, x, y)) {
                ApplyAction(EditAction::CropCancel);
                return true;
            }
            if (PointInRect(layout.cropApply, x, y)) {
                ApplyAction(EditAction::CropApply);
                return true;
            }
            if (popup_ != EditPopup::None) {
                const EditOverlayHit hit =
                    HitTestEditOverlay(layout, popup_, saving_, x, y);
                if (hit.insidePopup) {
                    if (popup_ == EditPopup::Angle &&
                        PointInRect(layout.angleTrack, x, y)) {
                        angleDragging_ = true;
                        SetAngleFromTrack(layout, x);
                        SetCapture(hwnd_);
                    }
                    if (hit.action != EditAction::None) {
                        ApplyAction(hit.action);
                    }
                    return true;
                }
                popup_ = EditPopup::None;
                hoverAction_ = EditAction::None;
                hoverCropTransform_ = -1;
                RequestRender();
                return true;
            }
            if (PointInRect(layout.content, x, y)) {
                const D2D1_POINT_2F point = viewState_.ScreenToContent(x, y);
                const float tolerance = 9.0f / std::max(0.02f, viewState_.Zoom());
                const CropHit hit = HitTestCrop(cropRect_, point.x, point.y, tolerance);
                if (hit != CropHit::None) {
                    cropDragging_ = true;
                    cropDragHit_ = hit;
                    cropDragLast_ = point;
                    SetCapture(hwnd_);
                    RequestRender();
                }
            }
            return true;
        }
        case WM_LBUTTONUP: {
            if (angleDragging_) {
                angleDragging_ = false;
                ReleaseCapture();
                return true;
            }
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (y < topBar) {
                return false;
            }
            if (cropDragging_) {
                cropDragging_ = false;
                ReleaseCapture();
                RequestRender();
            }
            return true;
        }
        case WM_LBUTTONDBLCLK: {
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            return y >= topBar;
        }
        case WM_MOUSEWHEEL:
            return true;
        case WM_CAPTURECHANGED:
            angleDragging_ = false;
            cropDragging_ = false;
            return false;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                // 拖拽中按 Esc 只结束当前拖拽，避免捕获与拖拽标志泄漏到裁剪会话之外。
                if (angleDragging_ || cropDragging_) {
                    angleDragging_ = false;
                    cropDragging_ = false;
                    if (GetCapture() == hwnd_) {
                        ReleaseCapture();
                    }
                    RequestRender();
                    return true;
                }
                if (popup_ != EditPopup::None) {
                    popup_ = EditPopup::None;
                    hoverAction_ = EditAction::None;
                    hoverCropTransform_ = -1;
                    RequestRender();
                    return true;
                }
                ExitCrop(false);
                return true;
            }
            if (wParam == VK_RETURN) {
                ExitCrop(true);
                return true;
            }
            return true;
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) {
                return false;
            }
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (static_cast<float>(point.y) < topBar) {
                return false;
            }
            if (hoverCropTransform_ >= 0 || hoverCropRatio_ >= 0 || hoverCropButton_ != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return true;
            }
            if (popup_ != EditPopup::None) {
                const EditOverlayHit hit =
                    HitTestEditOverlay(layout, popup_, saving_,
                                       static_cast<float>(point.x),
                                       static_cast<float>(point.y));
                SetCursor(hit.insidePopup ? LoadCursorW(nullptr, IDC_HAND)
                                          : LoadCursorW(nullptr, IDC_ARROW));
                return true;
            }
            switch (hoverCropHit_) {
                case CropHit::TopLeft:
                case CropHit::BottomRight:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZENWSE));
                    return true;
                case CropHit::TopRight:
                case CropHit::BottomLeft:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZENESW));
                    return true;
                case CropHit::Top:
                case CropHit::Bottom:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                    return true;
                case CropHit::Left:
                case CropHit::Right:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return true;
                case CropHit::Move:
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                    return true;
                default:
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    return true;
            }
        }
        default:
            return false;
    }
}

}  // namespace mediapeek
