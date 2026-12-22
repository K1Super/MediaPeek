#include "ui/image_edit/edit_controller.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "foundation/shell/file_dialog.h"

namespace mediapeek {

void EditController::ResetState() {
    state_ = EditState{};
    cropSessionState_ = EditState{};
    dirty_ = false;
    savedPreview_ = false;
    cropping_ = false;
    EndCropTransition();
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
    // 方向类操作会改变画面朝向或几何，过渡立即收束，避免插值中镜像/旋转不同步。
    EndCropTransition();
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
    EndCropTransition();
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
    EndCropTransition();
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
    // 记录进入前的完整画面变换，进入后从该位置连续收敛到裁剪画布。
    BeginCropTransition();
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
    hoverAction_ = EditAction::None;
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
    EndCropTransition();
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

void EditController::BeginCropTransition() {
    // 进入前的总变换：纹理→预览输出→屏幕；之后插值到裁剪画布的最终变换。
    const D2D1_MATRIX_3X2_F viewTransform = viewState_.Transform();
    DecomposeTransition(PreviewMatrix() * viewTransform, transitionFrom_);
    transitionActive_ = true;
    transitionStartMs_ = GetTickCount64();
    transitionRaw_ = 0.0f;
    transitionEase_ = 0.0f;
}

void EditController::EndCropTransition() {
    transitionActive_ = false;
    transitionStartMs_ = 0;
    transitionRaw_ = 0.0f;
    transitionEase_ = 0.0f;
}

void EditController::UpdateTransition() {
    if (!transitionActive_) {
        return;
    }
    const ULONGLONG elapsed = GetTickCount64() - transitionStartMs_;
    transitionRaw_ = std::clamp(
        static_cast<float>(elapsed) / static_cast<float>(kCropTransitionMs), 0.0f, 1.0f);
    transitionEase_ = EaseOutCubic(transitionRaw_);
    if (transitionRaw_ >= 1.0f) {
        transitionActive_ = false;
    }
}

void EditController::DecomposeTransition(const D2D1_MATRIX_3X2_F& matrix,
                                         TransitionTransform& out) {
    const float scale = std::hypot(matrix._11, matrix._21);
    out.angle = std::atan2(matrix._21, matrix._11);
    out.scale = std::max(scale, 1e-6f);
    out.mirrored = matrix._11 * matrix._22 - matrix._12 * matrix._21 < 0.0f;
    out.dx = matrix._31;
    out.dy = matrix._32;
}

D2D1_MATRIX_3X2_F EditController::ComposeTransition(const TransitionTransform& params) {
    const float cosine = std::cos(params.angle) * params.scale;
    const float sine = std::sin(params.angle) * params.scale;
    if (params.mirrored) {
        return D2D1::Matrix3x2F(cosine, sine, sine, -cosine, params.dx, params.dy);
    }
    return D2D1::Matrix3x2F(cosine, -sine, sine, cosine, params.dx, params.dy);
}

D2D1_MATRIX_3X2_F EditController::InvertMatrix(const D2D1_MATRIX_3X2_F& matrix) {
    const float determinant = matrix._11 * matrix._22 - matrix._12 * matrix._21;
    if (std::abs(determinant) < 1e-8f) {
        return D2D1::Matrix3x2F::Identity();
    }
    const float inv11 = matrix._22 / determinant;
    const float inv12 = -matrix._12 / determinant;
    const float inv21 = -matrix._21 / determinant;
    const float inv22 = matrix._11 / determinant;
    const float inv31 = -(matrix._31 * inv11 + matrix._32 * inv21);
    const float inv32 = -(matrix._31 * inv12 + matrix._32 * inv22);
    return D2D1::Matrix3x2F(inv11, inv12, inv21, inv22, inv31, inv32);
}

float EditController::EaseOutCubic(float t) {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const float inverse = 1.0f - clamped;
    return 1.0f - inverse * inverse * inverse;
}

float EditController::SmoothStep(float t) {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    return clamped * clamped * (3.0f - 2.0f * clamped);
}

bool EditController::InterpolateTransition(const D2D1_MATRIX_3X2_F& viewTransform,
                                           D2D1_MATRIX_3X2_F& transform) const {
    if (!transitionActive_) {
        return false;
    }
    TransitionTransform target;
    DecomposeTransition(PreviewMatrix() * viewTransform, target);
    if (target.mirrored != transitionFrom_.mirrored) {
        // 镜像方向在过渡中被改变时直接落位，避免旋转与镜像混插产生错误画面。
        transform = PreviewMatrix() * viewTransform;
        return true;
    }
    constexpr float kPi = 3.14159265358979323846f;
    float deltaAngle = target.angle - transitionFrom_.angle;
    while (deltaAngle > kPi) {
        deltaAngle -= 2.0f * kPi;
    }
    while (deltaAngle < -kPi) {
        deltaAngle += 2.0f * kPi;
    }
    TransitionTransform current;
    current.angle = transitionFrom_.angle + deltaAngle * transitionEase_;
    current.scale =
        transitionFrom_.scale + (target.scale - transitionFrom_.scale) * transitionEase_;
    current.dx = transitionFrom_.dx + (target.dx - transitionFrom_.dx) * transitionEase_;
    current.dy = transitionFrom_.dy + (target.dy - transitionFrom_.dy) * transitionEase_;
    current.mirrored = target.mirrored;
    transform = ComposeTransition(current);
    return true;
}

bool EditController::AnimatedPreviewTransform(const D2D1_MATRIX_3X2_F& viewTransform,
                                              D2D1_MATRIX_3X2_F& transform) const {
    return InterpolateTransition(viewTransform, transform);
}

D2D1_MATRIX_3X2_F EditController::CropDisplayTransform() const {
    const D2D1_MATRIX_3X2_F viewTransform = viewState_.Transform();
    D2D1_MATRIX_3X2_F total;
    if (!InterpolateTransition(viewTransform, total)) {
        return viewTransform;
    }
    // 裁剪框与照片共用同一插值结果：先把画布坐标还原到纹理坐标，再走过渡总变换。
    return InvertMatrix(PreviewMatrix()) * total;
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
