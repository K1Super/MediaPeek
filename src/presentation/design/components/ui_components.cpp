#include "presentation/design/components/ui_components.h"

#include <d2d1helper.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace mediapeek::ui {
namespace {

using Microsoft::WRL::ComPtr;

ComPtr<ID2D1SolidColorBrush> MakeBrush(ID2D1DeviceContext* context, uint32_t color,
                                       float alpha) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (context != nullptr) {
        context->CreateSolidColorBrush(D2D1::ColorF(color, std::clamp(alpha, 0.0f, 1.0f)),
                                       &brush);
    }
    return brush;
}

}  // namespace

void DrawGlassPanel(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
                    float dpiScale, float opacity, ID2D1SolidColorBrush* fillBrush,
                    ID2D1SolidColorBrush* borderBrush) {
    if (context == nullptr || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale);
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    if (alpha <= 0.001f) {
        return;
    }
    // 全站唯一玻璃样式（与视频底栏同款）：0x1A1A1C 46% 填充 + 白 8% 1px 描边。
    const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, radius, radius);
    const D2D1_COLOR_F fillColor =
        D2D1::ColorF(kDarkGlassFillColor, kDarkGlassFillAlpha * alpha);
    const D2D1_COLOR_F borderColor =
        D2D1::ColorF(kDarkTextColor, kDarkGlassBorderAlpha * alpha);
    if (fillBrush != nullptr) {
        fillBrush->SetColor(fillColor);
        context->FillRoundedRectangle(rounded, fillBrush);
    } else {
        auto fill = MakeBrush(context, kDarkGlassFillColor, kDarkGlassFillAlpha * alpha);
        if (fill) {
            context->FillRoundedRectangle(rounded, fill.Get());
        }
    }
    if (borderBrush != nullptr) {
        borderBrush->SetColor(borderColor);
        context->DrawRoundedRectangle(rounded, borderBrush, kStrokeHairlineDip * scale);
    } else {
        auto border = MakeBrush(context, kDarkTextColor, kDarkGlassBorderAlpha * alpha);
        if (border) {
            context->DrawRoundedRectangle(rounded, border.Get(), kStrokeHairlineDip * scale);
        }
    }
}

void DrawButtonSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
                       uint32_t fill, float fillAlpha, bool border, uint32_t borderColor,
                       float borderAlpha, float dpiScale, float opacity) {
    if (context == nullptr || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    if (alpha <= 0.001f) {
        return;
    }
    const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, radius, radius);
    auto fillBrush = MakeBrush(context, fill, fillAlpha * alpha);
    if (fillBrush) {
        context->FillRoundedRectangle(rounded, fillBrush.Get());
    }
    if (border) {
        auto borderBrush = MakeBrush(context, borderColor, borderAlpha * alpha);
        if (borderBrush) {
            context->DrawRoundedRectangle(rounded, borderBrush.Get(),
                                          kStrokeHairlineDip * std::max(1.0f, dpiScale));
        }
    }
}

void DrawProgressBar(ID2D1DeviceContext* context, const D2D1_RECT_F& track, float ratio,
                     float dpiScale, bool active) {
    if (context == nullptr || track.right <= track.left || track.bottom <= track.top) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale);
    const float clamped = std::clamp(ratio, 0.0f, 1.0f);
    const float height = track.bottom - track.top;
    const float radius = height * 0.5f;
    const float centerY = (track.top + track.bottom) * 0.5f;

    // 暗场玻璃内进度条：白色 14% 轨道 + 白色 90% 填充与圆点。
    auto trackBrush = MakeBrush(context, kDarkTextColor, kDarkTrackAlpha);
    auto fillBrush = MakeBrush(context, kDarkTextColor, 0.90f);
    if (trackBrush) {
        context->FillRoundedRectangle(D2D1::RoundedRect(track, radius, radius),
                                      trackBrush.Get());
    }
    const float knobX = track.left + (track.right - track.left) * clamped;
    if (fillBrush) {
        if (knobX > track.left) {
            context->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(track.left, track.top, knobX, track.bottom),
                                  radius, radius),
                fillBrush.Get());
        }
        const float knobRadius = (active ? 5.4f : 4.6f) * scale;
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, centerY), knobRadius, knobRadius),
                             fillBrush.Get());
    }
}

void DrawHoverFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
                   uint32_t color, float alpha) {
    if (context == nullptr || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    auto brush = MakeBrush(context, color, alpha);
    if (brush) {
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
    }
}

void DrawDarkGlassButtonFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
                             float radius, bool pressed) {
    DrawHoverFill(context, rect, radius, kDarkTextColor,
                  pressed ? kDarkPressedFillAlpha : kDarkHoverFillAlpha);
}

void DrawTooltip(ID2D1DeviceContext* context, const D2D1_RECT_F& content,
                 const D2D1_RECT_F& anchor, const wchar_t* text, float scale,
                 IDWriteTextFormat* format, TooltipPlacement placement) {
    if (context == nullptr || text == nullptr || *text == L'\0' || format == nullptr) {
        return;
    }
    const float safeScale = std::max(1.0f, scale);
    const float width =
        (static_cast<float>(wcslen(text)) * 12.5f + kTooltipPaddingXDip * 2.0f) * safeScale;
    const float height = kTooltipHeightDip * safeScale;
    const float gap = kTooltipGapDip * safeScale;
    float left = 0.0f;
    float top = 0.0f;
    if (placement == TooltipPlacement::Above) {
        // 底栏按钮上方：水平居中于按钮，纵向浮在控件区域上沿之外。
        left = (anchor.left + anchor.right) * 0.5f - width * 0.5f;
        left = std::clamp(left, content.left + gap,
                          std::max(content.left + gap, content.right - width - gap));
        top = std::max(content.top + gap, anchor.top - height - gap);
    } else {
        left = anchor.left - gap - width;
        left = std::max(content.left + gap, left);
        top = (anchor.top + anchor.bottom) * 0.5f - height * 0.5f;
        top = std::clamp(top, content.top + gap,
                         std::max(content.top + gap, content.bottom - height - gap));
    }
    const D2D1_RECT_F rect = D2D1::RectF(left, top, left + width, top + height);
    DrawGlassPanel(context, rect, kControlRadiusDip * safeScale, safeScale);
    auto ink = MakeBrush(context, kDarkTextColor, kDarkTextAlpha);
    if (!ink) {
        return;
    }
    const float paddingX = kTooltipPaddingXDip * safeScale;
    const D2D1_RECT_F textRect = D2D1::RectF(rect.left + paddingX, rect.top,
                                             rect.right - paddingX, rect.bottom);
    // 共用文本格式的对齐方式因调用方而异，气泡内临时切换为双向居中后恢复原值。
    const DWRITE_TEXT_ALIGNMENT previousAlignment = format->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT previousParagraph = format->GetParagraphAlignment();
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    context->DrawText(text, static_cast<UINT32>(wcslen(text)), format, textRect, ink.Get(),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    format->SetTextAlignment(previousAlignment);
    format->SetParagraphAlignment(previousParagraph);
}

void DrawVolumePopup(ID2D1DeviceContext* context, const D2D1_RECT_F& popup,
                     const D2D1_RECT_F& track, float ratio, float scale, float appear,
                     float emphasis) {
    if (context == nullptr) {
        return;
    }
    const float appearClamped = std::clamp(appear, 0.0f, 1.0f);
    if (appearClamped <= 0.001f) {
        return;
    }
    const float safeScale = std::max(1.0f, scale);
    const float emphasisClamped = std::clamp(emphasis, 0.0f, 1.0f);
    // 自底部锚点向上展开：缓出曲线驱动轻微上移、缩放与同步淡入，收起时沿同一曲线反向加速消失。
    const float inverse = 1.0f - appearClamped;
    const float eased = 1.0f - inverse * inverse * inverse;
    const bool transitioning = appearClamped < 0.999f;
    D2D1_MATRIX_3X2_F previousTransform = D2D1::Matrix3x2F::Identity();
    if (transitioning) {
        context->GetTransform(&previousTransform);
        const float anchorX = (popup.left + popup.right) * 0.5f;
        const float anchorY = popup.bottom;
        const float scaleX = 0.92f + 0.08f * eased;
        const float scaleY = 0.78f + 0.22f * eased;
        const float offsetY = (1.0f - eased) * 6.0f * safeScale;
        context->SetTransform(D2D1::Matrix3x2F::Translation(-anchorX, -anchorY) *
                              D2D1::Matrix3x2F::Scale(scaleX, scaleY) *
                              D2D1::Matrix3x2F::Translation(anchorX, anchorY + offsetY) *
                              previousTransform);
    }
    // 容器统一走全站唯一暗场玻璃；轨道与滑块随展开进度同步淡入。
    DrawGlassPanel(context, popup, kPanelRadiusDip * safeScale, safeScale, eased);
    if (track.bottom > track.top) {
        auto trackBrush = MakeBrush(context, kDarkTextColor, kDarkTrackAlpha * eased);
        auto ink = MakeBrush(context, kDarkTextColor, 0.90f * eased);
        // 竖直滑块自弹层底部向顶部增长，底端为 0、顶端为 1；悬停或拖拽时轨道与滑块同步加粗。
        const float centerX = (track.left + track.right) * 0.5f;
        const float trackWidth = (kVolumeTrackWidthDip + 0.8f * emphasisClamped) * safeScale;
        const float trackRadius = trackWidth * 0.5f;
        const D2D1_RECT_F visibleTrack =
            D2D1::RectF(centerX - trackRadius, track.top, centerX + trackRadius, track.bottom);
        if (trackBrush) {
            context->FillRoundedRectangle(
                D2D1::RoundedRect(visibleTrack, trackRadius, trackRadius), trackBrush.Get());
        }
        const float clamped = std::clamp(ratio, 0.0f, 1.0f);
        const float fillTop = track.bottom - (track.bottom - track.top) * clamped;
        if (ink) {
            if (fillTop < track.bottom) {
                context->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(visibleTrack.left, fillTop, visibleTrack.right, track.bottom),
                        trackRadius, trackRadius),
                    ink.Get());
            }
            const float knobRadius = (kVolumeKnobRadiusDip + 0.8f * emphasisClamped) * safeScale;
            context->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(centerX, fillTop), knobRadius, knobRadius),
                ink.Get());
        }
    }
    if (transitioning) {
        context->SetTransform(previousTransform);
    }
}

}  // namespace mediapeek::ui
