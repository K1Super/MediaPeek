#pragma once

#include <algorithm>
#include <cstdint>

#include <d2d1helper.h>

namespace mediapeek {

// 视频控制条使用 DIP 布局，渲染与命中测试共用同一组常量。
// 两行结构：上行为进度条与时间，下行为居中的操作按钮，音量独占右侧。
constexpr float kVideoBarHeightDip = 80.0f;
constexpr float kVideoBarPanelHeightDip = 70.0f;
constexpr float kVideoBarSideMarginDip = 20.0f;
constexpr float kVideoBarBottomMarginDip = 10.0f;
constexpr float kVideoBarButtonSizeDip = 28.0f;
constexpr float kVideoBarPlaySizeDip = 30.0f;
constexpr float kVideoBarGapDip = 6.0f;
constexpr float kVideoBarPaddingDip = 8.0f;
constexpr float kVideoBarSeekRowHeightDip = 18.0f;
constexpr float kVideoSeekTimeGapDip = 14.0f;
constexpr float kVideoTimeWidthDip = 64.0f;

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
};

struct VideoBarLayout {
    D2D1_RECT_F panel{};
    D2D1_RECT_F previous{};
    D2D1_RECT_F rewind{};
    D2D1_RECT_F play{};
    D2D1_RECT_F forward{};
    D2D1_RECT_F next{};
    D2D1_RECT_F startTime{};
    D2D1_RECT_F endTime{};
    D2D1_RECT_F seek{};
    D2D1_RECT_F volume{};
    D2D1_RECT_F repeat{};
    D2D1_RECT_F volumePopup{};
    D2D1_RECT_F volumeTrack{};
};

inline VideoBarLayout ComputeVideoBarLayout(float width, float height, float dpiScale,
                                            bool volumePopup) {
    VideoBarLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    const float panelTop =
        height - (kVideoBarBottomMarginDip + kVideoBarPanelHeightDip) * scale;
    layout.panel = D2D1::RectF(
        kVideoBarSideMarginDip * scale, panelTop,
        std::max(kVideoBarSideMarginDip * scale, width - kVideoBarSideMarginDip * scale),
        height - kVideoBarBottomMarginDip * scale);
    const float innerLeft = layout.panel.left + kVideoBarPaddingDip * scale;
    const float innerRight = layout.panel.right - kVideoBarPaddingDip * scale;

    // 上行：起始时间贴左、结束时间贴右，进度条铺在两者之间。
    const float seekTop = layout.panel.top + kVideoBarPaddingDip * scale;
    const float seekBottom = seekTop + kVideoBarSeekRowHeightDip * scale;
    const float timeWidth = kVideoTimeWidthDip * scale;
    layout.startTime = D2D1::RectF(innerLeft, seekTop, innerLeft + timeWidth, seekBottom);
    layout.endTime = D2D1::RectF(std::max(innerLeft, innerRight - timeWidth), seekTop,
                                 innerRight, seekBottom);
    layout.seek = D2D1::RectF(
        layout.startTime.right + kVideoSeekTimeGapDip * scale, seekTop,
        std::max(layout.startTime.right + kVideoSeekTimeGapDip * scale,
                 layout.endTime.left - kVideoSeekTimeGapDip * scale),
        seekBottom);

    // 下行：操作按钮整体居中，音量贴右侧，垂直中心与按钮行一致。
    const float centerY = layout.panel.bottom - kVideoBarPaddingDip * scale -
                          kVideoBarPlaySizeDip * scale * 0.5f;
    const auto placeButton = [&](float x, float size) {
        return D2D1::RectF(x, centerY - size * scale * 0.5f, x + size * scale,
                           centerY + size * scale * 0.5f);
    };
    const float groupWidth =
        (kVideoBarButtonSizeDip * 5.0f + kVideoBarPlaySizeDip + kVideoBarGapDip * 5.0f) *
        scale;
    float cursor = (layout.panel.left + layout.panel.right - groupWidth) * 0.5f;
    layout.previous = placeButton(cursor, kVideoBarButtonSizeDip);
    cursor += (kVideoBarButtonSizeDip + kVideoBarGapDip) * scale;
    layout.rewind = placeButton(cursor, kVideoBarButtonSizeDip);
    cursor += (kVideoBarButtonSizeDip + kVideoBarGapDip) * scale;
    layout.play = placeButton(cursor, kVideoBarPlaySizeDip);
    cursor += (kVideoBarPlaySizeDip + kVideoBarGapDip) * scale;
    layout.forward = placeButton(cursor, kVideoBarButtonSizeDip);
    cursor += (kVideoBarButtonSizeDip + kVideoBarGapDip) * scale;
    layout.next = placeButton(cursor, kVideoBarButtonSizeDip);
    cursor += (kVideoBarButtonSizeDip + kVideoBarGapDip) * scale;
    layout.repeat = placeButton(cursor, kVideoBarButtonSizeDip);
    layout.volume = placeButton(innerRight - kVideoBarButtonSizeDip * scale,
                                kVideoBarButtonSizeDip);

    if (volumePopup) {
        // 竖直玻璃胶囊：底端紧贴音量图标上方，自下而上增长，滑块底端为 0、顶端为 100。
        const float popupWidth = 44.0f * scale;
        const float popupHeight = 120.0f * scale;
        const float centerX = (layout.volume.left + layout.volume.right) * 0.5f;
        const float bottom = layout.volume.top - 8.0f * scale;
        layout.volumePopup = D2D1::RectF(centerX - popupWidth * 0.5f,
                                         bottom - popupHeight,
                                         centerX + popupWidth * 0.5f, bottom);
        const float trackWidth = 3.2f * scale;
        layout.volumeTrack = D2D1::RectF(centerX - trackWidth * 0.5f,
                                         layout.volumePopup.top + 14.0f * scale,
                                         centerX + trackWidth * 0.5f,
                                         layout.volumePopup.bottom - 14.0f * scale);
    }
    return layout;
}

// 收起/展开动画：整条控制栏沿垂直方向平移，向下收纳、向上展开。
inline float VideoBarSlideOffset(float reveal, float dpiScale) {
    const float scale = std::max(1.0f, dpiScale);
    return (1.0f - std::clamp(reveal, 0.0f, 1.0f)) * kVideoBarHeightDip * scale;
}

inline void TranslateVideoBarLayout(VideoBarLayout& layout, float offsetY) {
    if (offsetY == 0.0f) {
        return;
    }
    D2D1_RECT_F* rects[] = {&layout.panel,     &layout.previous,  &layout.rewind,
                            &layout.play,      &layout.forward,    &layout.next,
                            &layout.startTime, &layout.endTime,     &layout.seek,
                            &layout.volume,    &layout.repeat,      &layout.volumePopup,
                            &layout.volumeTrack};
    for (D2D1_RECT_F* rect : rects) {
        rect->top += offsetY;
        rect->bottom += offsetY;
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

}  // namespace mediapeek
