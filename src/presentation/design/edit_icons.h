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
