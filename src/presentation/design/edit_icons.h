#pragma once

#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>

#include "presentation/design/edit_overlay_layout.h"

namespace mediapeek {
namespace edit_icons {

void DrawHoverFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush, bool visible);
// 音量弹层展开/收起动效时长（毫秒），绘制端对线性进度统一求缓出曲线。
constexpr float kVolumePopupOpenMs = 180.0f;
constexpr float kVolumePopupCloseMs = 140.0f;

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

}  // namespace edit_icons
}  // namespace mediapeek
