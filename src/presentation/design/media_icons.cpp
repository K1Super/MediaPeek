#include "presentation/design/media_icons.h"

#include <d2d1helper.h>
#include <wrl/client.h>

#include <algorithm>
#include <utility>

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

float CubicBezierComponent(float t, float control1, float control2) {
    const float inverse = 1.0f - t;
    return 3.0f * inverse * inverse * t * control1 +
           3.0f * inverse * t * t * control2 + t * t * t;
}

// 以二分求值三次贝塞尔缓动，输入输出均为 0..1。
float CubicBezier(float x, float x1, float y1, float x2, float y2) {
    if (x <= 0.0f) {
        return 0.0f;
    }
    if (x >= 1.0f) {
        return 1.0f;
    }
    float low = 0.0f;
    float high = 1.0f;
    float t = x;
    for (int iteration = 0; iteration < 14; ++iteration) {
        t = (low + high) * 0.5f;
        if (CubicBezierComponent(t, x1, x2) < x) {
            low = t;
        } else {
            high = t;
        }
    }
    return CubicBezierComponent(t, y1, y2);
}

}  // namespace

namespace media_icons {
namespace {

float CenterX(const D2D1_RECT_F& rect) { return (rect.left + rect.right) * 0.5f; }
float CenterY(const D2D1_RECT_F& rect) { return (rect.top + rect.bottom) * 0.5f; }

D2D1_POINT_2F Point(const D2D1_RECT_F& rect, float x, float y, float scale) {
    return D2D1::Point2F(CenterX(rect) + x * scale, CenterY(rect) + y * scale);
}

void DrawTriangle(ID2D1DeviceContext* context, float centerX, float centerY, float width,
                  float height, bool pointLeft, ID2D1Brush* brush,
                  ID2D1PathGeometry* cachedGeometry) {
    if (context == nullptr || brush == nullptr) {
        return;
    }
    ComPtr<ID2D1PathGeometry> ownedGeometry;
    ID2D1PathGeometry* geometry = cachedGeometry;
    if (geometry == nullptr) {
        ComPtr<ID2D1Factory> factory;
        context->GetFactory(&factory);
        if (!factory || FAILED(factory->CreatePathGeometry(&ownedGeometry))) {
            return;
        }
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(ownedGeometry->Open(&sink))) {
            return;
        }
        sink->BeginFigure(D2D1::Point2F(0.0f, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(0.82f, 0.5f));
        sink->AddLine(D2D1::Point2F(0.0f, 1.0f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        geometry = ownedGeometry.Get();
    }
    const float span = width * 0.82f;
    const float offsetX = pointLeft ? span * 0.5f : -span * 0.5f;
    const D2D1_MATRIX_3X2_F transform =
        D2D1::Matrix3x2F::Scale(pointLeft ? -width : width, height) *
        D2D1::Matrix3x2F::Translation(centerX + offsetX, centerY - height * 0.5f);
    context->SetTransform(transform);
    context->FillGeometry(geometry, brush);
    context->SetTransform(D2D1::Matrix3x2F::Identity());
}

void FillRoundedBar(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                    ID2D1Brush* brush, float centerX, float centerY, float width,
                    float height) {
    const D2D1_RECT_F bar = D2D1::RectF(
        CenterX(rect) + (centerX - width * 0.5f) * scale,
        CenterY(rect) + (centerY - height * 0.5f) * scale,
        CenterX(rect) + (centerX + width * 0.5f) * scale,
        CenterY(rect) + (centerY + height * 0.5f) * scale);
    const float radius = std::min(width, height) * 0.5f * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(bar, radius, radius), brush);
}

}  // namespace

void DrawPlay(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
              ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry) {
    DrawTriangle(context, CenterX(rect), CenterY(rect), 15.0f * scale, 17.0f * scale, false,
                 brush, triangleGeometry);
}

void DrawPause(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
               ID2D1Brush* brush) {
    const float centerX = CenterX(rect);
    const float centerY = CenterY(rect);
    const float barWidth = 4.4f * scale;
    const float barHeight = 16.0f * scale;
    const float gap = 5.2f * scale;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(centerX - gap * 0.5f - barWidth, centerY - barHeight * 0.5f,
                        centerX - gap * 0.5f, centerY + barHeight * 0.5f),
            1.6f * scale, 1.6f * scale),
        brush);
    context->FillRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(centerX + gap * 0.5f, centerY - barHeight * 0.5f,
                        centerX + gap * 0.5f + barWidth, centerY + barHeight * 0.5f),
            1.6f * scale, 1.6f * scale),
        brush);
}

void DrawPrevious(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                  ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry) {
    const float centerX = CenterX(rect);
    const float centerY = CenterY(rect);
    context->FillRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(centerX - 7.0f * scale, centerY - 6.5f * scale,
                        centerX - 4.8f * scale, centerY + 6.5f * scale),
            1.0f * scale, 1.0f * scale),
        brush);
    DrawTriangle(context, centerX + 1.6f * scale, centerY, 12.0f * scale, 14.0f * scale, true,
                 brush, triangleGeometry);
}

void DrawNext(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
              ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry) {
    const float centerX = CenterX(rect);
    const float centerY = CenterY(rect);
    DrawTriangle(context, centerX - 1.6f * scale, centerY, 12.0f * scale, 14.0f * scale, false,
                 brush, triangleGeometry);
    context->FillRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(centerX + 4.8f * scale, centerY - 6.5f * scale,
                        centerX + 7.0f * scale, centerY + 6.5f * scale),
            1.0f * scale, 1.0f * scale),
        brush);
}

void DrawRewind(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry) {
    const float centerX = CenterX(rect);
    const float centerY = CenterY(rect);
    DrawTriangle(context, centerX - 2.8f * scale, centerY, 9.0f * scale, 11.0f * scale, true,
                 brush, triangleGeometry);
    DrawTriangle(context, centerX + 4.2f * scale, centerY, 9.0f * scale, 11.0f * scale, true,
                 brush, triangleGeometry);
}

void DrawForward(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                 ID2D1Brush* brush, ID2D1PathGeometry* triangleGeometry) {
    const float centerX = CenterX(rect);
    const float centerY = CenterY(rect);
    DrawTriangle(context, centerX - 4.2f * scale, centerY, 9.0f * scale, 11.0f * scale, false,
                 brush, triangleGeometry);
    DrawTriangle(context, centerX + 2.8f * scale, centerY, 9.0f * scale, 11.0f * scale, false,
                 brush, triangleGeometry);
}

void DrawPlayModeGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                       ID2D1Brush* brush, PlayModeGlyph mode, float animationProgress) {
    if (context == nullptr || brush == nullptr) {
        return;
    }
    float glyphScale = 1.0f;
    float rotation = 0.0f;
    float offsetY = 0.0f;
    float opacity = 1.0f;
    const float progress = std::clamp(animationProgress, 0.0f, 1.0f);
    if (progress < 1.0f) {
        // 播放模式切换的 420ms 弹跳曲线：0% 收缩微倾 -> 65% 过冲 -> 100% 落位。
        const auto ease = [](float value) {
            return CubicBezier(value, 0.16f, 1.0f, 0.3f, 1.0f);
        };
        if (progress <= 0.65f) {
            const float u = ease(progress / 0.65f);
            glyphScale = 0.84f + (1.10f - 0.84f) * u;
            rotation = -18.0f + (4.0f - (-18.0f)) * u;
            offsetY = 3.0f + (-1.0f - 3.0f) * u;
            opacity = 0.4f + (1.0f - 0.4f) * u;
        } else {
            const float u = ease((progress - 0.65f) / 0.35f);
            glyphScale = 1.10f + (1.0f - 1.10f) * u;
            rotation = 4.0f + (0.0f - 4.0f) * u;
            offsetY = -1.0f + (0.0f - (-1.0f)) * u;
        }
    }
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    context->GetFactory(&factory);
    if (!factory) {
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry;
    if (FAILED(factory->CreatePathGeometry(&geometry))) {
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geometry->Open(&sink))) {
        return;
    }
    const auto begin = [&sink](float x, float y) {
        sink->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_HOLLOW);
    };
    const auto line = [&sink](float x, float y) {
        sink->AddLine(D2D1::Point2F(x, y));
    };
    const auto end = [&sink] { sink->EndFigure(D2D1_FIGURE_END_OPEN); };
    const auto arc = [&sink](float x, float y) {
        D2D1_ARC_SEGMENT segment{};
        segment.point = D2D1::Point2F(x, y);
        segment.size = D2D1::SizeF(4.0f, 4.0f);
        segment.rotationAngle = 0.0f;
        segment.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
        segment.arcSize = D2D1_ARC_SIZE_SMALL;
        sink->AddArc(segment);
    };
    if (mode == PlayModeGlyph::Shuffle) {
        begin(16.0f, 3.0f);
        line(21.0f, 3.0f);
        line(21.0f, 8.0f);
        end();
        begin(4.0f, 20.0f);
        line(21.0f, 3.0f);
        end();
        begin(21.0f, 16.0f);
        line(21.0f, 21.0f);
        line(16.0f, 21.0f);
        end();
        begin(15.0f, 15.0f);
        line(21.0f, 21.0f);
        end();
        begin(4.0f, 4.0f);
        line(9.0f, 9.0f);
        end();
    } else {
        begin(3.0f, 11.0f);
        line(3.0f, 9.0f);
        arc(7.0f, 5.0f);
        line(21.0f, 5.0f);
        end();
        begin(17.0f, 2.0f);
        line(21.0f, 6.0f);
        line(17.0f, 10.0f);
        end();
        begin(21.0f, 13.0f);
        line(21.0f, 15.0f);
        arc(17.0f, 19.0f);
        line(3.0f, 19.0f);
        end();
        begin(7.0f, 22.0f);
        line(3.0f, 18.0f);
        line(7.0f, 14.0f);
        end();
        if (mode == PlayModeGlyph::Single) {
            // 数字 1 由竖干与左上斜旗构成并整体居中，对称折角会被读成上箭头。
            begin(12.5f, 9.4f);
            line(12.5f, 14.6f);
            end();
            begin(10.75f, 10.95f);
            line(12.5f, 9.4f);
            end();
        } else if (mode == PlayModeGlyph::LoopOff) {
            // 关闭循环：斜线止于循环外框内，避免端点与外框折角粘连。
            begin(5.4f, 5.4f);
            line(18.6f, 18.6f);
            end();
        }
    }
    sink->Close();
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> strokeStyle;
    if (FAILED(factory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                        D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
            nullptr, 0, &strokeStyle)) ||
        !strokeStyle) {
        return;
    }
    const float unit = 19.0f * scale * glyphScale / 24.0f;
    const D2D1_MATRIX_3X2_F transform =
        D2D1::Matrix3x2F::Translation(-12.0f, -12.0f) *
        D2D1::Matrix3x2F::Scale(unit, unit) *
        D2D1::Matrix3x2F::Rotation(rotation) *
        D2D1::Matrix3x2F::Translation(CenterX(rect),
                                      CenterY(rect) + offsetY * scale);
    context->SetTransform(transform);
    const float previousOpacity = brush->GetOpacity();
    brush->SetOpacity(previousOpacity * opacity);
    context->DrawGeometry(geometry.Get(), brush, 2.0f, strokeStyle.Get());
    brush->SetOpacity(previousOpacity);
    context->SetTransform(D2D1::Matrix3x2F::Identity());
}

void DrawQueue(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
               ID2D1Brush* brush) {
    for (int row = 0; row < 3; ++row) {
        const float y = -5.0f + static_cast<float>(row) * 5.0f;
        context->FillEllipse(
            D2D1::Ellipse(Point(rect, -6.2f, y, scale), 1.2f * scale, 1.2f * scale), brush);
        FillRoundedBar(context, rect, scale, brush, 0.8f, y, 12.0f, 2.0f);
    }
}

}  // namespace media_icons
}  // namespace mediapeek
