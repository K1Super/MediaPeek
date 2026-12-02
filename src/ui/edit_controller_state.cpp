#include "ui/edit_controller.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "shell/file_dialog.h"

namespace mediapeek {

void EditController::ResetState() {
    state_ = EditState{};
    cropSessionState_ = EditState{};
    dirty_ = false;
    savedPreview_ = false;
    cropping_ = false;
    popup_ = EditPopup::None;
    angleDragging_ = false;
    cropDragging_ = false;
    cropPreset_ = 0;
    closeAfterSave_ = false;
    pendingLeaveAction_ = nullptr;
    hoverHint_.Reset();
}

void EditController::RecomputeDirty() {
    dirty_ = !EditStateIsIdentity(state_, caps_.logicalWidth, caps_.logicalHeight);
}

bool EditController::HasPreview() const {
    return hasSource_ && (dirty_ || cropping_ || savedPreview_);
}

void EditController::SyncViewToState() {
    const ImageBitmap* image = CurrentImage();
    if (!hasSource_ || image == nullptr) {
        return;
    }
    EditState preview = state_;
    if (cropping_) {
        preview.cropLeft = 0.0f;
        preview.cropTop = 0.0f;
        preview.cropRight = 1.0f;
        preview.cropBottom = 1.0f;
    }
    const EditGeometry geometry =
        ComputeEditGeometry(preview, caps_.logicalWidth, caps_.logicalHeight, image->width,
                            image->height);
    if (cropping_) {
        viewState_.SetContentSize(geometry.canvasWidth, geometry.canvasHeight);
    } else {
        viewState_.SetContentSize(geometry.outputWidth, geometry.outputHeight);
    }
    RequestRender();
}

bool EditController::PreviewOutputSize(uint32_t& width, uint32_t& height) const {
    const ImageBitmap* image = CurrentImage();
    if (!hasSource_ || image == nullptr) {
        return false;
    }
    EditState preview = state_;
    if (cropping_) {
        preview.cropLeft = 0.0f;
        preview.cropTop = 0.0f;
        preview.cropRight = 1.0f;
        preview.cropBottom = 1.0f;
    }
    const EditGeometry geometry =
        ComputeEditGeometry(preview, caps_.logicalWidth, caps_.logicalHeight, image->width,
                            image->height);
    width = geometry.outputWidth;
    height = geometry.outputHeight;
    return width > 0 && height > 0;
}

D2D1_MATRIX_3X2_F EditController::PreviewMatrix() const {
    const ImageBitmap* image = CurrentImage();
    if (!hasSource_ || image == nullptr) {
        return D2D1::Matrix3x2F::Identity();
    }
    EditState preview = state_;
    if (cropping_) {
        preview.cropLeft = 0.0f;
        preview.cropTop = 0.0f;
        preview.cropRight = 1.0f;
        preview.cropBottom = 1.0f;
    }
    return ComputeEditGeometry(preview, caps_.logicalWidth, caps_.logicalHeight, image->width,
                               image->height)
        .textureToOutput;
}

void EditController::SetAngleFromTrack(const EditOverlayLayout& layout, float x) {
    const float width = std::max(1.0f, layout.angleTrack.right - layout.angleTrack.left);
    const float ratio = std::clamp((x - layout.angleTrack.left) / width, 0.0f, 1.0f);
    SetAngleDegrees(static_cast<double>(ratio * 90.0f - 45.0f));
}

void EditController::SetAngleDegrees(double degrees) {
    if (!hasSource_ || saving_ || session_.reload_pending()) {
        return;
    }
    degrees = std::clamp(degrees, -45.0, 45.0);
    if (std::abs(degrees) < 0.0001) {
        degrees = 0.0;
    }
    if (std::abs(degrees - state_.angleDegrees) < 0.0001) {
        return;
    }
    if (!cropping_) {
        state_.angleDegrees = degrees;
        RecomputeDirty();
        SyncViewToState();
        return;
    }
    // 任意角度会改变内接画布尺寸；按比例换算裁剪框，角度变化与归零时选框才能在
    // 画面中保持相对位置，不会相对已选内容漂移，也不会用旧画布尺寸归一化裁剪结果。
    const float previousWidth = cropCanvasWidth_;
    const float previousHeight = cropCanvasHeight_;
    state_.angleDegrees = degrees;
    RecomputeDirty();
    RefreshCropCanvas();
    cropRect_ = ScaleCropRect(cropRect_, previousWidth, previousHeight, cropCanvasWidth_,
                              cropCanvasHeight_);
    ClampCropRectToCanvas();
    SyncViewToState();
}

void EditController::RefreshCropCanvas() {
    const ImageBitmap* image = CurrentImage();
    if (!cropping_ || image == nullptr) {
        return;
    }
    EditState base = state_;
    base.cropLeft = 0.0f;
    base.cropTop = 0.0f;
    base.cropRight = 1.0f;
    base.cropBottom = 1.0f;
    const EditGeometry geometry =
        ComputeEditGeometry(base, caps_.logicalWidth, caps_.logicalHeight, image->width,
                            image->height);
    cropCanvasWidth_ = static_cast<float>(geometry.canvasWidth);
    cropCanvasHeight_ = static_cast<float>(geometry.canvasHeight);
}

void EditController::ClampCropRectToCanvas() {
    if (cropCanvasWidth_ <= 0.0f || cropCanvasHeight_ <= 0.0f) {
        return;
    }
    const float minSize =
        std::max(8.0f, std::min(cropCanvasWidth_, cropCanvasHeight_) * 0.02f);
    cropRect_ = ClampCropToCanvas(cropRect_, cropCanvasWidth_, cropCanvasHeight_, minSize);
}

void EditController::Rotate(int quarters) {
    if (!hasSource_ || saving_ || session_.reload_pending()) {
        return;
    }
    const int steps = ((quarters % 4) + 4) % 4;
    state_.rotationQuarterTurns = ((state_.rotationQuarterTurns + quarters) % 4 + 4) % 4;
    if (EditStateHasCrop(state_) && (steps == 1 || steps == 3)) {
        CropRect crop{state_.cropLeft, state_.cropTop, state_.cropRight, state_.cropBottom};
        crop = steps == 1 ? RotateCropClockwise(crop) : RotateCropCounterClockwise(crop);
        state_.cropLeft = crop.left;
        state_.cropTop = crop.top;
        state_.cropRight = crop.right;
        state_.cropBottom = crop.bottom;
    }
    if (cropping_ && (steps == 1 || steps == 3)) {
        cropRect_ = steps == 1 ? RotateCropRectClockwise(cropRect_, cropCanvasHeight_)
                               : RotateCropRectCounterClockwise(cropRect_, cropCanvasWidth_);
        RefreshCropCanvas();
        ClampCropRectToCanvas();
        // 非等边比例预设随画面方向互换后不再成立，回到自由比例避免下一次拖拽跳变。
        if (cropPreset_ > 2) {
            cropPreset_ = 0;
        }
    }
    RecomputeDirty();
    SyncViewToState();
}

void EditController::Flip(bool horizontal) {
    if (!hasSource_ || saving_ || session_.reload_pending()) {
        return;
    }
    // 翻转语义以当前画面方向为准：奇数个 90° 旋转后，画面水平翻转对应源的垂直翻转。
    const bool axisSwapped = state_.rotationQuarterTurns % 2 == 1;
    if (horizontal != axisSwapped) {
        state_.flipHorizontal = !state_.flipHorizontal;
    } else {
        state_.flipVertical = !state_.flipVertical;
    }
    if (EditStateHasCrop(state_)) {
        CropRect crop{state_.cropLeft, state_.cropTop, state_.cropRight, state_.cropBottom};
        crop = horizontal ? FlipCropHorizontal(crop) : FlipCropVertical(crop);
        state_.cropLeft = crop.left;
        state_.cropTop = crop.top;
        state_.cropRight = crop.right;
        state_.cropBottom = crop.bottom;
    }
    if (cropping_) {
        cropRect_ = horizontal ? FlipCropRectHorizontal(cropRect_, cropCanvasWidth_)
                               : FlipCropRectVertical(cropRect_, cropCanvasHeight_);
    }
    RecomputeDirty();
    SyncViewToState();
}

void EditController::EnterCrop() {
    const ImageBitmap* image = CurrentImage();
    if (!hasSource_ || saving_ || session_.reload_pending() || image == nullptr) {
        return;
    }
    // 裁剪按事务处理：进入时记录已提交状态，取消时才能连同会话内的旋转与翻转一起回滚。
    cropSessionState_ = state_;
    EditState base = state_;
    base.cropLeft = 0.0f;
    base.cropTop = 0.0f;
    base.cropRight = 1.0f;
    base.cropBottom = 1.0f;
    const EditGeometry geometry =
        ComputeEditGeometry(base, caps_.logicalWidth, caps_.logicalHeight, image->width,
                            image->height);
    cropCanvasWidth_ = static_cast<float>(geometry.canvasWidth);
    cropCanvasHeight_ = static_cast<float>(geometry.canvasHeight);
    cropPreset_ = 0;
    cropRect_ = CropRect{state_.cropLeft * cropCanvasWidth_, state_.cropTop * cropCanvasHeight_,
                         state_.cropRight * cropCanvasWidth_,
                         state_.cropBottom * cropCanvasHeight_};
    cropRect_ = ClampCropToCanvas(cropRect_, cropCanvasWidth_, cropCanvasHeight_,
                                  std::max(16.0f, cropCanvasWidth_ * 0.05f));
    if (cropRect_.right - cropRect_.left < 16.0f ||
        cropRect_.bottom - cropRect_.top < 16.0f) {
        cropRect_ = MakeFullCrop(cropCanvasWidth_, cropCanvasHeight_);
    }
    cropping_ = true;
    popup_ = EditPopup::None;
    pressedAction_ = EditAction::None;
    angleDragging_ = false;
    hoverCropTransform_ = -1;
    hoverCropRatio_ = -1;
    hoverCropButton_ = 0;
    hoverHint_.Reset();
    viewState_.ResetRotation();
    SyncViewToState();
    viewState_.FitToViewport();
    RequestRender();
}

void EditController::ExitCrop(bool apply) {
    if (!cropping_) {
        return;
    }
    if (apply && cropCanvasWidth_ > 0.0f && cropCanvasHeight_ > 0.0f) {
        const CropRect clamped = ClampCropToCanvas(
            cropRect_, cropCanvasWidth_, cropCanvasHeight_,
            std::max(1.0f, std::min(cropCanvasWidth_, cropCanvasHeight_) * 0.01f));
        state_.cropLeft = std::clamp(clamped.left / cropCanvasWidth_, 0.0f, 1.0f);
        state_.cropTop = std::clamp(clamped.top / cropCanvasHeight_, 0.0f, 1.0f);
        state_.cropRight = std::clamp(clamped.right / cropCanvasWidth_, 0.0f, 1.0f);
        state_.cropBottom = std::clamp(clamped.bottom / cropCanvasHeight_, 0.0f, 1.0f);
        NormalizeEditState(state_);
    } else if (!apply) {
        // 取消必须恢复进入裁剪前的完整状态，只丢弃裁剪矩形会让会话内的
        // 自由旋转、90° 旋转与翻转在取消后继续生效并被保存。
        state_ = cropSessionState_;
        NormalizeEditState(state_);
    }
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    cropping_ = false;
    angleDragging_ = false;
    cropDragging_ = false;
    cropPreset_ = 0;
    popup_ = EditPopup::None;
    hoverAction_ = EditAction::None;
    pressedAction_ = EditAction::None;
    hoverCropHit_ = CropHit::None;
    hoverCropTransform_ = -1;
    hoverCropRatio_ = -1;
    hoverCropButton_ = 0;
    hoverHint_.Reset();
    RecomputeDirty();
    SyncViewToState();
}

void EditController::ApplyCropPreset(int preset) {
    if (!cropping_) {
        return;
    }
    cropPreset_ = preset;
    if (preset == 0) {
        return;
    }
    if (preset == 1) {
        cropRect_ = MakeFullCrop(cropCanvasWidth_, cropCanvasHeight_);
    } else {
        const float aspect = CropAspectPreset(preset, cropCanvasWidth_, cropCanvasHeight_);
        cropRect_ = FitCropAspect(cropCanvasWidth_, cropCanvasHeight_, aspect);
    }
    RequestRender();
}

bool EditController::RequiresJpegReencode() const {
    return caps_.container == SourceContainer::Jpeg &&
           (std::abs(state_.angleDegrees) > 0.0001 || EditStateHasCrop(state_));
}

bool EditController::WithinMemoryBudget() const {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) {
        return true;
    }
    const ImageBitmap* image = CurrentImage();
    if (image == nullptr) {
        return false;
    }
    EditState base = state_;
    base.cropLeft = 0.0f;
    base.cropTop = 0.0f;
    base.cropRight = 1.0f;
    base.cropBottom = 1.0f;
    const EditGeometry geometry =
        ComputeEditGeometry(base, caps_.logicalWidth, caps_.logicalHeight, image->width,
                            image->height);
    const uint64_t pixels =
        static_cast<uint64_t>(geometry.canvasWidth) * geometry.canvasHeight;
    const uint64_t budget =
        std::min<uint64_t>(3ull * 1024ull * 1024ull * 1024ull, status.ullAvailPhys / 2);
    const uint64_t estimate = pixels * 20ull;
    if (estimate > budget) {
        if (setStatus_) {
            setStatus_(L"图像过大，内存预算不足", true);
        }
        return false;
    }
    return true;
}

void EditController::ApplyAction(EditAction action) {
    switch (action) {
        case EditAction::RotateLeft:
            Rotate(3);
            break;
        case EditAction::RotateRight:
            Rotate(1);
            break;
        case EditAction::ToggleAngle:
            popup_ = popup_ == EditPopup::Angle ? EditPopup::None : EditPopup::Angle;
            RequestRender();
            break;
        case EditAction::FlipHorizontal:
            Flip(true);
            break;
        case EditAction::FlipVertical:
            Flip(false);
            break;
        case EditAction::ToggleCrop:
            EnterCrop();
            break;
        case EditAction::Reset:
            ResetState();
            SyncViewToState();
            break;
        case EditAction::Save:
            RequestSave();
            break;
        case EditAction::SaveAs:
            popup_ = EditPopup::None;
            RequestSaveAs();
            break;
        case EditAction::Delete:
            if (!saving_ && !session_.reload_pending()) {
                session_.DeleteCurrent(false);
            }
            break;
        case EditAction::CancelSave:
            if (saving_) {
                saveCancel_.store(true);
                saveStatus_ = L"正在取消…";
                RequestRender();
            }
            break;
        case EditAction::AngleReset:
            SetAngleDegrees(0.0);
            break;
        case EditAction::ConfirmOverwrite:
            popup_ = EditPopup::None;
            skipConfirmation_ = popupSkip_;
            PersistSkipConfirmation(popupSkip_);
            StartOverwriteSave(RequiresJpegReencode());
            break;
        case EditAction::ConfirmSaveAs:
            popup_ = EditPopup::None;
            RequestSaveAs();
            break;
        case EditAction::CancelPopup:
            popup_ = EditPopup::None;
            closeAfterSave_ = false;
            pendingLeaveAction_ = nullptr;
            RequestRender();
            break;
        case EditAction::ToggleSkip:
            popupSkip_ = !popupSkip_;
            RequestRender();
            break;
        case EditAction::NonPerfectPng: {
            popup_ = EditPopup::None;
            const std::optional<std::wstring> path =
                PromptSaveImageFile(hwnd_, DefaultSaveName(L".png"), L".png");
            if (path) {
                StartSaveAs(*path, true);
            } else {
                pendingLeaveAction_ = nullptr;
                closeAfterSave_ = false;
            }
            break;
        }
        case EditAction::NonPerfectLossy:
            popup_ = EditPopup::None;
            StartOverwriteSave(true);
            break;
        case EditAction::CropAspectFree:
            ApplyCropPreset(0);
            break;
        case EditAction::CropAspectOriginal:
            ApplyCropPreset(1);
            break;
        case EditAction::CropAspectSquare:
            ApplyCropPreset(2);
            break;
        case EditAction::CropAspectFourThree:
            ApplyCropPreset(3);
            break;
        case EditAction::CropAspectThreeTwo:
            ApplyCropPreset(4);
            break;
        case EditAction::CropAspectSixteenNine:
            ApplyCropPreset(5);
            break;
        case EditAction::CropApply:
            ExitCrop(true);
            break;
        case EditAction::CropCancel:
            ExitCrop(false);
            break;
        case EditAction::None:
            break;
    }
}

}  // namespace mediapeek
