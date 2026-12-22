#include "presentation/design/media_icons.h"

#include <d2d1helper.h>
#include <wrl/client.h>

#include <algorithm>
#include <utility>

namespace mediapeek::media_icons {
namespace {

using Microsoft::WRL::ComPtr;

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

void StrokeLine(ID2D1DeviceContext* context, D2D1_POINT_2F start, D2D1_POINT_2F end,
                ID2D1Brush* brush, float width) {
    context->DrawLine(start, end, brush, width);
    const float radius = width * 0.5f;
    context->FillEllipse(D2D1::Ellipse(start, radius, radius), brush);
    context->FillEllipse(D2D1::Ellipse(end, radius, radius), brush);
}

void DrawArrowHead(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush, float x, float y, float direction) {
    ComPtr<ID2D1Factory> factory;
    context->GetFactory(&factory);
    ComPtr<ID2D1PathGeometry> geometry;
    ComPtr<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(&geometry)) ||
        FAILED(geometry->Open(&sink))) {
        return;
    }
    sink->BeginFigure(Point(rect, x, y - 2.2f, scale), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(Point(rect, x + 3.0f * direction, y, scale));
    sink->AddLine(Point(rect, x, y + 2.2f, scale));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    context->FillGeometry(geometry.Get(), brush);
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

void DrawRepeat(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                ID2D1Brush* brush, RepeatMode mode, ID2D1PathGeometry* triangleGeometry) {
    const float centerX = CenterX(rect);
    const float centerY = CenterY(rect);
    const D2D1_RECT_F loop =
        D2D1::RectF(centerX - 7.0f * scale, centerY - 5.2f * scale,
                    centerX + 7.0f * scale, centerY + 5.2f * scale);
    context->DrawRoundedRectangle(D2D1::RoundedRect(loop, 4.2f * scale, 4.2f * scale), brush,
                                  1.4f * scale);
    DrawTriangle(context, centerX + 4.6f * scale, centerY - 5.2f * scale, 5.2f * scale,
                 6.4f * scale, false, brush, triangleGeometry);
    DrawTriangle(context, centerX - 4.6f * scale, centerY + 5.2f * scale, 5.2f * scale,
                 6.4f * scale, true, brush, triangleGeometry);
    if (mode == RepeatMode::Off) {
        // 关闭态与视频播放条一致，在循环图形上加斜线区分。
        context->DrawLine(D2D1::Point2F(centerX - 7.2f * scale, centerY - 7.2f * scale),
                          D2D1::Point2F(centerX + 7.2f * scale, centerY + 7.2f * scale), brush,
                          1.5f * scale);
    } else if (mode == RepeatMode::One) {
        FillRoundedBar(context, rect, scale, brush, 0.0f, 0.0f, 1.8f, 6.0f);
    }
}

void DrawShuffle(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                 ID2D1Brush* brush, bool active) {
    const float width = (active ? 1.8f : 1.1f) * scale;
    StrokeLine(context, Point(rect, -7.0f, -4.5f, scale), Point(rect, 5.0f, 4.5f, scale),
               brush, width);
    StrokeLine(context, Point(rect, -7.0f, 4.5f, scale), Point(rect, 5.0f, -4.5f, scale),
               brush, width);
    if (active) {
        StrokeLine(context, Point(rect, -1.0f, 0.0f, scale), Point(rect, 5.5f, 4.5f, scale),
                   brush, width);
    }
    DrawArrowHead(context, rect, scale, brush, 6.2f, 4.5f, 1.0f);
    DrawArrowHead(context, rect, scale, brush, 6.2f, -4.5f, 1.0f);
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

}  // namespace mediapeek::media_icons
