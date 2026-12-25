#include "presentation/render/ui_renderer.h"

#include <d2d1_1helper.h>
#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "presentation/design/components/ui_components.h"
#include "presentation/design/edit_icons.h"
#include "presentation/design/media_icons.h"

namespace mediapeek {

// 视频控制栏：单行暗场玻璃胶囊，按钮、倍速、循环、时间、进度条与音量排在同一行。
void UiRenderer::DrawVideoControls(const ChromePaintState& state, float scale) {
    VideoBarLayout layout = ComputeVideoBarLayout(state.width, state.height, scale,
                                                  state.volumePopup, state.speedPopup);
    if (layout.panel.right <= layout.panel.left ||
        layout.panel.bottom <= layout.panel.top) {
        return;
    }
    const float opacity = std::clamp(state.videoBarOpacity, 0.0f, 1.0f);
    // 收起时整条控制栏向下收纳，展开时自下向上展开，并叠加透明度过渡。
    TranslateVideoBarLayout(layout, VideoBarSlideOffset(opacity, scale));
    context_->SetTransform(D2D1::Matrix3x2F::Identity());
    bool layered = false;
    if (opacity < 0.999f && videoBarLayer_) {
        const D2D1_LAYER_PARAMETERS1 params = D2D1::LayerParameters1(
            D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::IdentityMatrix(), opacity, nullptr, D2D1_LAYER_OPTIONS1_NONE);
        context_->PushLayer(params, videoBarLayer_.Get());
        layered = true;
    }

    const float chipRadius = kControlRadiusDip * scale;
    const float capsule = std::min((layout.panel.bottom - layout.panel.top) * 0.5f,
                                   kVideoBarRadiusDip * scale);
    ui::DrawGlassPanel(context_.Get(), layout.panel, capsule, scale);

    const auto chipFill = [&](const D2D1_RECT_F& rect, VideoBarHit hit) {
        const bool hovered = state.videoHover == hit;
        const bool pressed = state.videoPressed == hit;
        if (!hovered && !pressed) {
            return;
        }
        ui::DrawDarkGlassButtonFill(context_.Get(), rect, chipRadius, pressed);
    };

    ID2D1SolidColorBrush* ink = darkTextBrush_.Get();
    chipFill(layout.previous, VideoBarHit::Previous);
    media_icons::DrawPrevious(context_.Get(), layout.previous, scale, ink,
                              playGeometry_.Get());
    chipFill(layout.rewind, VideoBarHit::Rewind);
    media_icons::DrawRewind(context_.Get(), layout.rewind, scale, ink, playGeometry_.Get());
    chipFill(layout.play, VideoBarHit::PlayButton);
    if (state.paused) {
        media_icons::DrawPlay(context_.Get(), layout.play, scale, ink, playGeometry_.Get());
    } else {
        media_icons::DrawPause(context_.Get(), layout.play, scale, ink);
    }
    chipFill(layout.forward, VideoBarHit::Forward);
    media_icons::DrawForward(context_.Get(), layout.forward, scale, ink, playGeometry_.Get());
    chipFill(layout.next, VideoBarHit::Next);
    media_icons::DrawNext(context_.Get(), layout.next, scale, ink, playGeometry_.Get());

    // 分隔线：位于「下一首」与倍速芯片之间。
    const float centerY = (layout.panel.top + layout.panel.bottom) * 0.5f;
    if (darkSecondaryBrush_) {
        const float separatorX = (layout.next.right + layout.speed.left) * 0.5f;
        darkSecondaryBrush_->SetColor(D2D1::ColorF(kDarkTextColor, kDarkHairlineAlpha));
        context_->DrawLine(D2D1::Point2F(separatorX, centerY - 8.0f * scale),
                           D2D1::Point2F(separatorX, centerY + 8.0f * scale),
                           darkSecondaryBrush_.Get(), scale);
        darkSecondaryBrush_->SetColor(D2D1::ColorF(kDarkTextColor, kDarkSecondaryTextAlpha));
    }

    // 倍速芯片：仅描边，不铺底；展开时保持激活底。
    ui::DrawButtonSurface(context_.Get(), layout.speed, chipRadius, kDarkTextColor, 0.0f, true,
                          kDarkTextColor, kDarkHairlineAlpha, scale);
    chipFill(layout.speed, VideoBarHit::Speed);
    if (state.speedPopup) {
        ui::DrawDarkGlassButtonFill(context_.Get(), layout.speed, chipRadius, true);
    }
    if (speedFormat_) {
        const std::wstring speedText = FormatVideoSpeedLabel(state.speed);
        ID2D1Brush* speedBrush =
            std::abs(state.speed - 1.0) > 0.001 ? ink : darkSecondaryBrush_.Get();
        context_->DrawText(speedText.c_str(), static_cast<UINT32>(speedText.size()),
                           speedFormat_.Get(), layout.speed, speedBrush,
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    chipFill(layout.repeat, VideoBarHit::Repeat);
    media_icons::DrawPlayModeGlyph(
        context_.Get(), layout.repeat, scale, ink,
        state.repeat ? media_icons::PlayModeGlyph::Loop : media_icons::PlayModeGlyph::LoopOff,
        state.repeatAnim);

    // 时间：当前 / 总长合并为一段读数，与进度条同行。
    if (videoTimeFormat_) {
        std::wstring timeText = state.positionText;
        if (!state.durationText.empty()) {
            if (!timeText.empty()) {
                timeText += L" / ";
            }
            timeText += state.durationText;
        }
        if (!timeText.empty()) {
            context_->DrawText(timeText.c_str(), static_cast<UINT32>(timeText.size()),
                               videoTimeFormat_.Get(), layout.time, darkSecondaryBrush_.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        }
    }

    const bool seekActive = state.videoHover == VideoBarHit::SeekBar ||
                            state.videoPressed == VideoBarHit::SeekBar;
    const float trackHeight = (seekActive ? 4.0f : 3.0f) * scale;
    const float seekCenterY = (layout.seek.top + layout.seek.bottom) * 0.5f;
    const D2D1_RECT_F trackRect =
        D2D1::RectF(layout.seek.left, seekCenterY - trackHeight * 0.5f, layout.seek.right,
                    seekCenterY + trackHeight * 0.5f);
    if (trackRect.right > trackRect.left) {
        double ratio = 0.0;
        if (state.duration > 0.0) {
            ratio = std::clamp(state.position / state.duration, 0.0, 1.0);
        }
        ui::DrawProgressBar(context_.Get(), trackRect, static_cast<float>(ratio), scale,
                            seekActive);
    }

    chipFill(layout.volume, VideoBarHit::Volume);
    if (state.volumePopup) {
        // 弹层可见期间音量键保持玻璃激活底色，建立按钮与弹层的归属关系。
        ui::DrawDarkGlassButtonFill(context_.Get(), layout.volume, chipRadius, true);
    }
    edit_icons::DrawVolumeGlyph(context_.Get(), layout.volume, scale, ink,
                                state.muted || state.volume <= 0.5);

    if (state.volumePopup) {
        // 与音频音量弹层共用同一绘制实现：暗场玻璃面 + 竖直音量轨。
        const float volumeRatio =
            static_cast<float>(std::clamp(state.volume / 100.0, 0.0, 1.0));
        const float volumeEmphasis =
            (state.videoHover == VideoBarHit::VolumeSlider ||
             state.videoPressed == VideoBarHit::VolumeSlider)
                ? 1.0f
                : 0.0f;
        ui::DrawVolumePopup(context_.Get(), layout.volumePopup, layout.volumeTrack, volumeRatio,
                            scale, state.volumePopupAnim, volumeEmphasis);
    }

    // 倍速胶囊：暗场玻璃，悬停行以玻璃亮底表达。
    if (state.speedPopup) {
        ui::DrawGlassPanel(context_.Get(), layout.speedPopup, kPanelRadiusDip * scale, scale);
        for (int index = 0; index < kVideoSpeedPresetCount; ++index) {
            const D2D1_RECT_F& row = layout.speedOptions[index];
            const bool hovered = index == state.speedHover;
            const bool selected = std::abs(state.speed - kVideoSpeedPresets[index]) < 0.001;
            if (selected) {
                ui::DrawDarkGlassButtonFill(context_.Get(), row, chipRadius, true);
            } else if (hovered) {
                ui::DrawDarkGlassButtonFill(context_.Get(), row, chipRadius, false);
            }
            IDWriteTextFormat* rowFormat =
                selected && speedBoldFormat_ ? speedBoldFormat_.Get() : speedFormat_.Get();
            if (rowFormat == nullptr) {
                continue;
            }
            ID2D1Brush* brush = (selected || hovered) ? ink : darkSecondaryBrush_.Get();
            const std::wstring label = FormatVideoSpeedLabel(kVideoSpeedPresets[index]);
            context_->DrawText(label.c_str(), static_cast<UINT32>(label.size()), rowFormat, row,
                               brush, D2D1_DRAW_TEXT_OPTIONS_CLIP,
                               DWRITE_MEASURING_MODE_NATURAL);
        }
    }

    const D2D1_RECT_F* hoverAnchor = nullptr;
    const wchar_t* hoverLabel = nullptr;
    // 底栏按钮悬停提示：统一浮于控制栏上沿，文案随播放与循环状态切换。
    switch (state.videoHover) {
        case VideoBarHit::Previous:
            hoverAnchor = &layout.previous;
            hoverLabel = L"上一个";
            break;
        case VideoBarHit::Rewind:
            hoverAnchor = &layout.rewind;
            hoverLabel = L"快退 5 秒";
            break;
        case VideoBarHit::PlayButton:
            hoverAnchor = &layout.play;
            hoverLabel = state.paused ? L"播放" : L"暂停";
            break;
        case VideoBarHit::Forward:
            hoverAnchor = &layout.forward;
            hoverLabel = L"快进 5 秒";
            break;
        case VideoBarHit::Next:
            hoverAnchor = &layout.next;
            hoverLabel = L"下一个";
            break;
        case VideoBarHit::Repeat:
            hoverAnchor = &layout.repeat;
            hoverLabel = state.repeat ? L"关闭循环播放" : L"循环播放";
            break;
        case VideoBarHit::Volume:
            if (!state.volumePopup) {
                hoverAnchor = &layout.volume;
                hoverLabel = L"音量";
            }
            break;
        case VideoBarHit::Speed:
            if (!state.speedPopup) {
                hoverAnchor = &layout.speed;
                hoverLabel = L"播放速度";
            }
            break;
        default:
            break;
    }
    if (hoverAnchor != nullptr && hoverLabel != nullptr && state.videoHintVisible) {
        // 提示气泡与底栏同款暗场玻璃（0x1A1A1C 46% + 白 8% 描边 + 白字）。
        ui::DrawTooltip(context_.Get(), D2D1::RectF(0.0f, 0.0f, state.width, state.height),
                        *hoverAnchor, hoverLabel, scale, toastFormat_.Get(),
                        ui::TooltipPlacement::Above);
    }
    if (layered) {
        context_->PopLayer();
    }
}

}  // namespace mediapeek
