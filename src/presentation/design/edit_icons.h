#pragma once

#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>

#include "presentation/design/edit_overlay_layout.h"

namespace mediapeek {
namespace edit_icons {

void DrawSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                 ID2D1Brush* fill, ID2D1Brush* border);
void DrawHoverFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush, bool visible);
// 音量弹层展开/收起动效时长（毫秒），绘制端对线性进度统一求缓出曲线。
constexpr float kVolumePopupOpenMs = 180.0f;
constexpr float kVolumePopupCloseMs = 140.0f;
// 音量弹层：浮层胶囊与竖直音量轨，底端为 0、顶端为 1；appear 0..1 控制自底部锚点展开，
// emphasis 0..1 控制悬停/拖拽时轨道与滑块的加粗反馈。音频与视频共用同一套样式与动效。
void DrawVolumePopup(ID2D1DeviceContext* context, const D2D1_RECT_F& popup,
                     const D2D1_RECT_F& track, float ratio, float scale,
                     ID2D1Brush* surface, ID2D1Brush* border, ID2D1Brush* trackBrush,
                     ID2D1Brush* ink, float appear = 1.0f, float emphasis = 0.0f);

enum class RotateGlyphKind { CounterClockwise, Clockwise, Free };

void DrawRotateGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush, RotateGlyphKind kind);
void DrawFlipGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush, bool vertical);
void DrawCropGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush);
void DrawTrimGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush);
void DrawResetGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                    ID2D1Brush* brush);
void DrawSaveGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush);
void DrawSaveAsGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush);
void DrawDeleteGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush);
void DrawVolumeGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush, bool muted);
void DrawCloseGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                    ID2D1Brush* brush);

const wchar_t* ToolbarLabel(int index);
const wchar_t* CropToolLabel(int index);
int ActionToIndex(EditAction action);
enum class TooltipPlacement { Leading, Above };
void DrawTooltip(ID2D1DeviceContext* context, const D2D1_RECT_F& content,
                 const D2D1_RECT_F& anchor, const wchar_t* text, float scale,
                 ID2D1Brush* surface, ID2D1Brush* border, ID2D1Brush* textBrush,
                 IDWriteTextFormat* format,
                 TooltipPlacement placement = TooltipPlacement::Leading);

}  // namespace edit_icons
}  // namespace mediapeek
