#pragma once

#include <d2d1.h>

#include <cstdint>

namespace mediapeek {

// 画布与自绘窗口共用的视觉常量，所有尺寸均为 DIP。
constexpr uint32_t kCanvasColor = 0xFFFFFF;
constexpr uint32_t kTextColor = 0x1A1A1A;
constexpr uint32_t kSecondaryTextColor = 0x6E6E6E;
constexpr uint32_t kMutedTextColor = 0xA6A6A6;
constexpr uint32_t kDisabledTextColor = 0xA6A6A6;
constexpr uint32_t kHairlineColor = 0xE8E8E8;
constexpr uint32_t kHoverFillColor = 0xF2F2F2;
constexpr uint32_t kPressedFillColor = 0xE6E6E6;
constexpr uint32_t kBorderColor = 0xD2D2D2;
constexpr uint32_t kDangerColor = 0xB3261E;
constexpr uint32_t kTrackColor = 0xE8E8E8;
constexpr uint32_t kButtonPrimaryColor = 0xEDEDED;
constexpr uint32_t kButtonPrimaryHoverColor = 0xE2E2E2;
constexpr uint32_t kButtonPrimaryPressedColor = 0xD8D8D8;
constexpr uint32_t kButtonSecondaryHoverColor = 0xF4F4F4;
constexpr float kPanelRadiusDip = 12.0f;
constexpr float kControlRadiusDip = 8.0f;
constexpr float kTitleBarHeightDip = 42.0f;
constexpr float kTitlePaddingDip = 20.0f;
constexpr float kLogoSizeDip = 30.0f;
constexpr float kCaptionButtonWidthDip = 46.0f;
constexpr float kResizeBorderDip = 5.0f;
// 标题栏「正在播放」芯片：完整态宽 220、紧凑态 32，高 26，圆角 8。
constexpr float kNowPlayingChipWidthDip = 220.0f;
constexpr float kNowPlayingChipCompactWidthDip = 32.0f;
constexpr float kNowPlayingChipHeightDip = 26.0f;
constexpr float kNowPlayingChipGapDip = 12.0f;
constexpr float kNowPlayingChipCompactBreakpointDip = 900.0f;

// 悬浮玻璃体系：编辑底栏与顶部 Toast 共用同一套透明色阶、描边与圆角。
constexpr float kGlassPanelAlpha = 0.30f;
constexpr float kGlassSurfaceAlpha = 0.55f;
constexpr float kGlassHoverAlpha = 0.75f;
constexpr float kGlassStrongAlpha = 0.92f;
constexpr float kGlassBorderAlpha = 0.08f;
constexpr float kGlassBorderStrongAlpha = 0.20f;
constexpr float kGlassTrackAlpha = 0.14f;
constexpr float kGlassPanelRadiusDip = 12.0f;
constexpr float kGlassChipRadiusDip = 8.0f;
// 音量弹层：音频与视频共用同一胶囊尺寸、竖直轨宽度与滑块半径。
constexpr float kVolumePopupWidthDip = 44.0f;
constexpr float kVolumePopupHeightDip = 120.0f;
constexpr float kVolumePopupGapDip = 8.0f;
constexpr float kVolumePopupInsetDip = 14.0f;
constexpr float kVolumeTrackWidthDip = 3.2f;
constexpr float kVolumeKnobRadiusDip = 4.2f;

// 右侧竖向导航栏布局常量：照片编辑与视频编辑共用同一几何骨架。
constexpr float kDockWidthDip = 48.0f;
constexpr float kDockButtonSizeDip = 36.0f;
constexpr float kDockButtonGapDip = 4.0f;
constexpr float kDockPaddingDip = 6.0f;
constexpr float kDockRightMarginDip = 8.0f;
constexpr float kDockMinTopDip = 12.0f;

enum class ChromeButton {
    None,
    Minimize,
    Maximize,
    Close,
    NowPlaying,
};

struct ChromeLayout {
    D2D1_RECT_F titleBar{};
    D2D1_RECT_F logo{};
    D2D1_RECT_F title{};
    D2D1_RECT_F minimizeButton{};
    D2D1_RECT_F maximizeButton{};
    D2D1_RECT_F closeButton{};
};

ChromeLayout ComputeChromeLayout(float width, float height, float dpiScale,
                                 float nowPlayingWidth = 0.0f);

// 返回指针下的自绘按钮；nowPlaying 非空时把芯片纳入命中。
ChromeButton HitTestChromeButton(const ChromeLayout& layout, float x, float y,
                                 const D2D1_RECT_F* nowPlaying = nullptr);

// 「正在播放」芯片矩形：右缘 = 最小化按钮左 − 12；仅 Photo/Video 模式且非全屏使用。
D2D1_RECT_F ComputeNowPlayingChipRect(float clientWidth, float dpiScale, bool compact);

}  // namespace mediapeek
