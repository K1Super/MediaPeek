#include "presentation/render/ui_background.h"

#include <d2d1_1helper.h>
#include <d2d1helper.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

constexpr float kPi = 3.14159265358979323846f;

// 点阵图块采用 2 倍超采样：48×48 像素对应 24×24 DIP，圆点经抗锯齿绘制后由画刷缩放 0.5 还原尺寸。
constexpr int kDotTilePixels = 48;
constexpr float kDotTileScale = 0.5f;
constexpr float kDotRadiusPixels = 2.0f;  // 1.0 DIP 半径，即 2 DIP 直径

ComPtr<ID2D1BitmapBrush> MakeTiledBrush(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap) {
    ComPtr<ID2D1BitmapBrush> brush;
    if (context == nullptr || bitmap == nullptr) {
        return brush;
    }
    const D2D1_BITMAP_BRUSH_PROPERTIES properties = D2D1::BitmapBrushProperties(
        D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    context->CreateBitmapBrush(bitmap, &properties, nullptr, &brush);
    return brush;
}

ComPtr<ID2D1SolidColorBrush> MakeBrush(ID2D1DeviceContext* context, uint32_t color,
                                       float alpha = 1.0f) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (context != nullptr) {
        context->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush);
    }
    return brush;
}

ComPtr<ID2D1Bitmap> CreateDotTile(ID2D1DeviceContext* context) {
    ComPtr<ID2D1Bitmap> bitmap;
    if (context == nullptr) {
        return bitmap;
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(kDotTilePixels) * kDotTilePixels * 4, 0);
    constexpr float kCenter = static_cast<float>(kDotTilePixels) * 0.5f;
    const float peakAlpha = 0.13f * 255.0f;
    for (int y = 0; y < kDotTilePixels; ++y) {
        for (int x = 0; x < kDotTilePixels; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - kCenter;
            const float dy = static_cast<float>(y) + 0.5f - kCenter;
            const float coverage = std::clamp(kDotRadiusPixels + 0.5f - std::sqrt(dx * dx + dy * dy),
                                              0.0f, 1.0f);
            if (coverage <= 0.0f) {
                continue;
            }
            // 预乘 alpha：黑色圆点的颜色通道为 0，仅写 alpha。
            const size_t offset = (static_cast<size_t>(y) * kDotTilePixels + x) * 4;
            pixels[offset + 3] = static_cast<uint8_t>(std::lround(peakAlpha * coverage));
        }
    }
    const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
        96.0f);
    context->CreateBitmap(D2D1::SizeU(kDotTilePixels, kDotTilePixels), pixels.data(),
                          kDotTilePixels * 4, properties, &bitmap);
    return bitmap;
}

void DrawRoundLine(ID2D1DeviceContext* context, D2D1_POINT_2F start, D2D1_POINT_2F end,
                   ID2D1Brush* brush, float width) {
    if (context == nullptr || brush == nullptr) {
        return;
    }
    context->DrawLine(start, end, brush, width);
    const float radius = width * 0.5f;
    context->FillEllipse(D2D1::Ellipse(start, radius, radius), brush);
    context->FillEllipse(D2D1::Ellipse(end, radius, radius), brush);
}

}  // namespace

bool UiBackground::Initialize(ID2D1DeviceContext* context) {
    Shutdown();
    if (context == nullptr) {
        return false;
    }
    if (!CreateDotTileBrush(context) || !CreateBrushes(context)) {
        Shutdown();
        return false;
    }
    return Ready();
}

void UiBackground::Shutdown() {
    dotGrid_.Reset();
    white_.Reset();
    dark_.Reset();
    audioDisc_.Reset();
    audioGroove_.Reset();
    audioGrooveStrong_.Reset();
    audioLabel_.Reset();
    audioLabelRing_.Reset();
    audioTonearm_.Reset();
    audioSheen_.Reset();
}

bool UiBackground::Ready() const {
    return dotGrid_ && white_ && dark_ && audioDisc_ && audioGroove_ && audioGrooveStrong_ &&
           audioLabel_ && audioLabelRing_ && audioTonearm_ && audioSheen_;
}

bool UiBackground::CreateDotTileBrush(ID2D1DeviceContext* context) {
    const ComPtr<ID2D1Bitmap> dots = CreateDotTile(context);
    dotGrid_ = MakeTiledBrush(context, dots.Get());
    return dotGrid_ != nullptr;
}

bool UiBackground::CreateBrushes(ID2D1DeviceContext* context) {
    white_ = MakeBrush(context, kCanvasColor);
    dark_ = MakeBrush(context, kDarkCanvasColor);
    audioDisc_ = MakeBrush(context, kAudioBgDiscColor);
    audioGroove_ = MakeBrush(context, kAudioBgGrooveColor);
    audioGrooveStrong_ = MakeBrush(context, kAudioBgGrooveStrongColor);
    audioLabel_ = MakeBrush(context, kAudioBgLabelColor);
    audioLabelRing_ = MakeBrush(context, kAudioBgLabelRingColor);
    audioTonearm_ = MakeBrush(context, kAudioBgTonearmColor);
    if (!white_ || !dark_ || !audioDisc_ || !audioGroove_ || !audioGrooveStrong_ ||
        !audioLabel_ || !audioLabelRing_ || !audioTonearm_) {
        return false;
    }
    // 唱片表面的斜向光泽：暗部压深与两道高光带共用一条线性渐变，不产生径向光场。
    const D2D1_GRADIENT_STOP stops[] = {
        {0.00f, D2D1::ColorF(0x000000, 0.05f)},
        {0.30f, D2D1::ColorF(0x000000, 0.00f)},
        {0.46f, D2D1::ColorF(0xFFFFFF, 0.72f)},
        {0.58f, D2D1::ColorF(0xFFFFFF, 0.00f)},
        {0.74f, D2D1::ColorF(0xFFFFFF, 0.38f)},
        {0.86f, D2D1::ColorF(0xFFFFFF, 0.00f)},
        {1.00f, D2D1::ColorF(0x000000, 0.04f)},
    };
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(context->CreateGradientStopCollection(stops, ARRAYSIZE(stops), &collection))) {
        return false;
    }
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES properties =
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(1.0f, 1.0f));
    return SUCCEEDED(context->CreateLinearGradientBrush(properties, collection.Get(), &audioSheen_));
}

void UiBackground::DrawAudioBackground(ID2D1DeviceContext* context, float width, float height,
                                       float scale, float top) {
    // 巨幅黑胶唱片：裁切于右下，槽纹、曲目间隔、中心标签与唱臂构成完整唱片质感。
    const float radius = std::min(width, height) * 0.54f;
    const D2D1_POINT_2F center =
        D2D1::Point2F(width * 0.79f, top + (height - top) * 0.52f);
    context->FillEllipse(D2D1::Ellipse(center, radius, radius), audioDisc_.Get());
    context->DrawEllipse(D2D1::Ellipse(center, radius - 1.5f * scale, radius - 1.5f * scale),
                         audioGrooveStrong_.Get(), 2.0f * scale);
    context->DrawEllipse(D2D1::Ellipse(center, radius * 0.955f, radius * 0.955f),
                         audioGroove_.Get(), 1.0f * scale);

    constexpr int kGrooveCount = 40;
    for (int index = 0; index < kGrooveCount; ++index) {
        const float t = static_cast<float>(index) / static_cast<float>(kGrooveCount - 1);
        const float grooveRadius = radius * (0.38f + (0.945f - 0.38f) * t);
        const bool strong = index % 8 == 0;
        context->DrawEllipse(
            D2D1::Ellipse(center, grooveRadius, grooveRadius),
            strong ? audioGrooveStrong_.Get() : audioGroove_.Get(),
            (strong ? 1.4f : 0.8f) * scale);
    }
    // 曲目之间的平滑间隔带：以唱片底色覆盖槽纹，形成真实分轨节奏。
    for (const float ratio : {0.52f, 0.68f, 0.84f}) {
        context->DrawEllipse(D2D1::Ellipse(center, radius * ratio, radius * ratio),
                             audioDisc_.Get(), 3.2f * scale);
    }
    if (audioSheen_) {
        audioSheen_->SetStartPoint(
            D2D1::Point2F(center.x - radius * 0.95f, center.y - radius * 0.55f));
        audioSheen_->SetEndPoint(
            D2D1::Point2F(center.x + radius * 0.95f, center.y + radius * 0.55f));
        context->FillEllipse(
            D2D1::Ellipse(center, radius - 2.0f * scale, radius - 2.0f * scale),
            audioSheen_.Get());
    }

    // 中心标签与轴孔。
    context->FillEllipse(D2D1::Ellipse(center, radius * 0.30f, radius * 0.30f),
                         audioLabel_.Get());
    context->DrawEllipse(D2D1::Ellipse(center, radius * 0.30f, radius * 0.30f),
                         audioLabelRing_.Get(), 1.6f * scale);
    context->DrawEllipse(D2D1::Ellipse(center, radius * 0.255f, radius * 0.255f),
                         audioGroove_.Get(), 1.0f * scale);
    context->DrawEllipse(D2D1::Ellipse(center, radius * 0.175f, radius * 0.175f),
                         audioGroove_.Get(), 0.8f * scale);
    const float holeRadius = std::max(3.5f * scale, radius * 0.028f);
    context->FillEllipse(D2D1::Ellipse(center, holeRadius, holeRadius), white_.Get());
    context->DrawEllipse(D2D1::Ellipse(center, holeRadius, holeRadius), audioLabelRing_.Get(),
                         1.2f * scale);

    // 唱臂：自右上角支点伸向唱片槽纹，包含配重、支点与唱头。
    const D2D1_POINT_2F pivot =
        D2D1::Point2F(width - 54.0f * scale, top + 52.0f * scale);
    const float angle = 205.0f * kPi / 180.0f;
    const D2D1_POINT_2F stylus =
        D2D1::Point2F(center.x + radius * 0.63f * std::cos(angle),
                      center.y + radius * 0.63f * std::sin(angle));
    const float dx = stylus.x - pivot.x;
    const float dy = stylus.y - pivot.y;
    const float length = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    const float ux = dx / length;
    const float uy = dy / length;
    const D2D1_POINT_2F counterweight =
        D2D1::Point2F(pivot.x - ux * 34.0f * scale, pivot.y - uy * 34.0f * scale);
    DrawRoundLine(context, pivot, counterweight, audioTonearm_.Get(), 4.0f * scale);
    context->FillEllipse(D2D1::Ellipse(counterweight, 10.0f * scale, 10.0f * scale),
                         audioTonearm_.Get());
    context->DrawEllipse(D2D1::Ellipse(counterweight, 10.0f * scale, 10.0f * scale),
                         audioLabelRing_.Get(), 1.2f * scale);
    DrawRoundLine(context, pivot, stylus, audioTonearm_.Get(), 3.0f * scale);
    const D2D1_POINT_2F headStart =
        D2D1::Point2F(stylus.x - ux * 26.0f * scale, stylus.y - uy * 26.0f * scale);
    DrawRoundLine(context, headStart, stylus, audioTonearm_.Get(), 8.5f * scale);
    context->FillEllipse(D2D1::Ellipse(stylus, 3.2f * scale, 3.2f * scale),
                         audioLabelRing_.Get());
    context->FillEllipse(D2D1::Ellipse(pivot, 14.0f * scale, 14.0f * scale), white_.Get());
    context->DrawEllipse(D2D1::Ellipse(pivot, 14.0f * scale, 14.0f * scale),
                         audioLabelRing_.Get(), 1.4f * scale);
    context->FillEllipse(D2D1::Ellipse(pivot, 5.0f * scale, 5.0f * scale),
                         audioTonearm_.Get());
}

void UiBackground::Draw(ID2D1DeviceContext* context, BackgroundMode mode, float width,
                        float height, float dpiScale, float dotOpacity, float decorationOpacity) {
    if (context == nullptr || width <= 1.0f || height <= 1.0f) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale);
    const bool dark = mode == BackgroundMode::Video;
    const bool edit = mode == BackgroundMode::ImageEdit || mode == BackgroundMode::VideoEdit;
    const float top = kTitleBarHeightDip * scale;
    const float dotAlpha = std::clamp(dotOpacity, 0.0f, 1.0f);
    // 照片与视频不新增背景装饰，保留参数供编辑过渡调用，当前仅音乐模式绘制唱片背景。
    (void)decorationOpacity;

    context->SetTransform(D2D1::Matrix3x2F::Identity());
    // 基底：亮场纯白、视频深空；仅音乐模式叠加静态唱片背景，其余模式保持纯色基底。
    {
        ID2D1Brush* base = dark ? dark_.Get() : white_.Get();
        if (base != nullptr) {
            context->FillRectangle(D2D1::RectF(0.0f, 0.0f, width, height), base);
        }
    }
    if (mode == BackgroundMode::Audio && audioDisc_ && audioGroove_ && audioGrooveStrong_ &&
        audioLabel_ && audioLabelRing_ && audioTonearm_ && white_) {
        DrawAudioBackground(context, width, height, scale, top);
    }
    // 编辑点阵：24 DIP 间距、2 DIP 直径圆点（2 倍超采样图块缩放 0.5），透明度跟随编辑过渡。
    if (edit && dotGrid_ && dotAlpha > 0.001f) {
        dotGrid_->SetTransform(D2D1::Matrix3x2F::Scale(kDotTileScale, kDotTileScale));
        dotGrid_->SetOpacity(dotAlpha);
        context->FillRectangle(D2D1::RectF(0.0f, 0.0f, width, height), dotGrid_.Get());
    }
    context->SetTransform(D2D1::Matrix3x2F::Identity());
}

}  // namespace mediapeek
