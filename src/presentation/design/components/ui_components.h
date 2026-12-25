#pragma once

#include <d2d1_1.h>
#include <dwrite.h>

#include "presentation/design/ui_theme.h"

namespace mediapeek::ui {

// 玻璃容器：全站唯一玻璃样式（0x1A1A1C 46% 填充 + 白 8% 1px 描边），与视频底栏同款。
// 传入常驻画刷可避免热路径逐帧创建临时画刷，样式与透明度仍由本函数统一计算。
void DrawGlassPanel(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
                    float dpiScale, float opacity = 1.0f,
                    ID2D1SolidColorBrush* fillBrush = nullptr,
                    ID2D1SolidColorBrush* borderBrush = nullptr);

// 实体表面按钮 / 芯片底：纯色填充与可选 1px 描边，无阴影、无渐变。
void DrawButtonSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
                       uint32_t fill, float fillAlpha, bool border, uint32_t borderColor,
                       float borderAlpha, float dpiScale, float opacity = 1.0f);

// 进度条与滑条：轨道、填充与圆点共用同一几何；暗场玻璃内使用白色透明轨道与白色填充。
void DrawProgressBar(ID2D1DeviceContext* context, const D2D1_RECT_F& track, float ratio,
                     float dpiScale, bool active);

// 亮场实体表面的悬停 / 按下底（图标按钮、菜单项、列表行）。
void DrawHoverFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
                   uint32_t color, float alpha);

// 暗场玻璃容器内的按钮悬停 / 按下底。
void DrawDarkGlassButtonFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
                             float radius, bool pressed);

enum class TooltipPlacement { Leading, Above };

// 悬浮提示气泡：容器统一走 DrawGlassPanel（视频同款暗场玻璃），文字白 92%。
void DrawTooltip(ID2D1DeviceContext* context, const D2D1_RECT_F& content,
                 const D2D1_RECT_F& anchor, const wchar_t* text, float scale,
                 IDWriteTextFormat* format, TooltipPlacement placement = TooltipPlacement::Leading);

// 竖直音量弹层：容器统一走 DrawGlassPanel，内部轨道白 14%、滑块白 90%；音频与视频共用。
void DrawVolumePopup(ID2D1DeviceContext* context, const D2D1_RECT_F& popup,
                     const D2D1_RECT_F& track, float ratio, float scale, float appear = 1.0f,
                     float emphasis = 0.0f);

}  // namespace mediapeek::ui
