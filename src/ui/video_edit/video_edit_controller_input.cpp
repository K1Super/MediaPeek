#include "ui/video_edit/video_edit_controller.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "foundation/messages/app_messages.h"
#include "ui/session/media_session.h"
#include "ui/video/video_presenter.h"

namespace mediapeek {
namespace {

bool InRect(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

float HorizontalRatio(const D2D1_RECT_F& rect, float x) {
    if (rect.right <= rect.left) {
        return 0.0f;
    }
    return std::clamp((x - rect.left) / (rect.right - rect.left), 0.0f, 1.0f);
}

}  // namespace

VideoEditLayout VideoEditController::Layout() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeVideoEditLayout(static_cast<float>(client.right - client.left),
                                  static_cast<float>(client.bottom - client.top),
                                  topBarHeight_, dpiScale_);
}

VideoCropLayout VideoEditController::CropLayout() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeVideoCropLayout(static_cast<float>(client.right - client.left),
                                  static_cast<float>(client.bottom - client.top), dpiScale_);
}

VideoTrimLayout VideoEditController::TrimLayout() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeVideoTrimLayout(static_cast<float>(client.right - client.left),
                                  static_cast<float>(client.bottom - client.top), dpiScale_);
}

VideoExportLayout VideoEditController::ExportLayout() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeVideoExportLayout(static_cast<float>(client.right - client.left),
                                    static_cast<float>(client.bottom - client.top),
                                    topBarHeight_, dpiScale_);
}

VideoConfirmLayout VideoEditController::ConfirmLayout() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeVideoConfirmLayout(static_cast<float>(client.right - client.left),
                                     static_cast<float>(client.bottom - client.top),
                                     topBarHeight_, dpiScale_);
}

D2D1_RECT_F VideoEditController::VideoContentRect() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    VideoPresenter* video = session_.video();
    if (video == nullptr) {
        return D2D1::RectF();
    }
    return video->ContentRect(static_cast<float>(client.right - client.left),
                              static_cast<float>(client.bottom - client.top),
                              topBarHeight_, CropReservedPixels());
}

bool VideoEditController::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_TIMER && hoverHint_.OnTimer(wParam)) {
        return true;
    }
    if (message == WM_MOUSELEAVE) {
        // 指针离开窗口：清理 dock、裁剪、时长、确认与导出全部悬停/按下与提示计时。
        hoverAction_ = VideoDockAction::None;
        pressedAction_ = VideoDockAction::None;
        hoverCropRatio_ = -1;
        hoverCropButton_ = 0;
        pressedCropButton_ = 0;
        hoverCropLength_ = false;
        trimHover_ = TrimPart::None;
        trimPressed_ = TrimPart::None;
        hoverConfirm_ = ConfirmPart::None;
        hoverExportCancel_ = false;
        hoverHint_.Reset();
        RequestRender();
        return false;
    }
    if (message == WM_APP_VIDEO_PROBE) {
        return HandleProbeMessage();
    }
    if (message == WM_APP_VIDEO_EXPORT_PROGRESS) {
        return HandleExportProgress(wParam);
    }
    if (message == WM_APP_VIDEO_EXPORT_FINISHED) {
        HandleExportFinished();
        return true;
    }
    if (message == WM_APP_VIDEO_RESUME_TIMEOUT) {
        if (exportPhase_ == ExportPhase::Resuming) {
            HandleResumeDone(false);
        }
        return true;
    }
    if (message == WM_CAPTURECHANGED) {
        // 捕获丢失：结束拖拽并恢复按下前的值，清除全部按压/悬停态，避免残留按下态误触。
        // 注意保留 trimInDragging_：它记录最后拖动的把手，供方向键微调继续使用。
        if (cropDragging_) {
            cropRect_ = cropDragStartRect_;
        }
        if (trimDragging_) {
            trimIn_ = trimDragStartIn_;
            trimOut_ = trimDragStartOut_;
        }
        cropDragging_ = false;
        cropTarget_ = CropTarget::None;
        trimDragging_ = false;
        trimPressed_ = TrimPart::None;
        pressedCropButton_ = 0;
        pressedAction_ = VideoDockAction::None;
        pressedConfirm_ = ConfirmPart::None;
        hoverConfirm_ = ConfirmPart::None;
        RequestRender();
        return true;
    }
    if (mode_ == Mode::Exporting) {
        return HandleExportingMessage(message, wParam, lParam);
    }
    if (mode_ == Mode::Editing) {
        if (trimPanel_) {
            return HandleTrimMessage(message, wParam, lParam);
        }
        return HandleCropMessage(message, wParam, lParam);
    }
    if (popup_ != Popup::None) {
        return HandlePopupMessage(message, wParam, lParam);
    }
    return HandleDockMessage(message, lParam);
}

bool VideoEditController::HandleDockMessage(UINT message, LPARAM lParam) {
    const VideoEditLayout layout = Layout();
    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const VideoDockAction next = HitTestVideoDock(layout, x, y);
            if (next != hoverAction_) {
                hoverAction_ = next;
                hoverHint_.SetTarget(next == VideoDockAction::None
                                         ? -1
                                         : static_cast<int>(next));
                RequestRender();
            }
            return IsInsideVideoDock(layout, x, y);
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (!IsInsideVideoDock(layout, x, y)) {
                return false;
            }
            const VideoDockAction action = HitTestVideoDock(layout, x, y);
            const bool enabled =
                action == VideoDockAction::Delete ||
                (action == VideoDockAction::Edit && CanEdit()) ||
                (action == VideoDockAction::Reset && dirty_) ||
                (action == VideoDockAction::Save && CanSave()) ||
                (action == VideoDockAction::SaveAs && CanSaveAs());
            if (action != VideoDockAction::None && enabled) {
                pressedAction_ = action;
                SetCapture(hwnd_);
                RequestRender();
            }
            return true;
        }
        case WM_LBUTTONUP: {
            const VideoDockAction pressed = pressedAction_;
            pressedAction_ = VideoDockAction::None;
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (pressed != VideoDockAction::None &&
                HitTestVideoDock(layout, x, y) == pressed) {
                ApplyDockAction(pressed);
            }
            if (pressed != VideoDockAction::None) {
                RequestRender();
            }
            return IsInsideVideoDock(layout, x, y);
        }
        case WM_CAPTURECHANGED:
            pressedAction_ = VideoDockAction::None;
            RequestRender();
            return true;
        case WM_LBUTTONDBLCLK: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            return IsInsideVideoDock(layout, x, y);
        }
        case WM_MOUSEWHEEL:
            // 右侧工具栏不拦截滚轮：悬浮在导航栏上方时仍执行正常的视频切换与音量调节。
            return false;
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) {
                return false;
            }
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (IsInsideVideoDock(layout, static_cast<float>(point.x),
                                  static_cast<float>(point.y))) {
                const VideoDockAction action =
                    HitTestVideoDock(layout, static_cast<float>(point.x),
                                     static_cast<float>(point.y));
                const bool enabled =
                    action == VideoDockAction::Delete ||
                    (action == VideoDockAction::Edit && CanEdit()) ||
                    (action == VideoDockAction::Reset && dirty_) ||
                    (action == VideoDockAction::Save && CanSave()) ||
                    (action == VideoDockAction::SaveAs && CanSaveAs());
                if (action != VideoDockAction::None) {
                    SetCursor(LoadCursorW(nullptr, enabled ? IDC_HAND : IDC_NO));
                } else {
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                }
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

bool VideoEditController::HandleCropMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const VideoCropLayout bar = CropLayout();
    const D2D1_RECT_F video = VideoContentRect();
    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (cropDragging_) {
                UpdateCropDrag(x, y);
                RequestRender();
                return true;
            }
            int nextRatio = -1;
            for (int index = 0; index < 6; ++index) {
                if (InRect(bar.ratios[index], x, y)) {
                    nextRatio = index;
                }
            }
            int nextButton = 0;
            if (InRect(bar.cancel, x, y)) {
                nextButton = 1;
            } else if (InRect(bar.apply, x, y)) {
                nextButton = 2;
            }
            const bool lengthHover = InRect(bar.lengthChip, x, y);
            if (nextRatio != hoverCropRatio_ || nextButton != hoverCropButton_ ||
                lengthHover != hoverCropLength_) {
                hoverCropRatio_ = nextRatio;
                hoverCropButton_ = nextButton;
                hoverCropLength_ = lengthHover;
                RequestRender();
            }
            return InRect(bar.bar, x, y) || InRect(video, x, y) || y >= topBarHeight_;
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            for (int index = 0; index < 6; ++index) {
                if (InRect(bar.ratios[index], x, y)) {
                    pressedCropButton_ = 10 + index;
                    ApplyCropPreset(index);
                    return true;
                }
            }
            if (InRect(bar.lengthChip, x, y)) {
                ShowTrimTool();
                return true;
            }
            if (InRect(bar.cancel, x, y)) {
                pressedCropButton_ = 1;
                RequestRender();
                return true;
            }
            if (InRect(bar.apply, x, y)) {
                pressedCropButton_ = 2;
                RequestRender();
                return true;
            }
            if (InRect(video, x, y)) {
                const CropTarget target = HitTestCrop(x, y);
                if (target != CropTarget::None) {
                    cropTarget_ = target;
                    cropDragging_ = true;
                    cropDragStartRect_ = cropRect_;
                    cropDragLast_ = D2D1::Point2F(x, y);
                    SetCapture(hwnd_);
                }
                return true;
            }
            return y >= topBarHeight_;
        }
        case WM_LBUTTONUP: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const bool wasDragging = cropDragging_;
            cropDragging_ = false;
            cropTarget_ = CropTarget::None;
            if (wasDragging) {
                ReleaseCapture();
            }
            const bool cancelPressed = pressedCropButton_ == 1 && InRect(bar.cancel, x, y);
            const bool applyPressed = pressedCropButton_ == 2 && InRect(bar.apply, x, y);
            pressedCropButton_ = 0;
            if (cancelPressed) {
                ExitEdit(false);
            } else if (applyPressed) {
                ExitEdit(true);
            }
            RequestRender();
            if (!wasDragging && y < topBarHeight_) {
                return false;
            }
            return true;
        }
        case WM_KEYDOWN: {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const float steps = shift ? 10.0f : 1.0f;
            const float dx = steps / std::max(1, probe_.displayWidth);
            const float dy = steps / std::max(1, probe_.displayHeight);
            if (wParam == VK_ESCAPE) {
                if (cropDragging_) {
                    // 拖拽中 Esc 只取消本次拖拽并恢复按下前裁剪框，不退出编辑会话。
                    cropRect_ = cropDragStartRect_;
                    cropDragging_ = false;
                    cropTarget_ = CropTarget::None;
                    if (GetCapture() == hwnd_) {
                        ReleaseCapture();
                    }
                    RequestRender();
                    return true;
                }
                ExitEdit(false);
                return true;
            }
            if (wParam == VK_RETURN) {
                ExitEdit(true);
                return true;
            }
            if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_UP ||
                wParam == VK_DOWN) {
                const float width = cropRect_.right - cropRect_.left;
                const float height = cropRect_.bottom - cropRect_.top;
                if (wParam == VK_LEFT) {
                    cropRect_.left = std::max(0.0f, cropRect_.left - dx);
                    cropRect_.right = cropRect_.left + width;
                } else if (wParam == VK_RIGHT) {
                    cropRect_.left = std::min(1.0f - width, cropRect_.left + dx);
                    cropRect_.right = cropRect_.left + width;
                } else if (wParam == VK_UP) {
                    cropRect_.top = std::max(0.0f, cropRect_.top - dy);
                    cropRect_.bottom = cropRect_.top + height;
                } else {
                    cropRect_.top = std::min(1.0f - height, cropRect_.top + dy);
                    cropRect_.bottom = cropRect_.top + height;
                }
                RequestRender();
                return true;
            }
            return false;
        }
        case WM_MOUSEWHEEL:
        case WM_LBUTTONDBLCLK:
            return true;
        case WM_CAPTURECHANGED:
            cropDragging_ = false;
            cropTarget_ = CropTarget::None;
            return false;
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) {
                return false;
            }
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (static_cast<float>(point.y) < topBarHeight_) {
                return false;
            }
            const float x = static_cast<float>(point.x);
            const float y = static_cast<float>(point.y);
            const CropTarget target = HitTestCrop(x, y);
            if (target == CropTarget::TopLeft || target == CropTarget::BottomRight) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENWSE));
            } else if (target == CropTarget::TopRight ||
                       target == CropTarget::BottomLeft) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENESW));
            } else if (target == CropTarget::Left || target == CropTarget::Right) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            } else if (target == CropTarget::Top || target == CropTarget::Bottom) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            } else if (target == CropTarget::Move) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            } else if (InRect(bar.bar, x, y)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
            } else if (InRect(video, x, y)) {
                SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            } else {
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            return true;
        }
        default:
            return false;
    }
}

bool VideoEditController::HandleTrimMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const VideoTrimLayout layout = TrimLayout();
    VideoPresenter* video = session_.video();
    const double duration = probe_.duration > 0.0 ? probe_.duration : 1.0;
    const float inRatio =
        static_cast<float>(std::clamp(trimIn_ / duration, 0.0, 1.0));
    const float outRatio =
        static_cast<float>(std::clamp(trimOut_ / duration, 0.0, 1.0));
    const auto timeAt = [&](float x) {
        const double ratio = static_cast<double>(HorizontalRatio(layout.track, x));
        return duration * ratio;
    };
    const auto hitTest = [&](float x, float y) {
        if (InRect(layout.play, x, y)) {
            return TrimPart::Play;
        }
        if (InRect(layout.cropTool, x, y)) {
            return TrimPart::CropTool;
        }
        if (InRect(layout.cancel, x, y)) {
            return TrimPart::Cancel;
        }
        if (InRect(layout.apply, x, y)) {
            return TrimPart::Apply;
        }
        const D2D1_RECT_F trackArea = D2D1::RectF(
            layout.track.left, layout.track.top - 10.0f * dpiScale_, layout.track.right,
            layout.track.bottom + 10.0f * dpiScale_);
        if (InRect(trackArea, x, y)) {
            const float inX =
                layout.track.left + inRatio * (layout.track.right - layout.track.left);
            const float outX =
                layout.track.left + outRatio * (layout.track.right - layout.track.left);
            const float threshold = 10.0f * std::max(1.0f, dpiScale_);
            if (std::abs(x - inX) <= threshold) {
                return TrimPart::InHandle;
            }
            if (std::abs(x - outX) <= threshold) {
                return TrimPart::OutHandle;
            }
            return TrimPart::Track;
        }
        return TrimPart::None;
    };

    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (trimDragging_ && video != nullptr) {
                const double frameDuration = 1.0 / std::max(1.0, probe_.averageFrameRate);
                const double minimum = std::max(0.1, frameDuration);
                const double time = timeAt(x);
                const double previousIn = trimIn_;
                const double previousOut = trimOut_;
                if (trimInDragging_) {
                    trimIn_ = std::clamp(time, 0.0, trimOut_ - minimum);
                } else {
                    trimOut_ = std::clamp(time, trimIn_ + minimum, duration);
                }
                // 拖动期间只更新 UI，不向 mpv 发 seek；松手后再做一次精确 seek。
                // 这样滑柄与读数始终跟随鼠标，不会因解码定位而卡顿。
                if (std::abs(trimIn_ - previousIn) > 1e-6 ||
                    std::abs(trimOut_ - previousOut) > 1e-6) {
                    RequestRender();
                }
                return true;
            }
            const TrimPart next = hitTest(x, y);
            if (next != trimHover_) {
                trimHover_ = next;
                RequestRender();
            }
            RECT client{};
            GetClientRect(hwnd_, &client);
            const bool overVideo = y < layout.bar.top &&
                                   y > topBarHeight_;
            return InRect(layout.bar, x, y) || overVideo;
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const TrimPart part = hitTest(x, y);
            trimPressed_ = part;
            if (part == TrimPart::Play && video != nullptr) {
                const double position = video->Position();
                if (position >= trimOut_ - 0.001) {
                    video->SeekTo(trimIn_);
                }
                video->TogglePause();
                return true;
            }
            if (part == TrimPart::CropTool) {
                ShowCropTool();
                return true;
            }
            if (part == TrimPart::Cancel) {
                return true;
            }
            if (part == TrimPart::Apply) {
                return true;
            }
            if (part == TrimPart::InHandle || part == TrimPart::OutHandle) {
                trimDragging_ = true;
                trimInDragging_ = part == TrimPart::InHandle;
                trimDragStartIn_ = trimIn_;
                trimDragStartOut_ = trimOut_;
                SetCapture(hwnd_);
                return true;
            }
            if (part == TrimPart::Track && video != nullptr) {
                const double time = std::clamp(timeAt(x), trimIn_, trimOut_);
                video->SeekTo(time);
                return true;
            }
            RECT client{};
            GetClientRect(hwnd_, &client);
            if (y < layout.bar.top && y > topBarHeight_ && video != nullptr) {
                const double position = video->Position();
                if (position >= trimOut_ - 0.001) {
                    video->SeekTo(trimIn_);
                }
                video->TogglePause();
                return true;
            }
            return InRect(layout.bar, x, y);
        }
        case WM_LBUTTONUP: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const TrimPart pressed = trimPressed_;
            trimPressed_ = TrimPart::None;
            const bool wasDragging = trimDragging_;
            if (trimDragging_) {
                trimDragging_ = false;
                if (video != nullptr) {
                    video->SeekTo(trimInDragging_ ? trimIn_ : trimOut_);
                }
                ReleaseCapture();
            }
            if (pressed == TrimPart::CropTool && InRect(layout.cropTool, x, y)) {
                ShowCropTool();
            } else if (pressed == TrimPart::Cancel && InRect(layout.cancel, x, y)) {
                ExitEdit(false);
            } else if (pressed == TrimPart::Apply && InRect(layout.apply, x, y)) {
                ExitEdit(true);
            }
            RequestRender();
            if (!wasDragging && y < topBarHeight_) {
                return false;
            }
            return true;
        }
        case WM_KEYDOWN: {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const double step = shift ? 1.0 : 1.0 / std::max(1.0, probe_.averageFrameRate);
            if (wParam == VK_ESCAPE) {
                if (trimDragging_) {
                    // 拖拽中 Esc 只取消本次拖拽并恢复按下前入出点，不退出编辑会话。
                    trimIn_ = trimDragStartIn_;
                    trimOut_ = trimDragStartOut_;
                    trimDragging_ = false;
                    if (GetCapture() == hwnd_) {
                        ReleaseCapture();
                    }
                    if (video != nullptr) {
                        video->SeekTo(trimInDragging_ ? trimIn_ : trimOut_);
                    }
                    RequestRender();
                    return true;
                }
                ExitEdit(false);
                return true;
            }
            if (wParam == VK_RETURN) {
                ExitEdit(true);
                return true;
            }
            if (wParam == VK_SPACE && video != nullptr) {
                if (video->Position() >= trimOut_ - 0.001) {
                    video->SeekTo(trimIn_);
                }
                video->TogglePause();
                return true;
            }
            if (wParam == VK_LEFT || wParam == VK_RIGHT) {
                const double direction = wParam == VK_LEFT ? -1.0 : 1.0;
                const double frameDuration = 1.0 / std::max(1.0, probe_.averageFrameRate);
                const double minimum = std::max(0.1, frameDuration);
                if (trimInDragging_) {
                    trimIn_ = std::clamp(trimIn_ + direction * step, 0.0, trimOut_ - minimum);
                } else {
                    trimOut_ = std::clamp(trimOut_ + direction * step, trimIn_ + minimum,
                                          duration);
                }
                if (video != nullptr) {
                    video->SeekTo(trimInDragging_ ? trimIn_ : trimOut_);
                }
                RequestRender();
                return true;
            }
            return false;
        }
        case WM_MOUSEWHEEL:
        case WM_LBUTTONDBLCLK:
            return true;
        case WM_CAPTURECHANGED:
            trimDragging_ = false;
            return false;
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) {
                return false;
            }
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (static_cast<float>(point.y) < topBarHeight_) {
                return false;
            }
            const float x = static_cast<float>(point.x);
            const float y = static_cast<float>(point.y);
            const TrimPart part = hitTest(x, y);
            if (part == TrimPart::InHandle || part == TrimPart::OutHandle) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            } else if (part != TrimPart::None) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
            } else if (y < layout.bar.top && y > topBarHeight_) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
            } else {
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            return true;
        }
        default:
            return false;
    }
}

bool VideoEditController::HandleExportingMessage(UINT message, WPARAM wParam,
                                                 LPARAM lParam) {
    const VideoExportLayout layout = ExportLayout();
    const auto overTitleBar = [this](LPARAM value) {
        return static_cast<float>(GET_Y_LPARAM(value)) < topBarHeight_;
    };
    switch (message) {
        case WM_MOUSEMOVE: {
            if (overTitleBar(lParam)) {
                return false;
            }
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            const bool hover = InRect(layout.cancel, x, y);
            if (hover != hoverExportCancel_) {
                hoverExportCancel_ = hover;
                RequestRender();
            }
            return true;
        }
        case WM_LBUTTONDOWN: {
            if (overTitleBar(lParam)) {
                return false;
            }
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (InRect(layout.cancel, x, y)) {
                CancelExportWithConfirm();
            }
            return true;
        }
        case WM_LBUTTONUP:
            if (overTitleBar(lParam)) {
                return false;
            }
            return true;
        case WM_LBUTTONDBLCLK:
        case WM_MOUSEWHEEL:
            return true;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                CancelExportWithConfirm();
            }
            return true;
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) {
                return false;
            }
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd_, &point);
            if (static_cast<float>(point.y) < topBarHeight_) {
                return false;
            }
            SetCursor(LoadCursorW(nullptr,
                                  InRect(layout.cancel, static_cast<float>(point.x),
                                         static_cast<float>(point.y))
                                      ? IDC_HAND
                                      : IDC_ARROW));
            return true;
        }
        default:
            return false;
    }
}

bool VideoEditController::HandlePopupMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const VideoConfirmLayout layout = ConfirmLayout();
    switch (message) {
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            ConfirmPart next = ConfirmPart::None;
            if (InRect(layout.primary, x, y)) {
                next = ConfirmPart::Primary;
            } else if (InRect(layout.cancel, x, y)) {
                next = ConfirmPart::Cancel;
            }
            if (next != hoverConfirm_) {
                hoverConfirm_ = next;
                RequestRender();
            }
            return InRect(layout.popup, x, y);
        }
        case WM_LBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (y < topBarHeight_) {
                return false;
            }
            if (!InRect(layout.popup, x, y)) {
                popup_ = Popup::None;
                afterExportAction_ = nullptr;
                RequestRender();
                return true;
            }
            if (InRect(layout.primary, x, y)) {
                pressedConfirm_ = ConfirmPart::Primary;
            } else if (InRect(layout.cancel, x, y)) {
                pressedConfirm_ = ConfirmPart::Cancel;
            }
            RequestRender();
            return true;
        }
        case WM_LBUTTONUP: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (y < topBarHeight_) {
                pressedConfirm_ = ConfirmPart::None;
                return false;
            }
            const ConfirmPart pressed = pressedConfirm_;
            pressedConfirm_ = ConfirmPart::None;
            if (pressed == ConfirmPart::Primary && InRect(layout.primary, x, y)) {
                const Popup popup = popup_;
                popup_ = Popup::None;
                if (popup == Popup::Overwrite) {
                    StartExport(true, currentPath_);
                } else if (popup == Popup::DropItems) {
                    StartExport(false, pendingExportTarget_);
                }
            } else if (pressed == ConfirmPart::Cancel && InRect(layout.cancel, x, y)) {
                popup_ = Popup::None;
                afterExportAction_ = nullptr;
            }
            RequestRender();
            return true;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                popup_ = Popup::None;
                afterExportAction_ = nullptr;
                RequestRender();
                return true;
            }
            if (wParam == VK_RETURN) {
                const Popup popup = popup_;
                popup_ = Popup::None;
                if (popup == Popup::Overwrite) {
                    StartExport(true, currentPath_);
                } else if (popup == Popup::DropItems) {
                    StartExport(false, pendingExportTarget_);
                }
                RequestRender();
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
            if (static_cast<float>(point.y) < topBarHeight_) {
                return false;
            }
            const bool overButton =
                InRect(layout.primary, static_cast<float>(point.x),
                       static_cast<float>(point.y)) ||
                InRect(layout.cancel, static_cast<float>(point.x),
                       static_cast<float>(point.y));
            SetCursor(LoadCursorW(nullptr, overButton ? IDC_HAND : IDC_ARROW));
            return true;
        }
        case WM_MOUSEWHEEL:
        case WM_LBUTTONDBLCLK:
            return true;
        case WM_CAPTURECHANGED:
            pressedConfirm_ = ConfirmPart::None;
            return false;
        default:
            return false;
    }
}

}  // namespace mediapeek
