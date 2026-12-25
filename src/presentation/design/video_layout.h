#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <string>

#include <d2d1helper.h>

#include "presentation/design/ui_theme.h"

namespace mediapeek {

// 视频控制条使用 DIP 布局，渲染与命中测试共用同一组几何。
// 单行胶囊：按钮、倍速、循环、时间、进度条与音量全部排在同一行。
enum class VideoBarHit {
    None,
    Previous,
    Rewind,
    PlayButton,
    Forward,
    Next,
    SeekBar,
    Volume,
    Repeat,
    VolumeSlider,
    Speed,
    SpeedOption,
};

struct VideoBarLayout {
    D2D1_RECT_F panel{};
    D2D1_RECT_F previous{};
    D2D1_RECT_F rewind{};
    D2D1_RECT_F play{};
    D2D1_RECT_F forward{};
    D2D1_RECT_F next{};
    D2D1_RECT_F speed{};
    D2D1_RECT_F repeat{};
    D2D1_RECT_F time{};
    D2D1_RECT_F seek{};
    D2D1_RECT_F volume{};
    D2D1_RECT_F volumePopup{};
    D2D1_RECT_F volumeTrack{};
    D2D1_RECT_F speedPopup{};
    D2D1_RECT_F speedOptions[kVideoSpeedPresetCount]{};
};

inline VideoBarLayout ComputeVideoBarLayout(float width, float height, float dpiScale,
                                            bool volumePopup, bool speedPopup = false) {
    VideoBarLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    const float gap = kVideoBarGapDip * scale;
    const float paddingX = kVideoBarPaddingXDip * scale;
    const float itemHeight = kVideoBarHeightDip * scale;

    // 除进度条外的固定宽度（DIP）：5 个播放按钮 + 分隔 + 倍速 + 循环 + 时间 + 音量。
    const float fixedWidth =
        (kVideoBarButtonDip * 4.0f + kVideoBarPlayDip + 1.0f + kVideoSpeedChipWidthDip +
         kVideoBarButtonDip + kVideoBarTimeWidthDip + kVideoBarButtonDip) *
        scale;
    const float gapsWidth = gap * 10.0f;
    const float available = std::max(1.0f, width - kVideoBarEdgeMarginDip * 2.0f * scale);
    const float naturalProgress = kVideoBarProgressWidthDip * scale;
    const float fixedTotal = fixedWidth + gapsWidth + paddingX * 2.0f;
    const float progressWidth =
        std::clamp(naturalProgress - std::max(0.0f, fixedTotal + naturalProgress - available),
                   60.0f * scale, naturalProgress);
    const float panelWidth = fixedTotal + progressWidth;
    const float panelLeft = (width - panelWidth) * 0.5f;
    const float panelTop =
        height - (kVideoBarHeightDip + kVideoBarBottomDip) * scale;
    layout.panel = D2D1::RectF(panelLeft, panelTop, panelLeft + panelWidth,
                               panelTop + itemHeight);
    const float centerY = panelTop + itemHeight * 0.5f;

    const auto placeButton = [&](float x, float size) {
        return D2D1::RectF(x, centerY - size * scale * 0.5f, x + size * scale,
                           centerY + size * scale * 0.5f);
    };
    const auto placeBox = [&](float x, float w, float h) {
        return D2D1::RectF(x, centerY - h * scale * 0.5f, x + w * scale,
                           centerY + h * scale * 0.5f);
    };

    float cursor = panelLeft + paddingX;
    layout.previous = placeButton(cursor, kVideoBarButtonDip);
    cursor += kVideoBarButtonDip * scale + gap;
    layout.rewind = placeButton(cursor, kVideoBarButtonDip);
    cursor += kVideoBarButtonDip * scale + gap;
    layout.play = placeButton(cursor, kVideoBarPlayDip);
    cursor += kVideoBarPlayDip * scale + gap;
    layout.forward = placeButton(cursor, kVideoBarButtonDip);
    cursor += kVideoBarButtonDip * scale + gap;
    layout.next = placeButton(cursor, kVideoBarButtonDip);
    cursor += kVideoBarButtonDip * scale + gap;
    cursor += 1.0f * scale + gap;  // 分隔线占位
    layout.speed = placeBox(cursor, kVideoSpeedChipWidthDip, kVideoBarButtonDip);
    cursor += kVideoSpeedChipWidthDip * scale + gap;
    layout.repeat = placeButton(cursor, kVideoBarButtonDip);
    cursor += kVideoBarButtonDip * scale + gap;
    layout.time = placeBox(cursor, kVideoBarTimeWidthDip, 20.0f);
    cursor += kVideoBarTimeWidthDip * scale + gap;
    layout.seek = D2D1::RectF(cursor, centerY - 10.0f * scale, cursor + progressWidth,
                              centerY + 10.0f * scale);
    cursor += progressWidth + gap;
    layout.volume = placeButton(cursor, kVideoBarButtonDip);

    if (volumePopup) {
        // 竖直玻璃胶囊：底端紧贴音量图标上方，自下而上增长，滑块底端为 0、顶端为 100。
        const float popupHeight = kVolumePopupHeightDip * scale;
        const float centerX = (layout.volume.left + layout.volume.right) * 0.5f;
        const float bottom = layout.volume.top - kVolumePopupGapDip * scale;
        layout.volumePopup =
            D2D1::RectF(centerX - kVolumePopupWidthDip * 0.5f * scale, bottom - popupHeight,
                        centerX + kVolumePopupWidthDip * 0.5f * scale, bottom);
        layout.volumeTrack =
            D2D1::RectF(centerX - kVolumeTrackWidthDip * 0.5f * scale,
                        layout.volumePopup.top + kVolumePopupInsetDip * scale,
                        centerX + kVolumeTrackWidthDip * 0.5f * scale,
                        layout.volumePopup.bottom - kVolumePopupInsetDip * scale);
    }
    if (speedPopup) {
        // 倍速胶囊与音量弹层同源：底端紧贴倍速芯片上方，预设行自上而下排列。
        const float popupWidth = kVideoBarSpeedPopupWidthDip * scale;
        const float optionHeight = kVideoBarSpeedOptionHeightDip * scale;
        const float padding = kVideoBarSpeedPopupPaddingDip * scale;
        const float centerX = (layout.speed.left + layout.speed.right) * 0.5f;
        const float bottom = layout.speed.top - kTooltipGapDip * scale;
        const float popupHeight = optionHeight * kVideoSpeedPresetCount + padding * 2.0f;
        layout.speedPopup = D2D1::RectF(centerX - popupWidth * 0.5f,
                                        bottom - popupHeight,
                                        centerX + popupWidth * 0.5f, bottom);
        for (int index = 0; index < kVideoSpeedPresetCount; ++index) {
            const float top = layout.speedPopup.top + padding + optionHeight * index;
            layout.speedOptions[index] =
                D2D1::RectF(layout.speedPopup.left + 4.0f * scale, top,
                            layout.speedPopup.right - 4.0f * scale, top + optionHeight);
        }
    }
    return layout;
}

// 收起/展开动画：整条控制栏沿垂直方向平移，向下收纳、向上展开。
inline float VideoBarSlideOffset(float reveal, float dpiScale) {
    const float scale = std::max(1.0f, dpiScale);
    return (1.0f - std::clamp(reveal, 0.0f, 1.0f)) *
           (kVideoBarHeightDip + kVideoBarBottomDip) * scale;
}

inline void TranslateVideoBarLayout(VideoBarLayout& layout, float offsetY) {
    if (offsetY == 0.0f) {
        return;
    }
    D2D1_RECT_F* rects[] = {&layout.panel,     &layout.previous, &layout.rewind,
                            &layout.play,      &layout.forward,  &layout.next,
                            &layout.speed,     &layout.repeat,   &layout.time,
                            &layout.seek,      &layout.volume,   &layout.volumePopup,
                            &layout.volumeTrack, &layout.speedPopup};
    for (D2D1_RECT_F* rect : rects) {
        rect->top += offsetY;
        rect->bottom += offsetY;
    }
    for (D2D1_RECT_F& option : layout.speedOptions) {
        option.top += offsetY;
        option.bottom += offsetY;
    }
}

inline double ComputeVideoSeekRatio(const VideoBarLayout& layout, float clientX) {
    if (layout.seek.right <= layout.seek.left) {
        return 0.0;
    }
    return std::clamp(static_cast<double>(clientX - layout.seek.left) /
                          static_cast<double>(layout.seek.right - layout.seek.left),
                      0.0, 1.0);
}

// 竖直滑块：底端为 0、顶端为 1。
inline double ComputeVideoVolumeRatio(const VideoBarLayout& layout, float clientY) {
    if (layout.volumeTrack.bottom <= layout.volumeTrack.top) {
        return 0.0;
    }
    return std::clamp(static_cast<double>(layout.volumeTrack.bottom - clientY) /
                          static_cast<double>(layout.volumeTrack.bottom -
                                              layout.volumeTrack.top),
                      0.0, 1.0);
}

// 显示用倍速标签：去掉多余小数位，倍数统一使用「×」表达。
inline std::wstring FormatVideoSpeedLabel(double speed) {
    const int hundredths = static_cast<int>(std::lround(std::clamp(speed, 0.01, 9.99) * 100.0));
    wchar_t text[32]{};
    if (hundredths % 100 == 0) {
        swprintf_s(text, L"%d×", hundredths / 100);
    } else if (hundredths % 10 == 0) {
        swprintf_s(text, L"%.1f×", hundredths / 100.0);
    } else {
        swprintf_s(text, L"%.2f×", hundredths / 100.0);
    }
    return text;
}

}  // namespace mediapeek
