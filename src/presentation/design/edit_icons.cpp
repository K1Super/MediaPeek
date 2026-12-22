#include "presentation/design/edit_icons.h"

#include <d2d1helper.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwchar>

#include "presentation/design/edit_icon_paths.h"
#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace edit_icons {
namespace {

using Microsoft::WRL::ComPtr;

// 圆头线段：D2D 直线没有圆头端点，用端部小圆补齐，获得统一的精致线帽。
void StrokeLine(ID2D1DeviceContext* context, D2D1_POINT_2F start, D2D1_POINT_2F end,
                ID2D1Brush* brush, float width) {
    context->DrawLine(start, end, brush, width);
    const float radius = width * 0.5f;
    context->FillEllipse(D2D1::Ellipse(start, radius, radius), brush);
    context->FillEllipse(D2D1::Ellipse(end, radius, radius), brush);
}

// 以图标矩形中心为原点的局部坐标，单位与 DIP 一致。
D2D1_POINT_2F IconPoint(const D2D1_RECT_F& rect, float x, float y, float scale) {
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    return D2D1::Point2F(cx + x * scale, cy + y * scale);
}

// 设计稿图标按包围盒等比缩放进 16 DIP 方形区域，统一用非零环绕规则填充以保留镂空。
void FillIconGeometry(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                      ID2D1Brush* brush, const IconPathData& path) {
    if (path.commands == nullptr || path.count == 0 || path.width <= 0.0f ||
        path.height <= 0.0f) {
        return;
    }
    ComPtr<ID2D1Factory> factory;
    context->GetFactory(&factory);
    ComPtr<ID2D1PathGeometry> geometry;
    ComPtr<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(&geometry)) ||
        FAILED(geometry->Open(&sink))) {
        return;
    }
    const float box = 16.0f * scale;
    const float ratio = std::min(box / path.width, box / path.height);
    const float left = (rect.left + rect.right - path.width * ratio) * 0.5f;
    const float top = (rect.top + rect.bottom - path.height * ratio) * 0.5f;
    const auto point = [&](float x, float y) {
        return D2D1::Point2F(left + x * ratio, top + y * ratio);
    };

    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    bool figureOpen = false;
    for (std::size_t index = 0; index < path.count; ++index) {
        const IconPathCommand& command = path.commands[index];
        switch (command.op) {
            case IconPathOp::Move:
                if (figureOpen) {
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                }
                sink->BeginFigure(point(command.x, command.y),
                                  D2D1_FIGURE_BEGIN_FILLED);
                figureOpen = true;
                break;
            case IconPathOp::Line:
                if (figureOpen) {
                    sink->AddLine(point(command.x, command.y));
                }
                break;
            case IconPathOp::Curve:
                if (figureOpen) {
                    sink->AddBezier(D2D1::BezierSegment(
                        point(command.c1x, command.c1y), point(command.c2x, command.c2y),
                        point(command.x, command.y)));
                }
                break;
            case IconPathOp::Close:
                if (figureOpen) {
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    figureOpen = false;
                }
                break;
        }
    }
    if (figureOpen) {
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    sink->Close();
    context->FillGeometry(geometry.Get(), brush);
}

}  // namespace

void DrawSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                 ID2D1Brush* fill, ID2D1Brush* border) {
    const float radius = kPanelRadiusDip * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), fill);
    context->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), border, 1.0f);
}

void DrawHoverFill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush, bool visible) {
    if (!visible) {
        return;
    }
    const float radius = kControlRadiusDip * scale;
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush);
}

void DrawRotateGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush, RotateGlyphKind kind) {
    switch (kind) {
        case RotateGlyphKind::CounterClockwise:
            FillIconGeometry(context, rect, scale, brush, kRotateCcwIcon);
            break;
        case RotateGlyphKind::Clockwise:
            FillIconGeometry(context, rect, scale, brush, kRotateCwIcon);
            break;
        default:
            FillIconGeometry(context, rect, scale, brush, kRotateFreeIcon);
            break;
    }
}

void DrawFlipGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush, bool vertical) {
    FillIconGeometry(context, rect, scale, brush,
                     vertical ? kFlipVerticalIcon : kFlipHorizontalIcon);
}

void DrawCropGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush) {
    const float stroke = 1.35f * scale;
    // 取景框两角向外伸展，斜向裁切刃连接右上与左下，与提供的裁剪图标一致。
    StrokeLine(context, IconPoint(rect, -8.0f, -5.8f, scale),
               IconPoint(rect, 2.4f, -5.8f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, -5.8f, -8.0f, scale),
               IconPoint(rect, -5.8f, 5.8f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, -5.8f, 5.8f, scale),
               IconPoint(rect, 8.0f, 5.8f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, 5.8f, -2.4f, scale),
               IconPoint(rect, 5.8f, 8.0f, scale), brush, stroke);
    context->DrawLine(IconPoint(rect, -4.95f, 4.95f, scale),
                      IconPoint(rect, 6.65f, -7.15f, scale), brush, stroke);
}

// 调整时长：两端裁剪把手 + 双向箭头，表达在视频首尾之间调整范围。
void DrawTrimGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush) {
    const float stroke = 1.35f * scale;
    StrokeLine(context, IconPoint(rect, -6.4f, -5.4f, scale),
               IconPoint(rect, -6.4f, 5.4f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, 6.4f, -5.4f, scale),
               IconPoint(rect, 6.4f, 5.4f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, -3.4f, 0.0f, scale),
               IconPoint(rect, 3.4f, 0.0f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, -3.4f, 0.0f, scale),
               IconPoint(rect, -1.6f, -1.45f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, -3.4f, 0.0f, scale),
               IconPoint(rect, -1.6f, 1.45f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, 3.4f, 0.0f, scale),
               IconPoint(rect, 1.6f, -1.45f, scale), brush, stroke);
    StrokeLine(context, IconPoint(rect, 3.4f, 0.0f, scale),
               IconPoint(rect, 1.6f, 1.45f, scale), brush, stroke);
}

void DrawResetGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                    ID2D1Brush* brush) {
    FillIconGeometry(context, rect, scale, brush, kResetIcon);
}

void DrawSaveGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                   ID2D1Brush* brush) {
    FillIconGeometry(context, rect, scale, brush, kSaveIcon);
}

void DrawSaveAsGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush) {
    FillIconGeometry(context, rect, scale, brush, kSaveAsIcon);
}

void DrawDeleteGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush) {
    FillIconGeometry(context, rect, scale, brush, kDeleteIcon);
}

void DrawVolumeGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                     ID2D1Brush* brush, bool muted) {
    FillIconGeometry(context, rect, scale, brush, muted ? kVolumeOffIcon : kVolumeOnIcon);
}

void DrawCloseGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float scale,
                    ID2D1Brush* brush) {
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float stroke = 1.9f * scale;
    StrokeLine(context, D2D1::Point2F(cx - 6.0f * scale, cy - 6.0f * scale),
               D2D1::Point2F(cx + 6.0f * scale, cy + 6.0f * scale), brush, stroke);
    StrokeLine(context, D2D1::Point2F(cx + 6.0f * scale, cy - 6.0f * scale),
               D2D1::Point2F(cx - 6.0f * scale, cy + 6.0f * scale), brush, stroke);
}

const wchar_t* ToolbarLabel(int index) {
    const wchar_t* labels[5] = {L"裁剪", L"重置", L"保存", L"另存为", L"删除"};
    return index >= 0 && index < 5 ? labels[index] : L"";
}

const wchar_t* CropToolLabel(int index) {
    const wchar_t* labels[5] = {L"左转 90°", L"自由旋转", L"右转 90°",
                                L"水平翻转", L"垂直翻转"};
    return index >= 0 && index < 5 ? labels[index] : L"";
}

int ActionToIndex(EditAction action) {
    switch (action) {
        case EditAction::ToggleCrop:
            return 0;
        case EditAction::Reset:
            return 1;
        case EditAction::Save:
            return 2;
        case EditAction::SaveAs:
            return 3;
        case EditAction::Delete:
            return 4;
        default:
            return -1;
    }
}

void DrawTooltip(ID2D1DeviceContext* context, const D2D1_RECT_F& content,
                 const D2D1_RECT_F& anchor, const wchar_t* text, float scale,
                 ID2D1Brush* surface, ID2D1Brush* border, ID2D1Brush* textBrush,
                 IDWriteTextFormat* format, TooltipPlacement placement) {
    if (text == nullptr || *text == L'\0' || format == nullptr) {
        return;
    }
    const float width = (static_cast<float>(wcslen(text)) * 12.5f + 18.0f) * scale;
    const float height = 26.0f * scale;
    float left = 0.0f;
    float top = 0.0f;
    if (placement == TooltipPlacement::Above) {
        // 底栏按钮上方：水平居中于按钮，纵向浮在控件区域上沿之外。
        left = (anchor.left + anchor.right) * 0.5f - width * 0.5f;
        left = std::clamp(left, content.left + 8.0f * scale,
                          std::max(content.left + 8.0f * scale,
                                   content.right - width - 8.0f * scale));
        top = std::max(content.top + 8.0f * scale,
                       anchor.top - height - 8.0f * scale);
    } else {
        left = anchor.left - 8.0f * scale - width;
        left = std::max(content.left + 8.0f * scale, left);
        top = (anchor.top + anchor.bottom) * 0.5f - height * 0.5f;
        top = std::clamp(top, content.top + 8.0f * scale,
                         std::max(content.top + 8.0f * scale,
                                  content.bottom - height - 8.0f * scale));
    }
    const D2D1_RECT_F rect = D2D1::RectF(left, top, left + width, top + height);
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, 7.0f * scale, 7.0f * scale),
                                  surface);
    context->DrawRoundedRectangle(D2D1::RoundedRect(rect, 7.0f * scale, 7.0f * scale),
                                  border, 1.0f);
    const D2D1_RECT_F textRect = D2D1::RectF(rect.left + 9.0f * scale, rect.top,
                                             rect.right - 9.0f * scale, rect.bottom);
    context->DrawText(text, static_cast<UINT32>(wcslen(text)), format, textRect, textBrush,
                      D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

}  // namespace edit_icons
}  // namespace mediapeek
