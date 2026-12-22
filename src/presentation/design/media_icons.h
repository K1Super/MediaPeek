#pragma once

#include <d2d1_1.h>

namespace mediapeek::media_icons {

// 播放模式图标：音频三态使用 Loop/Shuffle/Single，视频循环开关使用 Loop/LoopOff。
enum class PlayModeGlyph {
    Loop,
    LoopOff,
    Shuffle,
    Single,
};

// 播放模式切换弹跳总时长（毫秒），与 DrawPlayModeGlyph 进度曲线配套。
constexpr float kPlayModeGlyphAnimMs = 420.0f;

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
// 播放模式与循环开关图标：24 单位描边几何，按 19 DIP 映射；progress < 1 时切换弹跳。
void DrawPlayModeGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                       ID2D1Brush* brush, PlayModeGlyph mode,
                       float animationProgress = 1.0f);
void DrawQueue(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
               ID2D1Brush* brush);

}  // namespace mediapeek::media_icons
