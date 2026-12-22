#include "ui/video_edit/video_edit_controller.h"

#include <windowsx.h>

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "presentation/design/edit_icons.h"
#include "ui/session/media_session.h"
#include "presentation/design/ui_theme.h"
#include "ui/video/video_presenter.h"

namespace mediapeek {
namespace {

const wchar_t* DockLabel(VideoDockAction action) {
    switch (action) {
        case VideoDockAction::Edit:
            return L"编辑";
        case VideoDockAction::Reset:
            return L"重置";
        case VideoDockAction::Save:
            return L"保存";
        case VideoDockAction::SaveAs:
            return L"另存为";
        case VideoDockAction::Delete:
            return L"删除";
        default:
            return L"";
    }
}

const wchar_t* RatioLabel(int index) {
    constexpr const wchar_t* labels[6] = {L"自由", L"原始", L"1:1",
                                         L"4:3",  L"3:2",  L"16:9"};
    return labels[std::clamp(index, 0, 5)];
}

std::wstring FormatClock(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        seconds = 0.0;
    }
    const int total = static_cast<int>(seconds + 0.5);
    const int hours = total / 3600;
    const int minutes = (total % 3600) / 60;
    const int remaining = total % 60;
    wchar_t buffer[32]{};
    if (hours > 0) {
        swprintf_s(buffer, L"%02d:%02d:%02d", hours, minutes, remaining);
    } else {
        swprintf_s(buffer, L"%02d:%02d", minutes, remaining);
    }
    return buffer;
}

}  // namespace

void VideoEditController::CreateVisuals() {
    if (!context_) {
        return;
    }
    const auto create = [this](uint32_t color, float alpha,
                               Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& brush) {
        context_->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush);
    };
    create(0x1A1A1A, 1.0f, textBrush_);
    create(0x6E6E6E, 1.0f, secondaryBrush_);
    create(0xE5E5E5, 1.0f, hairlineBrush_);
    create(0xF4F4F4, 1.0f, hoverBrush_);
    create(0xEAEAEA, 1.0f, pressedBrush_);
    create(0xE0E0E0, 1.0f, buttonHoverBrush_);
    create(0xFFFFFF, 1.0f, surfaceBrush_);
    create(0xD8D8D8, 1.0f, trackBrush_);
    create(0xFFFFFF, kGlassPanelAlpha, glassPanelBrush_);
    create(0xFFFFFF, kGlassSurfaceAlpha, glassBrush_);
    create(0xFFFFFF, kGlassHoverAlpha, glassHoverBrush_);
    create(0xFFFFFF, kGlassStrongAlpha, glassStrongBrush_);
    create(0x000000, kGlassBorderAlpha, glassBorderBrush_);
    create(0x000000, kGlassBorderStrongAlpha, glassBorderStrongBrush_);
    create(0xFFFFFF, 1.0f, inverseBrush_);
    create(0x000000, 0.32f, dimBrush_);
    create(0xFFFFFF, 0.55f, gridBrush_);
    create(0xB3261E, 1.0f, errorBrush_);
}

bool VideoEditController::HasVisuals() const {
    return context_ && textBrush_ && secondaryBrush_ && hairlineBrush_ && hoverBrush_ &&
           pressedBrush_ && buttonHoverBrush_ && surfaceBrush_ && trackBrush_ &&
           glassPanelBrush_ && glassBrush_ && glassHoverBrush_ && glassStrongBrush_ &&
           glassBorderBrush_ && glassBorderStrongBrush_ && inverseBrush_ && dimBrush_ &&
           gridBrush_ && errorBrush_ && labelFormat_ && valueFormat_ && buttonFormat_ &&
           smallFormat_ && detailFormat_;
}

void VideoEditController::ShutdownVisuals() {
    labelFormat_.Reset();
    valueFormat_.Reset();
    buttonFormat_.Reset();
    smallFormat_.Reset();
    detailFormat_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    hairlineBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    buttonHoverBrush_.Reset();
    surfaceBrush_.Reset();
    trackBrush_.Reset();
    glassPanelBrush_.Reset();
    glassBrush_.Reset();
    glassHoverBrush_.Reset();
    glassStrongBrush_.Reset();
    glassBorderBrush_.Reset();
    glassBorderStrongBrush_.Reset();
    inverseBrush_.Reset();
    dimBrush_.Reset();
    gridBrush_.Reset();
    errorBrush_.Reset();
}

void VideoEditController::CreateTextFormats() {
    labelFormat_.Reset();
    valueFormat_.Reset();
    buttonFormat_.Reset();
    smallFormat_.Reset();
    detailFormat_.Reset();
    if (!dwriteFactory_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &labelFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr,
                                     DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.5f * scale, L"zh-CN",
                                     &valueFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &buttonFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     11.0f * scale, L"zh-CN", &smallFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     11.5f * scale, L"zh-CN", &detailFormat_);
    const auto configure = [](IDWriteTextFormat* format, DWRITE_TEXT_ALIGNMENT alignment,
                              bool wrap) {
        if (format != nullptr) {
            format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP
                                         : DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetTextAlignment(alignment);
        }
    };
    configure(labelFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING, false);
    configure(valueFormat_.Get(), DWRITE_TEXT_ALIGNMENT_TRAILING, false);
    configure(buttonFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER, false);
    configure(smallFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING, false);
    configure(detailFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING, true);
}

void VideoEditController::DrawGlassChip(ID2D1DeviceContext* context,
                                        const D2D1_RECT_F& rect, bool highlighted,
                                        bool strong) {
    const float radius = kGlassChipRadiusDip * std::max(1.0f, dpiScale_);
    ID2D1Brush* fill = highlighted ? glassHoverBrush_.Get()
                                   : (strong ? glassStrongBrush_.Get()
                                             : glassBrush_.Get());
    ID2D1Brush* border = highlighted || strong ? glassBorderStrongBrush_.Get()
                                               : glassBorderBrush_.Get();
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), fill);
    context->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), border, 1.0f);
}

void VideoEditController::DrawOverlay(ID2D1DeviceContext* context, float width, float height,
                                      float topBar) {
    if (context == nullptr || !surfaceBrush_) {
        return;
    }
    context_ = context;
    topBarHeight_ = topBar;
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    switch (mode_) {
        case Mode::Editing:
            DrawCropMode(context);
            break;
        case Mode::Exporting:
            DrawExporting(context);
            break;
        case Mode::None:
            DrawDock(context);
            if (popup_ != Popup::None) {
                DrawConfirmPopup(context);
            }
            break;
    }
    (void)width;
    (void)height;
}

void VideoEditController::DrawDock(ID2D1DeviceContext* context, float opacity) {
    if (!session_.CurrentIsVideo()) {
        return;
    }
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    const bool fading = alpha < 0.999f;
    if (fading) {
        // 过渡退出工具栏：玻璃面板、图标与提示一起淡出，避免整块界面瞬间消失。
        const auto apply = [alpha](ID2D1SolidColorBrush* brush) {
            if (brush != nullptr) {
                brush->SetOpacity(alpha);
            }
        };
        apply(glassPanelBrush_.Get());
        apply(glassBorderBrush_.Get());
        apply(textBrush_.Get());
        apply(errorBrush_.Get());
        apply(hoverBrush_.Get());
        apply(pressedBrush_.Get());
        apply(surfaceBrush_.Get());
        apply(hairlineBrush_.Get());
        apply(secondaryBrush_.Get());
    }
    const VideoEditLayout layout = Layout();
    const float scale = std::max(1.0f, dpiScale_);
    const float panelRadius = kGlassPanelRadiusDip * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(layout.dock, panelRadius, panelRadius),
                                  glassPanelBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(layout.dock, panelRadius, panelRadius),
                                  glassBorderBrush_.Get(), 1.0f);
    constexpr VideoDockAction actions[5] = {
        VideoDockAction::Edit, VideoDockAction::Reset, VideoDockAction::Save,
        VideoDockAction::SaveAs, VideoDockAction::Delete,
    };
    int hoverIndex = -1;
    for (int index = 0; index < 5; ++index) {
        const D2D1_RECT_F& rect = layout.dockItems[index];
        const VideoDockAction action = actions[index];
        const bool hovered = hoverAction_ == action || pressedAction_ == action;
        if (hovered) {
            hoverIndex = index;
        }
        edit_icons::DrawHoverFill(context, rect, scale,
                                  pressedAction_ == action ? pressedBrush_.Get()
                                                           : hoverBrush_.Get(),
                                  hovered);
        ID2D1Brush* brush = textBrush_.Get();
        if (action == VideoDockAction::Delete && hovered) {
            brush = errorBrush_.Get();
        }
        switch (action) {
            case VideoDockAction::Edit:
                edit_icons::DrawCropGlyph(context, rect, scale, brush);
                break;
            case VideoDockAction::Reset:
                edit_icons::DrawResetGlyph(context, rect, scale, brush);
                break;
            case VideoDockAction::Save:
                edit_icons::DrawSaveGlyph(context, rect, scale, brush);
                break;
            case VideoDockAction::SaveAs:
                edit_icons::DrawSaveAsGlyph(context, rect, scale, brush);
                break;
            case VideoDockAction::Delete:
                edit_icons::DrawDeleteGlyph(context, rect, scale, brush);
                break;
            default:
                break;
        }
    }
    if (hoverIndex >= 0 && hoverHint_.Visible()) {
        const VideoDockAction action = actions[hoverIndex];
        std::wstring label = DockLabel(action);
        const bool enabled = action == VideoDockAction::Delete ||
                             (action == VideoDockAction::Edit && CanEdit()) ||
                             (action == VideoDockAction::Reset && dirty_) ||
                             (action == VideoDockAction::Save && CanSave()) ||
                             (action == VideoDockAction::SaveAs && CanSaveAs());
        if (!enabled) {
            label = DisabledReason(action);
        }
        if (!label.empty()) {
            edit_icons::DrawTooltip(context, layout.content, layout.dockItems[hoverIndex],
                                    label.c_str(), scale, surfaceBrush_.Get(),
                                    hairlineBrush_.Get(), secondaryBrush_.Get(),
                                    smallFormat_.Get());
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
        restore(textBrush_.Get());
        restore(errorBrush_.Get());
        restore(hoverBrush_.Get());
        restore(pressedBrush_.Get());
        restore(surfaceBrush_.Get());
        restore(hairlineBrush_.Get());
        restore(secondaryBrush_.Get());
    }
}

void VideoEditController::SetCropBarOpacity(float opacity) {
    const float value = std::clamp(opacity, 0.0f, 1.0f);
    const auto apply = [value](ID2D1SolidColorBrush* brush) {
        if (brush != nullptr) {
            brush->SetOpacity(value);
        }
    };
    apply(textBrush_.Get());
    apply(glassPanelBrush_.Get());
    apply(glassBorderBrush_.Get());
    apply(glassBrush_.Get());
    apply(glassHoverBrush_.Get());
    apply(glassStrongBrush_.Get());
    apply(glassBorderStrongBrush_.Get());
}

void VideoEditController::DrawCropMode(ID2D1DeviceContext* context) {
    const float raw = transitionActive_ ? transitionRaw_ : 1.0f;
    const float maskOpacity = transitionActive_ ? SmoothStep((raw - 0.5f) / 0.5f) : 1.0f;
    const float barOpacity = transitionActive_ ? EaseOutCubic((raw - 0.3f) / 0.7f) : 1.0f;
    const float dockOpacity = transitionActive_ ? 1.0f - EaseOutCubic(raw / 0.45f) : 0.0f;
    const D2D1_RECT_F video = AnimatedVideoContentRect();
    VideoCropLayout bar = CropLayout();
    RECT client{};
    GetClientRect(hwnd_, &client);
    const float width = static_cast<float>(client.right - client.left);
    const float height = static_cast<float>(client.bottom - client.top);
    if (video.right > video.left && video.bottom > video.top) {
        const float videoWidth = video.right - video.left;
        const float videoHeight = video.bottom - video.top;
        const D2D1_RECT_F frame =
            D2D1::RectF(video.left + cropRect_.left * videoWidth,
                        video.top + cropRect_.top * videoHeight,
                        video.left + cropRect_.right * videoWidth,
                        video.top + cropRect_.bottom * videoHeight);
        dimBrush_->SetOpacity(maskOpacity);
        context->FillRectangle(D2D1::RectF(0.0f, topBarHeight_, width, frame.top),
                               dimBrush_.Get());
        context->FillRectangle(D2D1::RectF(0.0f, frame.bottom, width, height),
                               dimBrush_.Get());
        context->FillRectangle(
            D2D1::RectF(0.0f, frame.top, frame.left, frame.bottom), dimBrush_.Get());
        context->FillRectangle(
            D2D1::RectF(frame.right, frame.top, width, frame.bottom), dimBrush_.Get());
        dimBrush_->SetOpacity(1.0f);
        DrawCropFrame(context, video, frame, maskOpacity);
    }

    if (trimPanel_) {
        DrawTrimMode(context);
        return;
    }

    // 底栏随画布收敛从下方浮起：位置与透明度共用同一条缓动曲线。
    const float scale = std::max(1.0f, dpiScale_);
    const float barOffset = (1.0f - barOpacity) * 26.0f * scale;
    const auto shifted = [barOffset](const D2D1_RECT_F& rect) {
        return D2D1::RectF(rect.left, rect.top + barOffset, rect.right,
                           rect.bottom + barOffset);
    };
    bar.bar = shifted(bar.bar);
    for (int index = 0; index < 6; ++index) {
        bar.ratios[index] = shifted(bar.ratios[index]);
    }
    bar.lengthChip = shifted(bar.lengthChip);
    bar.readout = shifted(bar.readout);
    bar.cancel = shifted(bar.cancel);
    bar.apply = shifted(bar.apply);
    SetCropBarOpacity(barOpacity);
    const float panelRadius = kGlassPanelRadiusDip * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(bar.bar, panelRadius, panelRadius),
                                  glassPanelBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(bar.bar, panelRadius, panelRadius),
                                  glassBorderBrush_.Get(), 1.0f);
    for (int index = 0; index < 6; ++index) {
        const bool selected = index == cropPreset_;
        const bool highlighted = hoverCropRatio_ == index;
        DrawGlassChip(context, bar.ratios[index], highlighted, selected);
        if (buttonFormat_) {
            const wchar_t* label = RatioLabel(index);
            context->DrawText(label, static_cast<UINT32>(wcslen(label)), buttonFormat_.Get(),
                              bar.ratios[index], textBrush_.Get(),
                              D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        }
    }
    DrawGlassChip(context, bar.lengthChip, hoverCropLength_, false);
    if (buttonFormat_) {
        context->DrawText(L"时长", 2, buttonFormat_.Get(), bar.lengthChip,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    if (valueFormat_) {
        const PixelCrop crop = CurrentPixelCrop();
        if (crop.width > 0 && crop.height > 0) {
            wchar_t readout[48]{};
            swprintf_s(readout, L"%d × %d", crop.width, crop.height);
            context->DrawText(readout, static_cast<UINT32>(wcslen(readout)),
                              valueFormat_.Get(), bar.readout, textBrush_.Get(),
                              D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        }
    }
    DrawGlassChip(context, bar.cancel, hoverCropButton_ == 1, false);
    if (buttonFormat_) {
        context->DrawText(L"取消", 2, buttonFormat_.Get(), bar.cancel, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
    DrawGlassChip(context, bar.apply, hoverCropButton_ == 2, true);
    if (buttonFormat_) {
        context->DrawText(L"应用", 2, buttonFormat_.Get(), bar.apply, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
    SetCropBarOpacity(1.0f);
    if (dockOpacity > 0.01f) {
        DrawDock(context, dockOpacity);
    }
}

void VideoEditController::DrawCropFrame(ID2D1DeviceContext* context,
                                        const D2D1_RECT_F& video,
                                        const D2D1_RECT_F& frame, float opacity) {
    (void)video;
    const float alpha = std::clamp(opacity, 0.0f, 1.0f);
    const float scale = std::max(1.0f, dpiScale_);
    gridBrush_->SetOpacity(alpha);
    inverseBrush_->SetOpacity(alpha);
    context->PushAxisAlignedClip(frame, D2D1_ANTIALIAS_MODE_ALIASED);
    const float thirdWidth = (frame.right - frame.left) / 3.0f;
    const float thirdHeight = (frame.bottom - frame.top) / 3.0f;
    for (int index = 1; index <= 2; ++index) {
        const float x = frame.left + thirdWidth * index;
        const float y = frame.top + thirdHeight * index;
        context->DrawLine(D2D1::Point2F(x, frame.top), D2D1::Point2F(x, frame.bottom),
                          gridBrush_.Get(), 1.0f);
        context->DrawLine(D2D1::Point2F(frame.left, y), D2D1::Point2F(frame.right, y),
                          gridBrush_.Get(), 1.0f);
    }
    context->PopAxisAlignedClip();
    context->DrawRectangle(frame, inverseBrush_.Get(), 1.5f * scale);
    const float arm = 14.0f * scale;
    const float stroke = 2.6f * scale;
    ID2D1Brush* brush = inverseBrush_.Get();
    context->DrawLine(D2D1::Point2F(frame.left, frame.top),
                      D2D1::Point2F(frame.left + arm, frame.top), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.left, frame.top),
                      D2D1::Point2F(frame.left, frame.top + arm), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.right, frame.top),
                      D2D1::Point2F(frame.right - arm, frame.top), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.right, frame.top),
                      D2D1::Point2F(frame.right, frame.top + arm), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.left, frame.bottom),
                      D2D1::Point2F(frame.left + arm, frame.bottom), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.left, frame.bottom),
                      D2D1::Point2F(frame.left, frame.bottom - arm), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.right, frame.bottom),
                      D2D1::Point2F(frame.right - arm, frame.bottom), brush, stroke);
    context->DrawLine(D2D1::Point2F(frame.right, frame.bottom),
                      D2D1::Point2F(frame.right, frame.bottom - arm), brush, stroke);
    gridBrush_->SetOpacity(1.0f);
    inverseBrush_->SetOpacity(1.0f);
}

void VideoEditController::DrawTrimMode(ID2D1DeviceContext* context) {
    const VideoTrimLayout layout = TrimLayout();
    const float scale = std::max(1.0f, dpiScale_);
    context->FillRectangle(layout.bar, surfaceBrush_.Get());
    context->FillRectangle(
        D2D1::RectF(layout.bar.left, layout.bar.top, layout.bar.right,
                    layout.bar.top + 1.0f),
        hairlineBrush_.Get());

    const float centerY = (layout.play.top + layout.play.bottom) * 0.5f;
    const float centerX = (layout.play.left + layout.play.right) * 0.5f;
    const bool paused = session_.video() != nullptr ? session_.video()->Paused() : true;
    if (paused) {
        const float iconHeight = 16.0f * scale;
        const float iconWidth = 12.0f * scale;
        context->DrawLine(D2D1::Point2F(centerX - iconWidth * 0.4f, centerY - iconHeight * 0.5f),
                          D2D1::Point2F(centerX + iconWidth * 0.6f, centerY),
                          textBrush_.Get(), 1.6f * scale);
        context->DrawLine(D2D1::Point2F(centerX + iconWidth * 0.6f, centerY),
                          D2D1::Point2F(centerX - iconWidth * 0.4f, centerY + iconHeight * 0.5f),
                          textBrush_.Get(), 1.6f * scale);
        context->DrawLine(
            D2D1::Point2F(centerX - iconWidth * 0.4f, centerY + iconHeight * 0.5f),
            D2D1::Point2F(centerX - iconWidth * 0.4f, centerY - iconHeight * 0.5f),
            textBrush_.Get(), 1.6f * scale);
    } else {
        const float barWidth = 3.5f * scale;
        const float barHeightPause = 14.0f * scale;
        const float gap = 5.0f * scale;
        context->FillRectangle(
            D2D1::RectF(centerX - gap * 0.5f - barWidth, centerY - barHeightPause * 0.5f,
                        centerX - gap * 0.5f, centerY + barHeightPause * 0.5f),
            textBrush_.Get());
        context->FillRectangle(
            D2D1::RectF(centerX + gap * 0.5f, centerY - barHeightPause * 0.5f,
                        centerX + gap * 0.5f + barWidth, centerY + barHeightPause * 0.5f),
            textBrush_.Get());
    }

    if (smallFormat_) {
        const std::wstring range =
            L"入 " + FormatClock(trimIn_) + L"   出 " + FormatClock(trimOut_);
        const D2D1_RECT_F upper =
            D2D1::RectF(layout.readout.left, layout.readout.top + 8.0f * scale,
                        layout.readout.right, layout.readout.top + 28.0f * scale);
        context->DrawText(range.c_str(), static_cast<UINT32>(range.size()),
                          smallFormat_.Get(), upper, secondaryBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        const std::wstring durationText =
            L"时长 " + FormatClock(std::max(0.0, trimOut_ - trimIn_));
        const D2D1_RECT_F lower =
            D2D1::RectF(layout.readout.left, layout.readout.top + 28.0f * scale,
                        layout.readout.right, layout.readout.bottom - 4.0f * scale);
        context->DrawText(durationText.c_str(), static_cast<UINT32>(durationText.size()),
                          smallFormat_.Get(), lower, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    const float trackCenterY = (layout.track.top + layout.track.bottom) * 0.5f;
    const float trackHeight = 2.0f * scale;
    const float trackLeft = layout.track.left;
    const float trackRight = layout.track.right;
    const D2D1_RECT_F trackRect =
        D2D1::RectF(trackLeft, trackCenterY - trackHeight * 0.5f, trackRight,
                    trackCenterY + trackHeight * 0.5f);
    context->FillRoundedRectangle(D2D1::RoundedRect(trackRect, scale, scale),
                                  trackBrush_.Get());
    if (probe_.duration > 0.0 && trackRight > trackLeft) {
        const float inX =
            trackLeft + static_cast<float>(trimIn_ / probe_.duration) * (trackRight - trackLeft);
        const float outX = trackLeft +
                           static_cast<float>(trimOut_ / probe_.duration) *
                               (trackRight - trackLeft);
        if (outX > inX) {
            context->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(inX, trackCenterY - trackHeight * 0.5f, outX,
                                trackCenterY + trackHeight * 0.5f),
                    scale, scale),
                textBrush_.Get());
        }
        const float handleHeight = 16.0f * scale;
        context->FillRectangle(
            D2D1::RectF(inX - 1.5f * scale, trackCenterY - handleHeight * 0.5f,
                        inX + 1.5f * scale, trackCenterY + handleHeight * 0.5f),
            textBrush_.Get());
        context->FillRectangle(
            D2D1::RectF(outX - 1.5f * scale, trackCenterY - handleHeight * 0.5f,
                        outX + 1.5f * scale, trackCenterY + handleHeight * 0.5f),
            textBrush_.Get());
        if (VideoPresenter* video = session_.video(); video != nullptr) {
            const double position = video->Position();
            if (position >= 0.0 && position <= probe_.duration) {
                const float knobX = trackLeft +
                                    static_cast<float>(position / probe_.duration) *
                                        (trackRight - trackLeft);
                context->FillEllipse(
                    D2D1::Ellipse(D2D1::Point2F(knobX, trackCenterY), 3.5f * scale,
                                  3.5f * scale),
                    inverseBrush_.Get());
                context->DrawEllipse(
                    D2D1::Ellipse(D2D1::Point2F(knobX, trackCenterY), 3.5f * scale,
                                  3.5f * scale),
                    textBrush_.Get(), 1.0f);
            }
        }
    }

    const bool cropToolHovered = trimHover_ == TrimPart::CropTool;
    const bool cancelHovered = trimHover_ == TrimPart::Cancel;
    const bool applyHovered = trimHover_ == TrimPart::Apply;
    const float radius = kGlassChipRadiusDip * scale;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.cropTool, radius, radius),
        cropToolHovered ? hoverBrush_.Get() : surfaceBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(layout.cropTool, radius, radius),
                                  hairlineBrush_.Get(), 1.0f);
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.cancel, radius, radius),
        cancelHovered ? hoverBrush_.Get() : surfaceBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(layout.cancel, radius, radius),
                                  hairlineBrush_.Get(), 1.0f);
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.apply, radius, radius),
        applyHovered ? buttonHoverBrush_.Get() : pressedBrush_.Get());
    if (buttonFormat_) {
        context->DrawText(L"画面", 2, buttonFormat_.Get(), layout.cropTool, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        context->DrawText(L"取消", 2, buttonFormat_.Get(), layout.cancel, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        context->DrawText(L"应用", 2, buttonFormat_.Get(), layout.apply, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
}

void VideoEditController::DrawExporting(ID2D1DeviceContext* context) {
    const VideoExportLayout layout = ExportLayout();
    const float scale = std::max(1.0f, dpiScale_);
    const float panelRadius = kGlassPanelRadiusDip * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(layout.panel, panelRadius, panelRadius),
                                  surfaceBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(layout.panel, panelRadius, panelRadius),
                                  hairlineBrush_.Get(), 1.0f);
    const float centerX = (layout.panel.left + layout.panel.right) * 0.5f;
    const float centerY = layout.panel.top + 40.0f * scale;
    const float radius = 15.0f * scale;
    context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(centerX, centerY), radius, radius),
                         hairlineBrush_.Get(), 2.4f * scale);
    const float fraction = static_cast<float>(std::clamp(exportPercent_, 0, 100)) / 100.0f;
    if (fraction > 0.0f) {
        const int segments = std::max(1, static_cast<int>(std::ceil(fraction * 48.0f)));
        D2D1_POINT_2F previous{};
        for (int index = 0; index <= segments; ++index) {
            const float angle =
                (-90.0f + 360.0f * fraction * static_cast<float>(index) /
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
    swprintf_s(percent, L"%d%%", std::clamp(exportPercent_, 0, 100));
    if (buttonFormat_) {
        context->DrawText(percent, static_cast<UINT32>(wcslen(percent)),
                          buttonFormat_.Get(),
                          D2D1::RectF(layout.panel.left, centerY - 10.0f * scale,
                                      layout.panel.right, centerY + 10.0f * scale),
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    edit_icons::DrawHoverFill(context, layout.cancel, scale, hoverBrush_.Get(),
                              hoverExportCancel_);
    edit_icons::DrawCloseGlyph(context, layout.cancel, scale, textBrush_.Get());
}

void VideoEditController::DrawConfirmPopup(ID2D1DeviceContext* context) {
    const VideoConfirmLayout layout = ConfirmLayout();
    const float scale = std::max(1.0f, dpiScale_);
    const float radius = kGlassPanelRadiusDip * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(layout.popup, radius, radius),
                                  surfaceBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(layout.popup, radius, radius),
                                  hairlineBrush_.Get(), 1.0f);
    const bool overwrite = popup_ == Popup::Overwrite;
    const wchar_t* message =
        overwrite ? L"覆盖原文件并导出？" : L"导出将丢弃以下内容";
    if (labelFormat_) {
        context->DrawText(message, static_cast<UINT32>(wcslen(message)), labelFormat_.Get(),
                          D2D1::RectF(layout.popup.left + 18.0f * scale,
                                      layout.popup.top + 14.0f * scale,
                                      layout.popup.right - 18.0f * scale,
                                      layout.popup.top + 38.0f * scale),
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    std::wstring detail = overwrite ? L"重新编码有损，且不可恢复原画质"
                                    : DroppedContentSummary();
    if (detailFormat_ && !detail.empty()) {
        context->DrawText(detail.c_str(), static_cast<UINT32>(detail.size()),
                          detailFormat_.Get(),
                          D2D1::RectF(layout.popup.left + 18.0f * scale,
                                      layout.popup.top + 42.0f * scale,
                                      layout.popup.right - 18.0f * scale,
                                      layout.popup.top + 86.0f * scale),
                          secondaryBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    const bool primaryHovered = hoverConfirm_ == ConfirmPart::Primary;
    const bool primaryPressed = pressedConfirm_ == ConfirmPart::Primary;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.primary, 7.0f * scale, 7.0f * scale),
        primaryHovered ? buttonHoverBrush_.Get() : pressedBrush_.Get());
    const bool cancelHovered = hoverConfirm_ == ConfirmPart::Cancel;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.cancel, 7.0f * scale, 7.0f * scale),
        cancelHovered ? hoverBrush_.Get() : surfaceBrush_.Get());
    context->DrawRoundedRectangle(D2D1::RoundedRect(layout.cancel, 7.0f * scale,
                                                    7.0f * scale),
                                  hairlineBrush_.Get(), 1.0f);
    if (buttonFormat_) {
        const wchar_t* primaryText = overwrite ? L"覆盖" : L"继续导出";
        context->DrawText(primaryText, static_cast<UINT32>(wcslen(primaryText)),
                          buttonFormat_.Get(), layout.primary,
                          primaryPressed ? secondaryBrush_.Get() : textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        context->DrawText(L"取消", 2, buttonFormat_.Get(), layout.cancel, textBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
}

}  // namespace mediapeek
