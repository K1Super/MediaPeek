#include "ui/image_edit/edit_controller.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "presentation/design/edit_icons.h"
#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

bool IsHovered(EditAction current, EditAction action, EditAction pressed) {
    return current == action || pressed == action;
}

}  // namespace

void EditController::DrawOverlay(ID2D1DeviceContext* context, float width, float height,
                                 float topBar) {
    if (context == nullptr || !surfaceBrush_) {
        return;
    }
    context_ = context;
    topBarHeight_ = topBar;
    const EditOverlayLayout layout = ComputeEditOverlayLayout(
        width, height, topBar, dpiScale_, saving_, cropping_);
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    if (cropping_) {
        // 进入裁剪的画布过渡：工具栏淡出、遮罩与裁剪框后段浮现、底栏自下方浮起。
        const float raw = transitionActive_ ? transitionRaw_ : 1.0f;
        const float maskOpacity =
            transitionActive_ ? SmoothStep((raw - 0.5f) / 0.5f) : 1.0f;
        const float toolbarOpacity =
            transitionActive_ ? 1.0f - EaseOutCubic(raw / 0.45f) : 0.0f;
        const float barOpacity =
            transitionActive_ ? EaseOutCubic((raw - 0.3f) / 0.7f) : 1.0f;
        if (toolbarOpacity > 0.01f) {
            DrawToolbar(context, layout, toolbarOpacity);
        }
        DrawCropOverlay(context, layout, maskOpacity);
        DrawCropBar(context, layout, barOpacity);
        if (popup_ == EditPopup::Angle) {
            DrawAnglePopup(context, layout);
        }
        return;
    }
    if (saving_) {
        DrawSaveBar(context, layout);
        return;
    }
    // 工具条常驻：WebP 等不可编辑格式也保留按钮骨架，仅弱化不可用项，
    // 避免切换文件后整条功能栏突然消失。
    if (HasCurrentMedia()) {
        DrawToolbar(context, layout);
    }
    if (!hasSource_) {
        return;
    }
    if (popup_ == EditPopup::Angle) {
        DrawAnglePopup(context, layout);
    } else if (popup_ == EditPopup::Overwrite || popup_ == EditPopup::NonPerfect) {
        DrawConfirmPopup(context, layout);
    } else {
        const int hoverIndex = edit_icons::ActionToIndex(hoverAction_);
        if (hoverIndex >= 0 && hoverHint_.Visible()) {
            edit_icons::DrawTooltip(context, layout.content, layout.toolbarItems[hoverIndex],
                                    edit_icons::ToolbarLabel(hoverIndex),
                                    std::max(1.0f, dpiScale_), surfaceBrush_.Get(),
                                    hairlineBrush_.Get(), secondaryBrush_.Get(),
                                    smallFormat_.Get());
        }
    }
}

void EditController::DrawToolbar(ID2D1DeviceContext* context,
                                 const EditOverlayLayout& layout, float opacity) {
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    const bool fading = alpha < 0.999f;
    if (fading) {
        const auto apply = [alpha](ID2D1SolidColorBrush* brush) {
            if (brush != nullptr) {
                brush->SetOpacity(alpha);
            }
        };
        apply(glassPanelBrush_.Get());
        apply(glassBorderBrush_.Get());
        apply(hoverBrush_.Get());
        apply(pressedBrush_.Get());
        apply(textBrush_.Get());
        apply(disabledBrush_.Get());
        apply(errorBrush_.Get());
        apply(surfaceBrush_.Get());
        apply(hairlineBrush_.Get());
        apply(secondaryBrush_.Get());
    }
    const float scale = std::max(1.0f, dpiScale_);
    const float panelRadius = kGlassPanelRadiusDip * scale;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.toolbar, panelRadius, panelRadius),
        glassPanelBrush_.Get());
    context->DrawRoundedRectangle(
        D2D1::RoundedRect(layout.toolbar, panelRadius, panelRadius),
        glassBorderBrush_.Get(), 1.0f);

    const EditAction itemActions[5] = {
        EditAction::ToggleCrop, EditAction::Reset, EditAction::Save,
        EditAction::SaveAs,     EditAction::Delete,
    };
    // 同一帧内可用性只计算一次，绘制与命中判定保持同源。
    const bool hasMedia = HasCurrentMedia();
    const bool busy = ToolbarBusy();
    for (int index = 0; index < 5; ++index) {
        const D2D1_RECT_F& rect = layout.toolbarItems[index];
        const EditAction action = itemActions[index];
        const bool enabled = EditToolbarActionEnabled(action, hasSource_, hasMedia, busy);
        const bool hovered = enabled && IsHovered(hoverAction_, action, pressedAction_);
        edit_icons::DrawHoverFill(context, rect, scale,
                                  pressedAction_ == action ? pressedBrush_.Get()
                                                           : hoverBrush_.Get(),
                                  hovered);
        ID2D1Brush* brush = enabled ? textBrush_.Get() : disabledBrush_.Get();
        if (enabled && index == 4 && hovered) {
            brush = errorBrush_.Get();
        }
        switch (index) {
            case 0:
                edit_icons::DrawCropGlyph(context, rect, scale, brush);
                break;
            case 1:
                edit_icons::DrawResetGlyph(context, rect, scale, brush);
                break;
            case 2:
                edit_icons::DrawSaveGlyph(context, rect, scale, brush);
                break;
            case 3:
                edit_icons::DrawSaveAsGlyph(context, rect, scale, brush);
                break;
            default:
                edit_icons::DrawDeleteGlyph(context, rect, scale, brush);
                break;
        }
    }
    if (fading) {
        const auto restore = [](ID2D1SolidColorBrush* brush) {
            if (brush != nullptr) {
                brush->SetOpacity(1.0f);
            }
        };
        restore(glassPanelBrush_.Get());
        restore(glassBorderBrush_.Get());
        restore(hoverBrush_.Get());
        restore(pressedBrush_.Get());
        restore(textBrush_.Get());
        restore(disabledBrush_.Get());
        restore(errorBrush_.Get());
        restore(surfaceBrush_.Get());
        restore(hairlineBrush_.Get());
        restore(secondaryBrush_.Get());
    }
}

void EditController::DrawSaveBar(ID2D1DeviceContext* context,
                                 const EditOverlayLayout& layout) {
    const float scale = std::max(1.0f, dpiScale_);
    edit_icons::DrawSurface(context, layout.saveBar, scale, surfaceBrush_.Get(),
                            hairlineBrush_.Get());
    const float centerX = (layout.saveBar.left + layout.saveBar.right) * 0.5f;
    const float centerY = layout.saveBar.top + 40.0f * scale;
    const float radius = 15.0f * scale;
    context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(centerX, centerY), radius, radius),
                         hairlineBrush_.Get(), 2.4f * scale);
    const float fraction = static_cast<float>(std::clamp(savePercent_, 0, 100)) / 100.0f;
    if (fraction > 0.0f) {
        const int segments = std::max(1, static_cast<int>(std::ceil(fraction * 48.0f)));
        D2D1_POINT_2F previous{};
        for (int index = 0; index <= segments; ++index) {
            const float angle = (-90.0f + 360.0f * fraction *
                                             static_cast<float>(index) /
                                             static_cast<float>(segments)) *
                                static_cast<float>(3.14159265358979323846 / 180.0);
            const D2D1_POINT_2F point =
                D2D1::Point2F(centerX + radius * std::cos(angle),
                              centerY + radius * std::sin(angle));
            if (index > 0) {
                context->DrawLine(previous, point, textBrush_.Get(), 2.4f * scale);
            }
            previous = point;
        }
    }
    wchar_t percent[16]{};
    swprintf_s(percent, L"%d%%", std::clamp(savePercent_, 0, 100));
    if (buttonFormat_) {
        const D2D1_RECT_F textRect =
            D2D1::RectF(layout.saveBar.left, centerY - 10.0f * scale,
                        layout.saveBar.right, centerY + 10.0f * scale);
        context->DrawText(percent, static_cast<UINT32>(wcslen(percent)),
                          buttonFormat_.Get(), textRect, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
    edit_icons::DrawHoverFill(context, layout.saveCancel, scale, hoverBrush_.Get(),
                              hoverSaveCancel_);
    edit_icons::DrawCloseGlyph(context, layout.saveCancel, scale, textBrush_.Get());
    if (hoverSaveCancel_ && hoverHint_.Visible()) {
        edit_icons::DrawTooltip(context, layout.content, layout.saveCancel, L"取消保存",
                                scale, surfaceBrush_.Get(), hairlineBrush_.Get(),
                                secondaryBrush_.Get(), smallFormat_.Get());
    }
}

void EditController::DrawAnglePopup(ID2D1DeviceContext* context,
                                    const EditOverlayLayout& layout) {
    const float scale = std::max(1.0f, dpiScale_);
    edit_icons::DrawSurface(context, layout.anglePopup, scale, surfaceBrush_.Get(),
                            hairlineBrush_.Get());
    if (labelFormat_) {
        const D2D1_RECT_F labelRect =
            D2D1::RectF(layout.anglePopup.left + 14.0f * scale,
                        layout.anglePopup.top + 6.0f * scale,
                        layout.anglePopup.left + 80.0f * scale,
                        layout.anglePopup.top + 26.0f * scale);
        context->DrawText(L"角度", 2, labelFormat_.Get(), labelRect, secondaryBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
    wchar_t value[32]{};
    // 滑杆最小分辨率会产生 -0.0° 这类显示噪声，接近归零时统一显示为 0.0°。
    const double displayAngle = std::abs(state_.angleDegrees) < 0.05 ? 0.0 : state_.angleDegrees;
    swprintf_s(value, L"%.1f°", displayAngle);
    if (valueFormat_) {
        const D2D1_RECT_F valueRect =
            D2D1::RectF(layout.angleTrack.right - 130.0f * scale,
                        layout.anglePopup.top + 6.0f * scale,
                        layout.angleTrack.right,
                        layout.anglePopup.top + 26.0f * scale);
        context->DrawText(value, static_cast<UINT32>(wcslen(value)), valueFormat_.Get(),
                          valueRect, textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    const float trackY = (layout.angleTrack.top + layout.angleTrack.bottom) * 0.5f;
    context->DrawLine(D2D1::Point2F(layout.angleTrack.left, trackY),
                      D2D1::Point2F(layout.angleTrack.right, trackY), hairlineBrush_.Get(),
                      2.0f);
    const float ratio = static_cast<float>((state_.angleDegrees + 45.0) / 90.0);
    const float knobX = layout.angleTrack.left +
                        std::clamp(ratio, 0.0f, 1.0f) *
                            (layout.angleTrack.right - layout.angleTrack.left);
    if (knobX > layout.angleTrack.left) {
        context->DrawLine(D2D1::Point2F(layout.angleTrack.left, trackY),
                          D2D1::Point2F(knobX, trackY), textBrush_.Get(), 2.0f);
    }
    context->FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(knobX, trackY), 5.0f * scale, 5.0f * scale),
        textBrush_.Get());
    edit_icons::DrawHoverFill(context, layout.angleReset, scale, hoverBrush_.Get(),
                              hoverAction_ == EditAction::AngleReset);
    context->DrawRoundedRectangle(
        D2D1::RoundedRect(layout.angleReset, 6.0f * scale, 6.0f * scale),
        hairlineBrush_.Get(), 1.0f);
    if (buttonFormat_) {
        context->DrawText(L"0°", 2, buttonFormat_.Get(), layout.angleReset,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
}

void EditController::DrawConfirmPopup(ID2D1DeviceContext* context,
                                      const EditOverlayLayout& layout) {
    const float scale = std::max(1.0f, dpiScale_);
    edit_icons::DrawSurface(context, layout.confirmPopup, scale, surfaceBrush_.Get(),
                            hairlineBrush_.Get());
    const wchar_t* message =
        popup_ == EditPopup::Overwrite ? L"覆盖原文件并保存？" : L"该 JPEG 无法无损旋转";
    const wchar_t* detail =
        popup_ == EditPopup::Overwrite
            ? (RequiresJpegReencode() ? L"将重新编码为高质量 JPEG" : L"像素不变，元数据无损")
            : L"另存为 PNG 可保留全部像素";
    if (labelFormat_) {
        const D2D1_RECT_F rect =
            D2D1::RectF(layout.confirmPopup.left + 14.0f * scale,
                        layout.confirmPopup.top + 8.0f * scale,
                        layout.confirmPopup.right - 14.0f * scale,
                        layout.confirmPopup.top + 28.0f * scale);
        context->DrawText(message, static_cast<UINT32>(wcslen(message)), labelFormat_.Get(),
                          rect, textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    if (smallFormat_) {
        const D2D1_RECT_F rect =
            D2D1::RectF(layout.confirmPopup.left + 14.0f * scale,
                        layout.confirmPopup.top + 28.0f * scale,
                        layout.confirmPopup.right - 14.0f * scale,
                        layout.confirmPopup.top + 48.0f * scale);
        context->DrawText(detail, static_cast<UINT32>(wcslen(detail)), smallFormat_.Get(),
                          rect, secondaryBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }

    const EditAction primaryAction = popup_ == EditPopup::Overwrite
                                         ? EditAction::ConfirmOverwrite
                                         : EditAction::NonPerfectPng;
    const EditAction secondaryAction = popup_ == EditPopup::Overwrite
                                           ? EditAction::ConfirmSaveAs
                                           : EditAction::NonPerfectLossy;
    const bool primaryHovered =
        hoverAction_ == primaryAction || pressedAction_ == primaryAction;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.confirmPrimary, 7.0f * scale, 7.0f * scale),
        primaryHovered ? buttonHoverBrush_.Get() : pressedBrush_.Get());
    const wchar_t* primaryText =
        popup_ == EditPopup::Overwrite ? L"覆盖" : L"另存为 PNG";
    if (buttonFormat_) {
        context->DrawText(primaryText, static_cast<UINT32>(wcslen(primaryText)),
                          buttonFormat_.Get(), layout.confirmPrimary,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }

    const bool secondaryHovered =
        hoverAction_ == secondaryAction || pressedAction_ == secondaryAction;
    edit_icons::DrawHoverFill(context, layout.confirmSecondary, scale, hoverBrush_.Get(),
                              secondaryHovered);
    context->DrawRoundedRectangle(
        D2D1::RoundedRect(layout.confirmSecondary, 7.0f * scale, 7.0f * scale),
        hairlineBrush_.Get(), 1.0f);
    const wchar_t* secondaryText =
        popup_ == EditPopup::Overwrite ? L"另存为" : L"重新编码";
    if (buttonFormat_) {
        context->DrawText(secondaryText, static_cast<UINT32>(wcslen(secondaryText)),
                          buttonFormat_.Get(), layout.confirmSecondary,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }

    const bool cancelHovered =
        hoverAction_ == EditAction::CancelPopup || pressedAction_ == EditAction::CancelPopup;
    edit_icons::DrawHoverFill(context, layout.confirmCancel, scale, hoverBrush_.Get(),
                              cancelHovered);
    if (buttonFormat_) {
        context->DrawText(L"取消", 2, buttonFormat_.Get(), layout.confirmCancel,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }

    if (popup_ == EditPopup::Overwrite) {
        context->DrawRectangle(layout.confirmCheck, secondaryBrush_.Get(), 1.0f);
        if (popupSkip_) {
            const float left = layout.confirmCheck.left + 2.0f * scale;
            const float top = layout.confirmCheck.top + 2.0f * scale;
            const float right = layout.confirmCheck.right - 2.0f * scale;
            const float bottom = layout.confirmCheck.bottom - 2.0f * scale;
            context->DrawLine(D2D1::Point2F(left, (top + bottom) * 0.5f),
                              D2D1::Point2F(left + (right - left) * 0.42f, bottom),
                              textBrush_.Get(), 1.4f * scale);
            context->DrawLine(D2D1::Point2F(left + (right - left) * 0.42f, bottom),
                              D2D1::Point2F(right, top), textBrush_.Get(), 1.4f * scale);
        }
        if (smallFormat_) {
            const D2D1_RECT_F label =
                D2D1::RectF(layout.confirmCheck.right + 6.0f * scale,
                            layout.confirmCheck.top - 2.0f * scale,
                            layout.confirmPopup.right - 14.0f * scale,
                            layout.confirmCheck.bottom + 2.0f * scale);
            context->DrawText(L"不再提示", 4, smallFormat_.Get(), label,
                              textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                              DWRITE_MEASURING_MODE_NATURAL);
        }
    }
}

void EditController::DrawCropOverlay(ID2D1DeviceContext* context,
                                     const EditOverlayLayout& layout, float opacity) {
    const float scale = std::max(1.0f, dpiScale_);
    // 过渡期间裁剪框与照片共用同一插值变换，选框始终贴合画面边缘。
    const D2D1_MATRIX_3X2_F canvasTransform = CropDisplayTransform();
    const auto mapPoint = [&canvasTransform](float x, float y) {
        return D2D1::Point2F(
            x * canvasTransform._11 + y * canvasTransform._21 + canvasTransform._31,
            x * canvasTransform._12 + y * canvasTransform._22 + canvasTransform._32);
    };
    const D2D1_POINT_2F topLeft = mapPoint(cropRect_.left, cropRect_.top);
    const D2D1_POINT_2F bottomRight = mapPoint(cropRect_.right, cropRect_.bottom);
    const float left = std::min(topLeft.x, bottomRight.x);
    const float right = std::max(topLeft.x, bottomRight.x);
    const float top = std::min(topLeft.y, bottomRight.y);
    const float bottom = std::max(topLeft.y, bottomRight.y);
    const D2D1_RECT_F crop = D2D1::RectF(left, top, right, bottom);
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    dimBrush_->SetOpacity(alpha);
    gridBrush_->SetOpacity(alpha);
    inverseBrush_->SetOpacity(alpha);

    context->PushAxisAlignedClip(layout.content, D2D1_ANTIALIAS_MODE_ALIASED);
    context->FillRectangle(
        D2D1::RectF(layout.content.left, layout.content.top, layout.content.right, top),
        dimBrush_.Get());
    context->FillRectangle(
        D2D1::RectF(layout.content.left, bottom, layout.content.right, layout.content.bottom),
        dimBrush_.Get());
    context->FillRectangle(D2D1::RectF(layout.content.left, top, left, bottom),
                           dimBrush_.Get());
    context->FillRectangle(D2D1::RectF(right, top, layout.content.right, bottom),
                           dimBrush_.Get());

    const float thirdWidth = (right - left) / 3.0f;
    const float thirdHeight = (bottom - top) / 3.0f;
    for (int index = 1; index <= 2; ++index) {
        const float x = left + thirdWidth * index;
        const float y = top + thirdHeight * index;
        context->DrawLine(D2D1::Point2F(x, top), D2D1::Point2F(x, bottom), gridBrush_.Get(),
                          1.0f);
        context->DrawLine(D2D1::Point2F(left, y), D2D1::Point2F(right, y), gridBrush_.Get(),
                          1.0f);
    }
    context->DrawRectangle(crop, inverseBrush_.Get(), 1.5f * scale);

    const float arm = 14.0f * scale;
    const float edge = 12.0f * scale;
    const float stroke = 2.6f * scale;
    ID2D1Brush* handleBrush = inverseBrush_.Get();
    context->DrawLine(D2D1::Point2F(left, top), D2D1::Point2F(left + arm, top), handleBrush,
                      stroke);
    context->DrawLine(D2D1::Point2F(left, top), D2D1::Point2F(left, top + arm), handleBrush,
                      stroke);
    context->DrawLine(D2D1::Point2F(right, top), D2D1::Point2F(right - arm, top),
                      handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(right, top), D2D1::Point2F(right, top + arm),
                      handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(left, bottom), D2D1::Point2F(left + arm, bottom),
                      handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(left, bottom), D2D1::Point2F(left, bottom - arm),
                      handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(right, bottom), D2D1::Point2F(right - arm, bottom),
                      handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(right, bottom), D2D1::Point2F(right, bottom - arm),
                      handleBrush, stroke);
    const float midX = (left + right) * 0.5f;
    const float midY = (top + bottom) * 0.5f;
    context->DrawLine(D2D1::Point2F(midX - edge * 0.5f, top),
                      D2D1::Point2F(midX + edge * 0.5f, top), handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(midX - edge * 0.5f, bottom),
                      D2D1::Point2F(midX + edge * 0.5f, bottom), handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(left, midY - edge * 0.5f),
                      D2D1::Point2F(left, midY + edge * 0.5f), handleBrush, stroke);
    context->DrawLine(D2D1::Point2F(right, midY - edge * 0.5f),
                      D2D1::Point2F(right, midY + edge * 0.5f), handleBrush, stroke);
    context->PopAxisAlignedClip();
    dimBrush_->SetOpacity(1.0f);
    gridBrush_->SetOpacity(1.0f);
    inverseBrush_->SetOpacity(1.0f);
}

void EditController::DrawCropBar(ID2D1DeviceContext* context,
                                 const EditOverlayLayout& layout, float opacity) {
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    const float scale = std::max(1.0f, dpiScale_);
    // 过渡期间底栏自下方浮起：位置与透明度共用同一条缓动曲线，和视频编辑保持一致。
    EditOverlayLayout bar = layout;
    const float offset = (1.0f - alpha) * 26.0f * scale;
    const auto shifted = [offset](const D2D1_RECT_F& rect) {
        return D2D1::RectF(rect.left, rect.top + offset, rect.right, rect.bottom + offset);
    };
    bar.cropBar = shifted(bar.cropBar);
    for (int index = 0; index < 5; ++index) {
        bar.cropTransforms[index] = shifted(bar.cropTransforms[index]);
    }
    for (int index = 0; index < 6; ++index) {
        bar.cropRatios[index] = shifted(bar.cropRatios[index]);
    }
    bar.cropCancel = shifted(bar.cropCancel);
    bar.cropApply = shifted(bar.cropApply);
    if (alpha < 0.999f) {
        const auto apply = [alpha](ID2D1SolidColorBrush* brush) {
            if (brush != nullptr) {
                brush->SetOpacity(alpha);
            }
        };
        apply(textBrush_.Get());
        apply(glassPanelBrush_.Get());
        apply(glassBorderBrush_.Get());
        apply(glassBrush_.Get());
        apply(glassHoverBrush_.Get());
        apply(glassStrongBrush_.Get());
        apply(glassBorderStrongBrush_.Get());
        apply(surfaceBrush_.Get());
        apply(hairlineBrush_.Get());
        apply(secondaryBrush_.Get());
    }
    const float radius = kGlassChipRadiusDip * scale;
    const float panelRadius = kGlassPanelRadiusDip * scale;
    const auto drawGlassChip = [&](const D2D1_RECT_F& rect, ID2D1Brush* fill,
                                   ID2D1Brush* border) {
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), fill);
        context->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), border, 1.0f);
    };
    // 底栏容器保持高通透：轻玻璃底仅用于聚合按键，不遮挡照片。
    context->FillRoundedRectangle(
        D2D1::RoundedRect(bar.cropBar, panelRadius, panelRadius),
        glassPanelBrush_.Get());
    context->DrawRoundedRectangle(
        D2D1::RoundedRect(bar.cropBar, panelRadius, panelRadius),
        glassBorderBrush_.Get(), 1.0f);
    // 功能以独立悬浮玻璃键呈现，照片始终完整可见。
    for (int index = 0; index < 5; ++index) {
        const D2D1_RECT_F& rect = bar.cropTransforms[index];
        const bool active = index == 1 && popup_ == EditPopup::Angle;
        const bool highlighted = hoverCropTransform_ == index || active;
        drawGlassChip(rect,
                      highlighted ? glassStrongBrush_.Get() : glassBrush_.Get(),
                      highlighted ? glassBorderStrongBrush_.Get()
                                  : glassBorderBrush_.Get());
        ID2D1Brush* brush = textBrush_.Get();
        switch (index) {
            case 0:
                edit_icons::DrawRotateGlyph(context, rect, scale, brush,
                                            edit_icons::RotateGlyphKind::CounterClockwise);
                break;
            case 1:
                edit_icons::DrawRotateGlyph(context, rect, scale, brush,
                                            edit_icons::RotateGlyphKind::Free);
                break;
            case 2:
                edit_icons::DrawRotateGlyph(context, rect, scale, brush,
                                            edit_icons::RotateGlyphKind::Clockwise);
                break;
            case 3:
                edit_icons::DrawFlipGlyph(context, rect, scale, brush, false);
                break;
            default:
                edit_icons::DrawFlipGlyph(context, rect, scale, brush, true);
                break;
        }
    }
    const wchar_t* labels[6] = {L"自由", L"原始", L"1:1", L"4:3", L"3:2", L"16:9"};
    for (int index = 0; index < 6; ++index) {
        const bool selected = index == cropPreset_;
        const bool hovered = hoverCropRatio_ == index;
        ID2D1Brush* fill = hovered ? glassHoverBrush_.Get() : glassBrush_.Get();
        ID2D1Brush* border = glassBorderBrush_.Get();
        if (selected) {
            fill = glassStrongBrush_.Get();
            border = glassBorderStrongBrush_.Get();
        }
        drawGlassChip(bar.cropRatios[index], fill, border);
        if (buttonFormat_) {
            context->DrawText(labels[index], static_cast<UINT32>(wcslen(labels[index])),
                              buttonFormat_.Get(), bar.cropRatios[index],
                              textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                              DWRITE_MEASURING_MODE_NATURAL);
        }
    }
    drawGlassChip(bar.cropCancel,
                  hoverCropButton_ == 1 ? glassHoverBrush_.Get() : glassBrush_.Get(),
                  glassBorderBrush_.Get());
    if (buttonFormat_) {
        context->DrawText(L"取消", 2, buttonFormat_.Get(), bar.cropCancel,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    drawGlassChip(bar.cropApply,
                  hoverCropButton_ == 2 ? surfaceBrush_.Get() : glassStrongBrush_.Get(),
                  glassBorderStrongBrush_.Get());
    if (buttonFormat_) {
        context->DrawText(L"应用", 2, buttonFormat_.Get(), bar.cropApply,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    if (popup_ == EditPopup::None && hoverCropTransform_ >= 0 && hoverCropTransform_ < 5 &&
        hoverHint_.Visible()) {
        edit_icons::DrawTooltip(context, bar.content,
                                bar.cropTransforms[hoverCropTransform_],
                                edit_icons::CropToolLabel(hoverCropTransform_), scale,
                                surfaceBrush_.Get(), hairlineBrush_.Get(),
                                secondaryBrush_.Get(), smallFormat_.Get());
    }
    if (alpha < 0.999f) {
        const auto restore = [](ID2D1SolidColorBrush* brush) {
            if (brush != nullptr) {
                brush->SetOpacity(1.0f);
            }
        };
        restore(textBrush_.Get());
        restore(glassPanelBrush_.Get());
        restore(glassBorderBrush_.Get());
        restore(glassBrush_.Get());
        restore(glassHoverBrush_.Get());
        restore(glassStrongBrush_.Get());
        restore(glassBorderStrongBrush_.Get());
        restore(surfaceBrush_.Get());
        restore(hairlineBrush_.Get());
        restore(secondaryBrush_.Get());
    }
}

}  // namespace mediapeek
