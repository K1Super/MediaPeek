#include "render/ui_renderer.h"

#include <d2d1helper.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "app/resource_ids.h"
#include "ui/video_layout.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

ID2D1SolidColorBrush* CreateBrush(ID2D1DeviceContext* context, uint32_t color, float alpha = 1.0f) {
    ID2D1SolidColorBrush* brush = nullptr;
    if (context == nullptr) {
        return nullptr;
    }
    context->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush);
    return brush;
}

}  // namespace

bool UiRenderer::Initialize(ID2D1DeviceContext* context, HINSTANCE instance) {
    if (context == nullptr || instance == nullptr) {
        return false;
    }
    Shutdown();
    context_ = context;
    instance_ = instance;

    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wicFactory_)))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }
    if (!CreateDeviceResources()) {
        Shutdown();
        return false;
    }
    CreateTextFormats();
    if (!titleFormat_ || !brandFormat_ || !statusFormat_) {
        Shutdown();
        return false;
    }
    LoadIcon(IDR_MEDIAPEEK_LOGO, logo_);
    return true;
}

void UiRenderer::Shutdown() {
    logo_.Reset();
    playGeometry_.Reset();
    titleFormat_.Reset();
    brandFormat_.Reset();
    statusFormat_.Reset();
    toastFormat_.Reset();
    ellipsisSign_.Reset();
    barBrush_.Reset();
    hairlineBrush_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    mutedBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    dangerBrush_.Reset();
    closeHoverBrush_.Reset();
    videoBarBrush_.Reset();
    trackBrush_.Reset();
    inkAccentBrush_.Reset();
    borderBrush_.Reset();
    borderInactiveBrush_.Reset();
    toastSurfaceBrush_.Reset();
    toastBorderBrush_.Reset();
    toastTextBrush_.Reset();
    dwriteFactory_.Reset();
    wicFactory_.Reset();
    context_.Reset();
    instance_ = nullptr;
}

void UiRenderer::SetDpiScale(float dpiScale) {
    dpiScale_ = std::max(1.0f, dpiScale);
    CreateTextFormats();
}

bool UiRenderer::CreateDeviceResources() {
    if (!context_) {
        return false;
    }
    barBrush_.Attach(CreateBrush(context_.Get(), 0xFFFFFF));
    hairlineBrush_.Attach(CreateBrush(context_.Get(), 0xE8E8E8));
    textBrush_.Attach(CreateBrush(context_.Get(), 0x1A1A1A));
    secondaryBrush_.Attach(CreateBrush(context_.Get(), 0x6E6E6E));
    mutedBrush_.Attach(CreateBrush(context_.Get(), 0xA6A6A6));
    hoverBrush_.Attach(CreateBrush(context_.Get(), 0xF2F2F2));
    pressedBrush_.Attach(CreateBrush(context_.Get(), 0xE6E6E6));
    dangerBrush_.Attach(CreateBrush(context_.Get(), 0xB3261E));
    closeHoverBrush_.Attach(CreateBrush(context_.Get(), 0xC42B1C));
    videoBarBrush_.Attach(CreateBrush(context_.Get(), 0xFFFFFF));
    trackBrush_.Attach(CreateBrush(context_.Get(), 0xD8D8D8));
    inkAccentBrush_.Attach(CreateBrush(context_.Get(), 0x1A1A1A));
    borderBrush_.Attach(CreateBrush(context_.Get(), 0xD2D2D2));
    borderInactiveBrush_.Attach(CreateBrush(context_.Get(), 0xE4E4E4));
    toastSurfaceBrush_.Attach(CreateBrush(context_.Get(), 0xFFFFFF));
    toastBorderBrush_.Attach(CreateBrush(context_.Get(), 0x000000));
    toastTextBrush_.Attach(CreateBrush(context_.Get(), 0x1A1A1A));

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    context_->GetFactory(&factory);
    if (factory) {
        factory->CreatePathGeometry(&playGeometry_);
        if (playGeometry_) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(playGeometry_->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(0.0f, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(0.82f, 0.5f));
                sink->AddLine(D2D1::Point2F(0.0f, 1.0f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
    }
    return barBrush_ && hairlineBrush_ && textBrush_ && secondaryBrush_ && mutedBrush_ &&
           hoverBrush_ && pressedBrush_ && dangerBrush_ && closeHoverBrush_ &&
           videoBarBrush_ && trackBrush_ && inkAccentBrush_ && borderBrush_ &&
           borderInactiveBrush_ && toastSurfaceBrush_ && toastBorderBrush_ &&
           toastTextBrush_ && playGeometry_;
}

void UiRenderer::CreateTextFormats() {
    titleFormat_.Reset();
    brandFormat_.Reset();
    statusFormat_.Reset();
    toastFormat_.Reset();
    ellipsisSign_.Reset();
    if (!dwriteFactory_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     13.5f * scale, L"zh-CN", &titleFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     14.5f * scale, L"zh-CN", &brandFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &statusFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &toastFormat_);

    const auto configure = [](IDWriteTextFormat* format, DWRITE_TEXT_ALIGNMENT alignment) {
        if (format != nullptr) {
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetTextAlignment(alignment);
        }
    };
    configure(titleFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(brandFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(statusFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(toastFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);

    if (titleFormat_) {
        ComPtr<IDWriteInlineObject> sign;
        if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(titleFormat_.Get(), &sign))) {
            DWRITE_TRIMMING trimming{};
            trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            titleFormat_->SetTrimming(&trimming, sign.Get());
            ellipsisSign_ = sign;
        }
    }
}

bool UiRenderer::LoadIcon(int resourceId, ComPtr<ID2D1Bitmap1>& target) {
    if (!instance_ || !wicFactory_ || !context_) {
        return false;
    }
    const HRSRC info = FindResourceW(instance_, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (info == nullptr) {
        return false;
    }
    const HGLOBAL handle = LoadResource(instance_, info);
    const void* data = handle != nullptr ? LockResource(handle) : nullptr;
    const DWORD size = SizeofResource(instance_, info);
    if (data == nullptr || size == 0) {
        return false;
    }

    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(static_cast<const BYTE*>(data), size));
    if (!stream) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wicFactory_->CreateDecoderFromStream(stream.Get(), nullptr,
                                                    WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return false;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wicFactory_->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return false;
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
        return false;
    }
    const UINT stride = width * 4;
    std::vector<BYTE> pixels(static_cast<size_t>(stride) * height);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()),
                                     pixels.data()))) {
        return false;
    }
    const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
        96.0f);
    return SUCCEEDED(context_->CreateBitmap(D2D1::SizeU(width, height), pixels.data(), stride,
                                            properties, &target));
}

void UiRenderer::DrawChrome(const ChromePaintState& state) {
    if (!context_ || !barBrush_ || !textBrush_ || state.width <= 0.0f || state.height <= 0.0f) {
        return;
    }
    const float scale = std::max(1.0f, state.dpiScale);
    const ChromeLayout layout = ComputeChromeLayout(state.width, state.height, scale);
    context_->SetTransform(D2D1::Matrix3x2F::Identity());

    if (!state.fullscreen) {
        context_->FillRectangle(layout.titleBar, barBrush_.Get());
        context_->FillRectangle(
            D2D1::RectF(0.0f, layout.titleBar.bottom - 1.0f, state.width, layout.titleBar.bottom),
            hairlineBrush_.Get());

        if (logo_) {
            context_->DrawBitmap(logo_.Get(), layout.logo, 1.0f,
                                 D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }

        if (!state.title.empty()) {
            IDWriteTextFormat* format = state.hasMedia ? titleFormat_.Get() : brandFormat_.Get();
            if (format != nullptr) {
                context_->DrawText(state.title.c_str(), static_cast<UINT32>(state.title.size()),
                                   format, layout.title, textBrush_.Get(),
                                   D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
            }
        }

        DrawCaptionButtons(state, layout, scale);

        if (!state.hasMedia && !state.videoActive && logo_) {
            const float iconSize = 104.0f * scale;
            const float centerX = state.width * 0.5f;
            const float centerY =
                layout.titleBar.bottom +
                (state.height - layout.titleBar.bottom - state.bottomInset) * 0.5f;
            const D2D1_RECT_F iconRect =
                D2D1::RectF(centerX - iconSize * 0.5f, centerY - iconSize * 0.5f,
                            centerX + iconSize * 0.5f, centerY + iconSize * 0.5f);
            context_->DrawBitmap(logo_.Get(), iconRect, 0.18f,
                                 D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
    }

    if (state.videoActive) {
        DrawVideoControls(state, scale);
    }

    if (!state.fullscreen && !state.maximized) {
        ID2D1Brush* border = state.active ? borderBrush_.Get() : borderInactiveBrush_.Get();
        context_->DrawRectangle(D2D1::RectF(0.5f, 0.5f, state.width - 0.5f, state.height - 0.5f),
                                border, 1.0f);
    }

    DrawMediaCounter(state, scale);
    DrawStatusToast(state, layout, scale);
}

// 底部居中媒体索引：第几个 / 总数，轻玻璃键保证在任意画面上都可读。
void UiRenderer::DrawMediaCounter(const ChromePaintState& state, float scale) {
    if (state.counter.empty() || !toastFormat_ || !dwriteFactory_ || !toastSurfaceBrush_ ||
        !toastBorderBrush_ || !toastTextBrush_) {
        return;
    }
    const float opacity = std::clamp(state.counterOpacity, 0.0f, 1.0f);
    if (opacity <= 0.01f) {
        return;
    }
    const float paddingX = 13.0f * scale;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> textLayout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            state.counter.c_str(), static_cast<UINT32>(state.counter.size()),
            toastFormat_.Get(), 320.0f * scale, 26.0f * scale,
            textLayout.GetAddressOf()))) {
        return;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(textLayout->GetMetrics(&metrics))) {
        return;
    }
    const float height = 26.0f * scale;
    const float width = std::max(56.0f * scale, metrics.width + paddingX * 2.0f);
    const float bottom = state.height - state.bottomInset - 16.0f * scale;
    const float left = (state.width - width) * 0.5f;
    const D2D1_RECT_F pill = D2D1::RectF(left, bottom - height, left + width, bottom);
    const float radius = kGlassChipRadiusDip * scale;

    toastSurfaceBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassSurfaceAlpha * opacity));
    toastBorderBrush_->SetColor(D2D1::ColorF(0x000000, kGlassBorderAlpha * opacity));
    toastTextBrush_->SetColor(D2D1::ColorF(0x1A1A1A, opacity));

    context_->FillRoundedRectangle(D2D1::RoundedRect(pill, radius, radius),
                                   toastSurfaceBrush_.Get());
    context_->DrawRoundedRectangle(D2D1::RoundedRect(pill, radius, radius),
                                   toastBorderBrush_.Get(), 1.0f);
    const D2D1_RECT_F textRect =
        D2D1::RectF(pill.left + paddingX, pill.top, pill.right - paddingX, pill.bottom);
    context_->DrawText(state.counter.c_str(), static_cast<UINT32>(state.counter.size()),
                       toastFormat_.Get(), textRect, toastTextBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

// 顶部居中 Toast：半透明白色玻璃基底 + 细描边，随状态时间线淡入淡出。
void UiRenderer::DrawStatusToast(const ChromePaintState& state, const ChromeLayout& layout,
                                 float scale) {
    if (state.status.empty() || state.statusOpacity <= 0.01f || !toastFormat_ ||
        !dwriteFactory_ || !toastSurfaceBrush_ || !toastBorderBrush_ || !toastTextBrush_) {
        return;
    }
    const float opacity = std::clamp(state.statusOpacity, 0.0f, 1.0f);
    const float paddingX = 20.0f * scale;
    const float maxWidth = std::max(160.0f * scale, state.width - 96.0f * scale);
    const float maxTextWidth = maxWidth - paddingX * 2.0f;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> textLayout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            state.status.c_str(), static_cast<UINT32>(state.status.size()),
            toastFormat_.Get(), maxTextWidth, 40.0f * scale,
            textLayout.GetAddressOf()))) {
        return;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(textLayout->GetMetrics(&metrics))) {
        return;
    }
    const float textWidth = std::min(metrics.width, maxTextWidth);
    const float height = 36.0f * scale;
    const float width = std::max(120.0f * scale, textWidth + paddingX * 2.0f);
    const float top = state.fullscreen ? 16.0f * scale
                                       : layout.titleBar.bottom + 12.0f * scale;
    const float left = (state.width - width) * 0.5f;
    const D2D1_RECT_F toast = D2D1::RectF(left, top, left + width, top + height);
    const float radius = kGlassPanelRadiusDip * scale;

    toastSurfaceBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassStrongAlpha * opacity));
    toastBorderBrush_->SetColor(
        D2D1::ColorF(0x000000, kGlassBorderStrongAlpha * opacity));
    toastTextBrush_->SetColor(D2D1::ColorF(state.statusError ? 0xB3261E : 0x1A1A1A, opacity));

    context_->FillRoundedRectangle(D2D1::RoundedRect(toast, radius, radius),
                                   toastSurfaceBrush_.Get());
    context_->DrawRoundedRectangle(D2D1::RoundedRect(toast, radius, radius),
                                   toastBorderBrush_.Get(), 1.0f);
    const D2D1_RECT_F textRect =
        D2D1::RectF(toast.left + paddingX, toast.top, toast.right - paddingX, toast.bottom);
    context_->DrawText(state.status.c_str(), static_cast<UINT32>(state.status.size()),
                       toastFormat_.Get(), textRect, toastTextBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

void UiRenderer::DrawCaptionButtons(const ChromePaintState& state, const ChromeLayout& layout,
                                    float scale) {
    const ChromeButton buttons[] = {ChromeButton::Minimize, ChromeButton::Maximize,
                                    ChromeButton::Close};
    const D2D1_RECT_F rects[] = {layout.minimizeButton, layout.maximizeButton,
                                 layout.closeButton};
    for (size_t index = 0; index < 3; ++index) {
        const ChromeButton button = buttons[index];
        const D2D1_RECT_F& rect = rects[index];
        const bool highlighted = state.hovered == button || state.pressed == button;
        if (highlighted) {
            // 选中底色取正方形并略收高度，与窗口标题栏的留白保持克制。
            const float side =
                std::min(rect.right - rect.left, rect.bottom - rect.top) - 8.0f * scale;
            const float centerX = (rect.left + rect.right) * 0.5f;
            const float centerY = (rect.top + rect.bottom) * 0.5f;
            const D2D1_RECT_F fill =
                D2D1::RectF(centerX - side * 0.5f, centerY - side * 0.5f,
                            centerX + side * 0.5f, centerY + side * 0.5f);
            ID2D1Brush* brush = hoverBrush_.Get();
            if (button == ChromeButton::Close) {
                brush = closeHoverBrush_.Get();
            } else if (state.pressed == button) {
                brush = pressedBrush_.Get();
            }
            context_->FillRoundedRectangle(
                D2D1::RoundedRect(fill, 7.0f * scale, 7.0f * scale), brush);
        }
        const bool closeHover = button == ChromeButton::Close && highlighted;
        ID2D1Brush* glyph = closeHover ? barBrush_.Get() : textBrush_.Get();
        DrawCaptionGlyph(button, rect, glyph, state.maximized, scale);
    }
}

void UiRenderer::DrawCaptionGlyph(ChromeButton button, const D2D1_RECT_F& rect,
                                  ID2D1Brush* brush, bool maximized, float scale) {
    const float centerX = (rect.left + rect.right) * 0.5f;
    const float centerY = (rect.top + rect.bottom) * 0.5f;
    const float stroke = 1.2f * scale;
    switch (button) {
        case ChromeButton::Minimize:
            context_->DrawLine(D2D1::Point2F(centerX - 5.0f * scale, centerY),
                               D2D1::Point2F(centerX + 5.0f * scale, centerY),
                               brush, stroke);
            break;
        case ChromeButton::Maximize:
            if (!maximized) {
                context_->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(centerX - 5.0f * scale, centerY - 5.0f * scale,
                                    centerX + 5.0f * scale, centerY + 5.0f * scale),
                        1.5f * scale, 1.5f * scale),
                    brush, stroke);
            } else {
                context_->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(centerX - 5.0f * scale, centerY - 3.0f * scale,
                                    centerX + 3.0f * scale, centerY + 5.0f * scale),
                        1.5f * scale, 1.5f * scale),
                    brush, stroke);
                context_->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(centerX - 3.0f * scale, centerY - 5.0f * scale,
                                    centerX + 5.0f * scale, centerY + 3.0f * scale),
                        1.5f * scale, 1.5f * scale),
                    brush, stroke);
            }
            break;
        case ChromeButton::Close:
            context_->DrawLine(D2D1::Point2F(centerX - 5.0f * scale, centerY - 5.0f * scale),
                               D2D1::Point2F(centerX + 5.0f * scale, centerY + 5.0f * scale),
                               brush, stroke);
            context_->DrawLine(D2D1::Point2F(centerX - 5.0f * scale, centerY + 5.0f * scale),
                               D2D1::Point2F(centerX + 5.0f * scale, centerY - 5.0f * scale),
                               brush, stroke);
            break;
        default:
            break;
    }
}

void UiRenderer::DrawVideoControls(const ChromePaintState& state, float scale) {
    const float barHeight = kVideoBarHeightDip * scale;
    const float barTop = state.height - barHeight;
    const float centerY = barTop + barHeight * 0.5f;
    context_->FillRectangle(D2D1::RectF(0.0f, barTop, state.width, state.height),
                            videoBarBrush_.Get());
    context_->FillRectangle(D2D1::RectF(0.0f, barTop, state.width, barTop + 1.0f),
                            hairlineBrush_.Get());

    const float playCenterX = (kVideoPlayLeftDip + kVideoPlayRightDip) * 0.5f * scale;
    if (state.paused) {
        if (playGeometry_) {
            const float iconHeight = 18.0f * scale;
            const float iconWidth = iconHeight * 0.82f;
            const D2D1_MATRIX_3X2_F transform =
                D2D1::Matrix3x2F::Scale(iconWidth, iconHeight) *
                D2D1::Matrix3x2F::Translation(playCenterX - iconWidth * 0.5f,
                                              centerY - iconHeight * 0.5f);
            context_->SetTransform(transform);
            context_->FillGeometry(playGeometry_.Get(), inkAccentBrush_.Get());
            context_->SetTransform(D2D1::Matrix3x2F::Identity());
        }
    } else {
        const float barWidth = 4.0f * scale;
        const float barHeightPause = 15.0f * scale;
        const float gap = 5.0f * scale;
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(playCenterX - gap * 0.5f - barWidth,
                            centerY - barHeightPause * 0.5f, playCenterX - gap * 0.5f,
                            centerY + barHeightPause * 0.5f),
                2.0f * scale, 2.0f * scale),
            inkAccentBrush_.Get());
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(playCenterX + gap * 0.5f, centerY - barHeightPause * 0.5f,
                            playCenterX + gap * 0.5f + barWidth,
                            centerY + barHeightPause * 0.5f),
                2.0f * scale, 2.0f * scale),
            inkAccentBrush_.Get());
    }

    if (!state.timeText.empty() && statusFormat_) {
        context_->DrawText(state.timeText.c_str(), static_cast<UINT32>(state.timeText.size()),
                           statusFormat_.Get(),
                           D2D1::RectF(kVideoTimeLeftDip * scale, barTop,
                                       kVideoTimeRightDip * scale, state.height),
                           secondaryBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                           DWRITE_MEASURING_MODE_NATURAL);
    }

    const float seekLeft = kVideoSeekLeftDip * scale;
    const float seekRight = state.width - kVideoSeekRightPaddingDip * scale;
    if (seekRight > seekLeft) {
        const float trackHeight = 2.0f * scale;
        const D2D1_RECT_F trackRect =
            D2D1::RectF(seekLeft, centerY - trackHeight * 0.5f, seekRight,
                        centerY + trackHeight * 0.5f);
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(trackRect, scale, scale), trackBrush_.Get());

        double ratio = 0.0;
        if (state.duration > 0.0) {
            ratio = std::clamp(state.position / state.duration, 0.0, 1.0);
        }
        const float knobX = seekLeft + (seekRight - seekLeft) * static_cast<float>(ratio);
        if (knobX > seekLeft) {
            context_->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(seekLeft, centerY - trackHeight * 0.5f, knobX,
                                centerY + trackHeight * 0.5f),
                    scale, scale),
                textBrush_.Get());
        }
        context_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, centerY), 4.0f * scale,
                                            4.0f * scale),
                              textBrush_.Get());
    }
}

}  // namespace mediapeek
