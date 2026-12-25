#pragma once

#include <d2d1.h>

#include <cstdint>

namespace mediapeek {

// 界面设计体系唯一令牌源：颜色、字号、圆角、玻璃、动效、布局全部在此定义。
// 业务绘制代码不得再写入字面色值、圆角、字号与时长。

// ===== 颜色 · 亮场 =====
constexpr uint32_t kCanvasColor = 0xFFFFFF;
constexpr uint32_t kTextColor = 0x1A1A1A;
constexpr uint32_t kSecondaryTextColor = 0x6E6E6E;
constexpr uint32_t kMutedTextColor = 0xA6A6A6;
constexpr uint32_t kDisabledTextColor = 0xA6A6A6;
constexpr uint32_t kHairlineColor = 0xE8E8E8;
constexpr uint32_t kHoverFillColor = 0xF2F2F2;
constexpr uint32_t kPressedFillColor = 0xE6E6E6;
constexpr uint32_t kBorderColor = 0xD2D2D2;
constexpr uint32_t kBorderInactiveColor = 0xE4E4E4;
constexpr uint32_t kDangerColor = 0xB3261E;
constexpr uint32_t kDangerHoverColor = 0xC42B1C;
constexpr uint32_t kTrackColor = 0xE8E8E8;
constexpr uint32_t kButtonPrimaryColor = 0xEDEDED;
constexpr uint32_t kButtonPrimaryHoverColor = 0xE2E2E2;
constexpr uint32_t kButtonPrimaryPressedColor = 0xD8D8D8;
constexpr uint32_t kButtonSecondaryHoverColor = 0xF4F4F4;
constexpr float kScrimAlpha = 0.22f;

// ===== 颜色 · 暗场（视频与暗色玻璃） =====
constexpr uint32_t kDarkCanvasColor = 0x080808;
constexpr uint32_t kDarkTextColor = 0xFFFFFF;
constexpr float kDarkTextAlpha = 0.92f;
constexpr float kDarkSecondaryTextAlpha = 0.60f;
constexpr float kDarkMutedTextAlpha = 0.40f;
constexpr float kDarkHairlineAlpha = 0.12f;
constexpr float kDarkHoverFillAlpha = 0.12f;
constexpr float kDarkPressedFillAlpha = 0.18f;
constexpr float kDarkTrackAlpha = 0.14f;
constexpr uint32_t kDarkDangerColor = 0xFF7A70;

// ===== 字体（唯一字族 Microsoft YaHei UI） =====
constexpr float kFontDisplayDip = 30.0f;
constexpr float kFontDisplaySmDip = 24.0f;
constexpr float kFontHeroDip = 28.0f;
constexpr float kFontTitleDip = 20.0f;
constexpr float kFontHeadingDip = 16.0f;
constexpr float kFontSubheadingDip = 14.0f;
constexpr float kFontBodyDip = 13.0f;
constexpr float kFontBodySmDip = 12.5f;
constexpr float kFontCaptionDip = 12.0f;
constexpr float kFontMicroDip = 11.5f;

// ===== 圆角与描边 =====
constexpr float kControlRadiusDip = 8.0f;
constexpr float kPanelRadiusDip = 12.0f;
constexpr float kStrokeHairlineDip = 1.0f;
constexpr float kStrokeFocusFrameDip = 1.5f;
constexpr float kStrokeHandleDip = 2.6f;

// ===== 音乐唱片背景（中性灰阶、静止无动画） =====
constexpr uint32_t kAudioBgDiscColor = 0xF8F8F8;
constexpr uint32_t kAudioBgGrooveColor = 0xE6E6E6;
constexpr uint32_t kAudioBgGrooveStrongColor = 0xD8D8D8;
constexpr uint32_t kAudioBgLabelColor = 0xF0F0F0;
constexpr uint32_t kAudioBgLabelRingColor = 0xCCCCCC;
constexpr uint32_t kAudioBgTonearmColor = 0xDADADA;

// ===== 玻璃材质：全站唯一暗场玻璃（0x1A1A1C 46% 填充 + 白 8% 描边） =====
constexpr uint32_t kDarkGlassFillColor = 0x1A1A1C;
constexpr float kDarkGlassFillAlpha = 0.46f;
constexpr float kDarkGlassBorderAlpha = 0.08f;
constexpr float kDarkGlassBorderStrongAlpha = 0.18f;

// ===== 标题栏与窗口 =====
constexpr float kTitleBarHeightDip = 42.0f;
constexpr float kTitlePaddingDip = 20.0f;
constexpr float kTitleGapDip = 12.0f;
constexpr float kLogoSizeDip = 30.0f;
constexpr float kCaptionButtonWidthDip = 46.0f;
constexpr float kCaptionHoverSizeDip = 30.0f;
constexpr float kResizeBorderDip = 5.0f;
constexpr float kContentMarginDip = 24.0f;

// ===== 按钮 / 芯片 / 图标 =====
constexpr float kButtonHeightSmDip = 28.0f;
constexpr float kButtonHeightMdDip = 32.0f;
constexpr float kButtonHeightLgDip = 36.0f;
constexpr float kButtonHeightInlineDip = 24.0f;
constexpr float kChipHeightDip = 28.0f;
constexpr float kChipPaddingXDip = 10.0f;
constexpr float kIconSizeDip = 16.0f;

// ===== 音量弹层：音频与视频共用同一胶囊尺寸、竖直轨宽度与滑块半径 =====
constexpr float kVolumePopupWidthDip = 44.0f;
constexpr float kVolumePopupHeightDip = 120.0f;
constexpr float kVolumePopupGapDip = 8.0f;
constexpr float kVolumePopupInsetDip = 14.0f;
constexpr float kVolumeTrackWidthDip = 3.2f;
constexpr float kVolumeKnobRadiusDip = 4.2f;

// ===== 右侧竖向导航栏：照片编辑与视频编辑共用同一几何骨架 =====
constexpr float kDockWidthDip = 48.0f;
constexpr float kDockButtonSizeDip = 36.0f;
constexpr float kDockButtonGapDip = 4.0f;
constexpr float kDockPaddingDip = 6.0f;
constexpr float kDockRightMarginDip = 8.0f;
constexpr float kDockMinTopDip = 12.0f;

// ===== 视频底栏：单行胶囊，按钮与进度条同行 =====
constexpr float kVideoBarHeightDip = 48.0f;
constexpr float kVideoBarBottomDip = 16.0f;
constexpr float kVideoBarPaddingXDip = 14.0f;
constexpr float kVideoBarRadiusDip = 999.0f;
constexpr float kVideoBarButtonDip = 28.0f;
constexpr float kVideoBarPlayDip = 30.0f;
constexpr float kVideoBarGapDip = 6.0f;
constexpr float kVideoBarTimeWidthDip = 88.0f;
constexpr float kVideoBarProgressWidthDip = 200.0f;
constexpr float kVideoBarEdgeMarginDip = 16.0f;
constexpr float kVideoSpeedChipWidthDip = 38.0f;
constexpr float kVideoBarSpeedPopupWidthDip = 64.0f;
constexpr float kVideoBarSpeedPopupPaddingDip = 6.0f;
constexpr float kVideoBarSpeedOptionHeightDip = 24.0f;
// 倍速弹层自上而下按速度从快到慢排列，数值同时下发给播放核心。
inline constexpr double kVideoSpeedPresets[] = {2.0, 1.5, 1.25, 1.0, 0.75, 0.5};
constexpr int kVideoSpeedPresetCount = 6;

// ===== 音频页 =====
constexpr float kAudioControlBarHeightDip = 52.0f;
constexpr float kAudioControlBarPaddingDip = 6.0f;
constexpr float kAudioCoverMinDip = 200.0f;
constexpr float kAudioCoverMaxDip = 460.0f;
constexpr float kAudioCoverNarrowMinDip = 160.0f;
constexpr float kAudioCoverNarrowMaxDip = 320.0f;
constexpr float kAudioGapDip = 44.0f;
constexpr float kAudioTextMaxWidthDip = 420.0f;
constexpr float kAudioPlayButtonDip = 44.0f;
constexpr float kAudioSideButtonDip = 32.0f;
constexpr float kAudioNarrowWidthDip = 760.0f;
constexpr float kAudioNarrowHeightDip = 520.0f;
constexpr float kQueueWidthDip = 380.0f;
constexpr float kQueueLeftDip = 16.0f;
constexpr float kQueueTopDip = 54.0f;
constexpr float kQueueBottomDip = 16.0f;
constexpr float kQueueRowHeightDip = 44.0f;

// ===== 浮层：Toast / 媒体计数 / 弹层 / 菜单 / 提示 =====
constexpr float kToastHeightDip = 36.0f;
constexpr float kToastPaddingXDip = 20.0f;
constexpr float kToastMinWidthDip = 120.0f;
constexpr float kToastTopGapDip = 12.0f;
constexpr float kToastFullscreenTopDip = 16.0f;
constexpr float kCounterHeightDip = 26.0f;
constexpr float kCounterPaddingXDip = 13.0f;
constexpr float kCounterMinWidthDip = 56.0f;
constexpr float kCounterBottomGapDip = 16.0f;
constexpr float kModalMinWidthDip = 380.0f;
constexpr float kModalMaxWidthDip = 520.0f;
constexpr float kModalPaddingXDip = 24.0f;
constexpr float kModalPaddingTopDip = 22.0f;
constexpr float kModalPaddingBottomDip = 20.0f;
constexpr float kModalButtonHeightDip = 32.0f;
constexpr float kMenuWidthDip = 200.0f;
constexpr float kMenuRowHeightDip = 32.0f;
constexpr float kMenuPaddingDip = 5.0f;
constexpr float kTooltipHeightDip = 26.0f;
constexpr float kTooltipPaddingXDip = 9.0f;
constexpr float kTooltipGapDip = 8.0f;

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

// 返回指针下的自绘按钮；标题栏只包含最小化、最大化、关闭三键。
ChromeButton HitTestChromeButton(const ChromeLayout& layout, float x, float y);

}  // namespace mediapeek
