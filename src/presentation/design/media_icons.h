#pragma once

#include <d2d1_1.h>

namespace mediapeek::media_icons {

enum class RepeatMode {
    Off,
    All,
    One,
};

// 共用同一套单色路径几何。
void DrawPlay(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
              ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry = nullptr);
void DrawPause(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
               ID2D1Brush* brush);
void DrawPrevious(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                  ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry = nullptr);
void DrawNext(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
              ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry = nullptr);
void DrawRewind(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry = nullptr);
void DrawForward(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                 ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry = nullptr);
void DrawRepeat(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                ID2D1Brush* brush, RepeatMode mode,
                ID2D1PathGeometry* triangleGeometry = nullptr);
void DrawShuffle(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                 ID2D1Brush* brush, bool active);
void DrawQueue(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
               ID2D1Brush* brush);

}  // namespace mediapeek::media_icons
