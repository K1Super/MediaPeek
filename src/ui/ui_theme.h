#pragma once

#include <d2d1.h>

#include <cstdint>

namespace mediapeek {

// 画布与自绘窗口共用的视觉常量，所有尺寸均为 DIP。
constexpr uint32_t kCanvasColor = 0xFFFFFF;
constexpr float kTitleBarHeightDip = 56.0f;
constexpr float kTitlePaddingDip = 20.0f;
constexpr float kLogoSizeDip = 30.0f;
constexpr float kCaptionButtonWidthDip = 46.0f;
constexpr float kResizeBorderDip = 5.0f;

// 悬浮玻璃体系：编辑底栏与顶部 Toast 共用同一套透明色阶、描边与圆角。
constexpr float kGlassPanelAlpha = 0.30f;
constexpr float kGlassSurfaceAlpha = 0.55f;
constexpr float kGlassHoverAlpha = 0.75f;
constexpr float kGlassStrongAlpha = 0.92f;
constexpr float kGlassBorderAlpha = 0.08f;
constexpr float kGlassBorderStrongAlpha = 0.20f;
constexpr float kGlassPanelRadiusDip = 12.0f;
constexpr float kGlassChipRadiusDip = 8.0f;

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
};

struct ChromeLayout {
    D2D1_RECT_F titleBar{};
    D2D1_RECT_F logo{};
    D2D1_RECT_F title{};
    D2D1_RECT_F minimizeButton{};
    D2D1_RECT_F maximizeButton{};
    D2D1_RECT_F closeButton{};
};

ChromeLayout ComputeChromeLayout(float width, float height, float dpiScale);

// 返回指针下的自绘按钮；是否可用由调用方结合当前媒体状态判断。
ChromeButton HitTestChromeButton(const ChromeLayout& layout, float x, float y);

}  // namespace mediapeek
