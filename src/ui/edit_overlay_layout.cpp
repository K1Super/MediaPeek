#include "ui/edit_overlay_layout.h"

#include <algorithm>

namespace mediapeek {
namespace {

constexpr float kDockWidth = 48.0f;
constexpr float kDockGap = 8.0f;
constexpr float kButtonSize = 36.0f;
constexpr float kButtonGap = 4.0f;
constexpr float kDockPadding = 6.0f;
constexpr float kDockRightMargin = 8.0f;

const float kRatioWidths[6] = {40.0f, 44.0f, 36.0f, 40.0f, 40.0f, 48.0f};
constexpr float kRatioGap = 4.0f;
constexpr float kCropBarHeight = 38.0f;
constexpr float kCropBarPadding = 10.0f;
constexpr float kCropTransformSize = 26.0f;
constexpr float kCropTransformGap = 4.0f;
constexpr float kCropTransformGroupGap = 12.0f;

D2D1_RECT_F MakeRect(float left, float top, float right, float bottom) {
    return D2D1::RectF(left, top, right, bottom);
}

float DockHeight(int itemCount) {
    const int gapCount = itemCount > 1 ? itemCount - 1 : 0;
    return kDockPadding * 2.0f + kButtonSize * static_cast<float>(itemCount) +
           kButtonGap * static_cast<float>(gapCount);
}

}  // namespace

bool PointInRect(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

EditOverlayLayout ComputeEditOverlayLayout(float contentWidth, float contentHeight, float topBar,
                                           float dpiScale, bool saving, bool cropping,
                                           bool videoMode) {
    EditOverlayLayout layout;
    layout.videoMode = videoMode;
    (void)cropping;
    const float scale = std::max(1.0f, dpiScale);
    layout.content = MakeRect(0.0f, topBar, std::max(0.0f, contentWidth),
                              std::max(0.0f, contentHeight));
    const float dockLeft = std::max(0.0f, contentWidth - kDockWidth * scale -
                                               kDockRightMargin * scale);
    const float areaTop = topBar;
    const float areaHeight = std::max(0.0f, contentHeight - topBar);

    if (saving) {
        const float height = 116.0f * scale;
        const float top = areaTop + std::max(12.0f * scale, (areaHeight - height) * 0.5f);
        layout.saveBar =
            MakeRect(dockLeft, top, dockLeft + kDockWidth * scale, top + height);
        layout.saveCancel = MakeRect(layout.saveBar.left + 6.0f * scale,
                                     layout.saveBar.bottom - 42.0f * scale,
                                     layout.saveBar.right - 6.0f * scale,
                                     layout.saveBar.bottom - 6.0f * scale);
        return layout;
    }

    const int itemCount = 5;
    const float totalHeight = DockHeight(itemCount) * scale;
    const float dockTop =
        areaTop + std::max(12.0f * scale, (areaHeight - totalHeight) * 0.5f);
    layout.toolbar = MakeRect(dockLeft, dockTop, dockLeft + kDockWidth * scale,
                              dockTop + totalHeight);
    float cursor = layout.toolbar.top + kDockPadding * scale;
    for (int index = 0; index < itemCount; ++index) {
        layout.toolbarItems[index] =
            MakeRect(layout.toolbar.left + kDockPadding * scale, cursor,
                     layout.toolbar.left + kDockPadding * scale + kButtonSize * scale,
                     cursor + kButtonSize * scale);
        cursor += kButtonSize * scale;
        if (index < itemCount - 1) {
            cursor += kButtonGap * scale;
        }
    }

    float cropTotal = kCropBarPadding * 2.0f * scale;
    cropTotal += kCropTransformSize * 5.0f * scale + kCropTransformGap * 4.0f * scale +
                 kCropTransformGroupGap * scale;
    for (int index = 0; index < 6; ++index) {
        cropTotal += kRatioWidths[index] * scale;
        if (index < 5) {
            cropTotal += kRatioGap * scale;
        }
    }
    cropTotal += 14.0f * scale + 52.0f * scale + 6.0f * scale + 56.0f * scale;
    const float cropLeft = std::max(8.0f * scale, (contentWidth - cropTotal) * 0.5f);
    const float cropTop = std::max(topBar, contentHeight - 22.0f * scale - kCropBarHeight * scale);
    layout.cropBar = MakeRect(cropLeft, cropTop, cropLeft + cropTotal,
                              cropTop + kCropBarHeight * scale);
    float cropCursor = cropLeft + kCropBarPadding * scale;
    for (int index = 0; index < 5; ++index) {
        layout.cropTransforms[index] =
            MakeRect(cropCursor, layout.cropBar.top + 6.0f * scale,
                     cropCursor + kCropTransformSize * scale,
                     layout.cropBar.bottom - 6.0f * scale);
        cropCursor += kCropTransformSize * scale;
        if (index < 4) {
            cropCursor += kCropTransformGap * scale;
        }
    }
    cropCursor += kCropTransformGroupGap * scale;
    for (int index = 0; index < 6; ++index) {
        layout.cropRatios[index] =
            MakeRect(cropCursor, layout.cropBar.top + 6.0f * scale,
                     cropCursor + kRatioWidths[index] * scale,
                     layout.cropBar.bottom - 6.0f * scale);
        cropCursor += kRatioWidths[index] * scale;
        if (index < 5) {
            cropCursor += kRatioGap * scale;
        }
    }
    cropCursor += 14.0f * scale;
    layout.cropCancel =
        MakeRect(cropCursor, layout.cropBar.top + 6.0f * scale, cropCursor + 52.0f * scale,
                 layout.cropBar.bottom - 6.0f * scale);
    cropCursor += 52.0f * scale + 6.0f * scale;
    layout.cropApply =
        MakeRect(cropCursor, layout.cropBar.top + 6.0f * scale, cropCursor + 56.0f * scale,
                 layout.cropBar.bottom - 6.0f * scale);

    // 自由旋转弹层锚定裁剪底栏的自由旋转按钮，显示在底栏上方。
    const float angleWidth = 280.0f * scale;
    const float angleHeight = 64.0f * scale;
    const D2D1_RECT_F& freeRotate = layout.cropTransforms[1];
    float angleLeft = (freeRotate.left + freeRotate.right) * 0.5f - angleWidth * 0.5f;
    angleLeft = std::clamp(angleLeft, 8.0f * scale,
                           std::max(8.0f * scale, contentWidth - angleWidth - 8.0f * scale));
    const float angleTop =
        std::max(topBar + 8.0f * scale, layout.cropBar.top - 8.0f * scale - angleHeight);
    layout.anglePopup = MakeRect(angleLeft, angleTop, angleLeft + angleWidth,
                                 angleTop + angleHeight);
    layout.angleTrack = MakeRect(layout.anglePopup.left + 14.0f * scale,
                                 layout.anglePopup.top + 36.0f * scale,
                                 layout.anglePopup.right - 58.0f * scale,
                                 layout.anglePopup.top + 50.0f * scale);
    layout.angleReset = MakeRect(layout.anglePopup.right - 48.0f * scale,
                                 layout.anglePopup.top + 30.0f * scale,
                                 layout.anglePopup.right - 12.0f * scale,
                                 layout.anglePopup.top + 54.0f * scale);

    const float confirmWidth = 304.0f * scale;
    const float confirmHeight = 118.0f * scale;
    const D2D1_RECT_F& save = layout.toolbarItems[2];
    float confirmLeft = layout.toolbar.left - kDockGap * scale - confirmWidth;
    confirmLeft = std::max(8.0f * scale, confirmLeft);
    const float confirmTop = std::clamp(
        (save.top + save.bottom) * 0.5f - confirmHeight * 0.5f,
        topBar + 8.0f * scale, std::max(topBar + 8.0f * scale,
                                        contentHeight - confirmHeight - 8.0f * scale));
    layout.confirmPopup =
        MakeRect(confirmLeft, confirmTop, confirmLeft + confirmWidth,
                 confirmTop + confirmHeight);
    layout.confirmPrimary = MakeRect(confirmLeft + 14.0f * scale, confirmTop + 52.0f * scale,
                                     confirmLeft + 78.0f * scale, confirmTop + 80.0f * scale);
    layout.confirmSecondary =
        MakeRect(confirmLeft + 84.0f * scale, confirmTop + 52.0f * scale,
                 confirmLeft + 158.0f * scale, confirmTop + 80.0f * scale);
    layout.confirmCancel = MakeRect(confirmLeft + confirmWidth - 66.0f * scale,
                                    confirmTop + 52.0f * scale,
                                    confirmLeft + confirmWidth - 14.0f * scale,
                                    confirmTop + 80.0f * scale);
    layout.confirmCheck = MakeRect(confirmLeft + 14.0f * scale, confirmTop + 90.0f * scale,
                                   confirmLeft + 26.0f * scale, confirmTop + 102.0f * scale);
    return layout;
}

EditOverlayHit HitTestEditOverlay(const EditOverlayLayout& layout, EditPopup popup,
                                  bool saving, float x, float y) {
    EditOverlayHit hit;
    if (saving) {
        if (PointInRect(layout.saveBar, x, y)) {
            hit.insideToolbar = true;
            if (PointInRect(layout.saveCancel, x, y)) {
                hit.action = EditAction::CancelSave;
            }
        }
        return hit;
    }

    if (layout.videoMode) {
        if (PointInRect(layout.toolbar, x, y)) {
            hit.insideToolbar = true;
            const EditAction actions[5] = {
                EditAction::ToggleCrop, EditAction::TrimVideo, EditAction::Save,
                EditAction::SaveAs,     EditAction::Delete,
            };
            for (int index = 0; index < 5; ++index) {
                if (PointInRect(layout.toolbarItems[index], x, y)) {
                    hit.action = actions[index];
                    return hit;
                }
            }
        }
        return hit;
    }

    if (PointInRect(layout.toolbar, x, y)) {
        hit.insideToolbar = true;
        const EditAction actions[5] = {
            EditAction::ToggleCrop, EditAction::Reset, EditAction::Save,
            EditAction::SaveAs,     EditAction::Delete,
        };
        for (int index = 0; index < 5; ++index) {
            if (PointInRect(layout.toolbarItems[index], x, y)) {
                hit.action = actions[index];
                return hit;
            }
        }
        return hit;
    }

    if (popup == EditPopup::Angle && PointInRect(layout.anglePopup, x, y)) {
        hit.insidePopup = true;
        if (PointInRect(layout.angleTrack, x, y) || PointInRect(layout.angleReset, x, y)) {
            hit.action = PointInRect(layout.angleReset, x, y) ? EditAction::AngleReset
                                                              : EditAction::None;
        }
        return hit;
    }
    if ((popup == EditPopup::Overwrite || popup == EditPopup::NonPerfect) &&
        PointInRect(layout.confirmPopup, x, y)) {
        hit.insidePopup = true;
        if (PointInRect(layout.confirmPrimary, x, y)) {
            hit.action = popup == EditPopup::Overwrite ? EditAction::ConfirmOverwrite
                                                       : EditAction::NonPerfectPng;
        } else if (PointInRect(layout.confirmSecondary, x, y)) {
            hit.action = popup == EditPopup::Overwrite ? EditAction::ConfirmSaveAs
                                                       : EditAction::NonPerfectLossy;
        } else if (PointInRect(layout.confirmCancel, x, y)) {
            hit.action = EditAction::CancelPopup;
        } else if (PointInRect(layout.confirmCheck, x, y) ||
                   (popup == EditPopup::Overwrite && x >= layout.confirmCheck.left &&
                    x <= layout.confirmPopup.right - 14.0f &&
                    y >= layout.confirmCheck.top - 2.0f &&
                    y <= layout.confirmCheck.bottom + 2.0f)) {
            hit.action = EditAction::ToggleSkip;
        }
        return hit;
    }
    return hit;
}

}  // namespace mediapeek
