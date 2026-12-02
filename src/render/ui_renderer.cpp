#include "render/ui_renderer.h"

#include <d2d1_1helper.h>
#include <d2d1helper.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <vector>

#include "app/resource_ids.h"
#include "ui/context_menu.h"
#include "ui/edit_icons.h"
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
    if (!titleFormat_ || !brandFormat_) {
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
    toastFormat_.Reset();
    timeStartFormat_.Reset();
    timeEndFormat_.Reset();
    speedFormat_.Reset();
    menuFormat_.Reset();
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
    videoBarLayer_.Reset();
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

bool UiRenderer::DeviceResourcesReady() const {
    return context_ && barBrush_ && hairlineBrush_ && textBrush_ && secondaryBrush_ &&
           mutedBrush_ && hoverBrush_ && pressedBrush_ && dangerBrush_ && closeHoverBrush_ &&
           videoBarBrush_ && borderBrush_ && borderInactiveBrush_ && toastSurfaceBrush_ &&
           toastBorderBrush_ && toastTextBrush_ && playGeometry_;
}

bool UiRenderer::EnsureDeviceResources() {
    if (DeviceResourcesReady()) {
        return true;
    }
    if (!context_) {
        return false;
    }
    CreateDeviceResources();
    return DeviceResourcesReady();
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
    borderBrush_.Attach(CreateBrush(context_.Get(), 0xD2D2D2));
    borderInactiveBrush_.Attach(CreateBrush(context_.Get(), 0xE4E4E4));
    toastSurfaceBrush_.Attach(CreateBrush(context_.Get(), 0xFFFFFF));
    toastBorderBrush_.Attach(CreateBrush(context_.Get(), 0x000000));
    toastTextBrush_.Attach(CreateBrush(context_.Get(), 0x1A1A1A));
    if (!videoBarLayer_) {
        context_->CreateLayer(nullptr, &videoBarLayer_);
    }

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
           videoBarBrush_ && borderBrush_ && borderInactiveBrush_ && toastSurfaceBrush_ &&
           toastBorderBrush_ && toastTextBrush_ && playGeometry_;
}

void UiRenderer::CreateTextFormats() {
    titleFormat_.Reset();
    brandFormat_.Reset();
    toastFormat_.Reset();
    timeStartFormat_.Reset();
    timeEndFormat_.Reset();
    speedFormat_.Reset();
    menuFormat_.Reset();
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
                                     12.0f * scale, L"zh-CN", &toastFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &timeStartFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &timeEndFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &speedFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.5f * scale, L"zh-CN", &menuFormat_);

    const auto configure = [](IDWriteTextFormat* format, DWRITE_TEXT_ALIGNMENT alignment) {
        if (format != nullptr) {
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetTextAlignment(alignment);
        }
    };
    configure(titleFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(brandFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(toastFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(timeStartFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(timeEndFormat_.Get(), DWRITE_TEXT_ALIGNMENT_TRAILING);
    configure(speedFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(menuFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);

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

bool UiRenderer::DrawChrome(const ChromePaintState& state) {
    if (!context_ || !barBrush_ || !textBrush_ || state.width <= 0.0f || state.height <= 0.0f) {
        return false;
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

    // 与主窗口的命中阈值保持一致：低于该透明度视为完全收起，不可见也不可点。
    if (state.videoActive && state.videoBarOpacity > 0.01f) {
        DrawVideoControls(state, scale);
    }

    if (!state.fullscreen && !state.maximized) {
        ID2D1Brush* border = state.active ? borderBrush_.Get() : borderInactiveBrush_.Get();
        context_->DrawRectangle(D2D1::RectF(0.5f, 0.5f, state.width - 0.5f, state.height - 0.5f),
                                border, 1.0f);
    }

    DrawMediaCounter(state, scale);
    DrawStatusToast(state, layout, scale);
    if (state.contextMenuOpen) {
        DrawContextMenu(state, scale);
    }
    if (state.propertyPanelOpen) {
        DrawPropertyPanel(state, scale);
    }
    return true;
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

// 视频控制栏：浮动玻璃面板，不遮挡整条画面；所有图标为矢量自绘。
void UiRenderer::DrawVideoControls(const ChromePaintState& state, float scale) {
    VideoBarLayout layout = ComputeVideoBarLayout(state.width, state.height, scale,
                                                  state.volumePopup, state.speedPopup);
    if (layout.panel.right <= layout.panel.left ||
        layout.panel.bottom <= layout.panel.top) {
        return;
    }
    const float opacity = std::clamp(state.videoBarOpacity, 0.0f, 1.0f);
    // 收起时整条控制栏向下收纳，展开时自下向上展开，并叠加透明度过渡。
    TranslateVideoBarLayout(layout, VideoBarSlideOffset(opacity, scale));
    context_->SetTransform(D2D1::Matrix3x2F::Identity());
    bool layered = false;
    if (opacity < 0.999f && videoBarLayer_) {
        const D2D1_LAYER_PARAMETERS1 params = D2D1::LayerParameters1(
            D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::IdentityMatrix(), opacity, nullptr, D2D1_LAYER_OPTIONS1_NONE);
        context_->PushLayer(params, videoBarLayer_.Get());
        layered = true;
    }
    const float panelRadius = kGlassPanelRadiusDip * scale;
    const float chipRadius = kGlassChipRadiusDip * scale;

    videoBarBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassSurfaceAlpha));
    toastBorderBrush_->SetColor(D2D1::ColorF(0x000000, kGlassBorderAlpha));
    context_->FillRoundedRectangle(D2D1::RoundedRect(layout.panel, panelRadius, panelRadius),
                                   videoBarBrush_.Get());
    context_->DrawRoundedRectangle(D2D1::RoundedRect(layout.panel, panelRadius, panelRadius),
                                   toastBorderBrush_.Get(), 1.0f);

    const auto chipFill = [&](const D2D1_RECT_F& rect, VideoBarHit hit) {
        const bool hovered = state.videoHover == hit;
        const bool pressed = state.videoPressed == hit;
        if (!hovered && !pressed) {
            return;
        }
        // 按压与悬浮共用同一档玻璃色，避免出现更深的常驻观感。
        videoBarBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassHoverAlpha));
        context_->FillRoundedRectangle(D2D1::RoundedRect(rect, chipRadius, chipRadius),
                                       videoBarBrush_.Get());
    };
    const auto triangle = [&](float centerX, float centerY, float width, float height,
                              bool pointLeft, ID2D1Brush* brush) {
        if (!playGeometry_) {
            return;
        }
        const float span = width * 0.82f;
        const float offsetX = pointLeft ? span * 0.5f : -span * 0.5f;
        const D2D1_MATRIX_3X2_F transform =
            D2D1::Matrix3x2F::Scale(pointLeft ? -width : width, height) *
            D2D1::Matrix3x2F::Translation(centerX + offsetX, centerY - height * 0.5f);
        context_->SetTransform(transform);
        context_->FillGeometry(playGeometry_.Get(), brush);
        context_->SetTransform(D2D1::Matrix3x2F::Identity());
    };
    const auto drawPlayPause = [&](const D2D1_RECT_F& rect, ID2D1Brush* brush) {
        const float centerX = (rect.left + rect.right) * 0.5f;
        const float centerYPlay = (rect.top + rect.bottom) * 0.5f;
        if (state.paused) {
            triangle(centerX, centerYPlay, 15.0f * scale, 17.0f * scale, false, brush);
            return;
        }
        const float barWidth = 4.4f * scale;
        const float barHeight = 16.0f * scale;
        const float gap = 5.2f * scale;
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(centerX - gap * 0.5f - barWidth, centerYPlay - barHeight * 0.5f,
                            centerX - gap * 0.5f, centerYPlay + barHeight * 0.5f),
                1.6f * scale, 1.6f * scale),
            brush);
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(centerX + gap * 0.5f, centerYPlay - barHeight * 0.5f,
                            centerX + gap * 0.5f + barWidth, centerYPlay + barHeight * 0.5f),
                1.6f * scale, 1.6f * scale),
            brush);
    };
    const auto drawPrevious = [&](const D2D1_RECT_F& rect, ID2D1Brush* brush) {
        const float centerX = (rect.left + rect.right) * 0.5f;
        const float centerYGlyph = (rect.top + rect.bottom) * 0.5f;
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(centerX - 7.0f * scale, centerYGlyph - 6.5f * scale,
                            centerX - 4.8f * scale, centerYGlyph + 6.5f * scale),
                1.0f * scale, 1.0f * scale),
            brush);
        triangle(centerX + 1.6f * scale, centerYGlyph, 12.0f * scale, 14.0f * scale, true,
                 brush);
    };
    const auto drawNext = [&](const D2D1_RECT_F& rect, ID2D1Brush* brush) {
        const float centerX = (rect.left + rect.right) * 0.5f;
        const float centerYGlyph = (rect.top + rect.bottom) * 0.5f;
        triangle(centerX - 1.6f * scale, centerYGlyph, 12.0f * scale, 14.0f * scale, false,
                 brush);
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(centerX + 4.8f * scale, centerYGlyph - 6.5f * scale,
                            centerX + 7.0f * scale, centerYGlyph + 6.5f * scale),
                1.0f * scale, 1.0f * scale),
            brush);
    };
    const auto drawRewind = [&](const D2D1_RECT_F& rect, ID2D1Brush* brush) {
        const float centerX = (rect.left + rect.right) * 0.5f;
        const float centerYGlyph = (rect.top + rect.bottom) * 0.5f;
        triangle(centerX - 2.8f * scale, centerYGlyph, 9.0f * scale, 11.0f * scale, true,
                 brush);
        triangle(centerX + 4.2f * scale, centerYGlyph, 9.0f * scale, 11.0f * scale, true,
                 brush);
    };
    const auto drawForward = [&](const D2D1_RECT_F& rect, ID2D1Brush* brush) {
        const float centerX = (rect.left + rect.right) * 0.5f;
        const float centerYGlyph = (rect.top + rect.bottom) * 0.5f;
        triangle(centerX - 4.2f * scale, centerYGlyph, 9.0f * scale, 11.0f * scale, false,
                 brush);
        triangle(centerX + 2.8f * scale, centerYGlyph, 9.0f * scale, 11.0f * scale, false,
                 brush);
    };
    const auto drawRepeat = [&](const D2D1_RECT_F& rect, ID2D1Brush* brush, bool active) {
        const float centerX = (rect.left + rect.right) * 0.5f;
        const float centerYGlyph = (rect.top + rect.bottom) * 0.5f;
        const D2D1_RECT_F loop =
            D2D1::RectF(centerX - 7.0f * scale, centerYGlyph - 5.2f * scale,
                        centerX + 7.0f * scale, centerYGlyph + 5.2f * scale);
        context_->DrawRoundedRectangle(D2D1::RoundedRect(loop, 4.2f * scale, 4.2f * scale),
                                       brush, 1.4f * scale);
        triangle(centerX + 4.6f * scale, centerYGlyph - 5.2f * scale, 5.2f * scale,
                 6.4f * scale, false, brush);
        triangle(centerX - 4.6f * scale, centerYGlyph + 5.2f * scale, 5.2f * scale,
                 6.4f * scale, true, brush);
        if (!active) {
            // 关闭态在循环图形上加斜线，与开启态形成明确区分。
            context_->DrawLine(
                D2D1::Point2F(centerX - 7.2f * scale, centerYGlyph - 7.2f * scale),
                D2D1::Point2F(centerX + 7.2f * scale, centerYGlyph + 7.2f * scale),
                brush, 1.5f * scale);
        }
    };

    ID2D1SolidColorBrush* ink = textBrush_.Get();
    chipFill(layout.previous, VideoBarHit::Previous);
    drawPrevious(layout.previous, ink);
    chipFill(layout.rewind, VideoBarHit::Rewind);
    drawRewind(layout.rewind, ink);
    chipFill(layout.play, VideoBarHit::PlayButton);
    drawPlayPause(layout.play, ink);
    chipFill(layout.forward, VideoBarHit::Forward);
    drawForward(layout.forward, ink);
    chipFill(layout.next, VideoBarHit::Next);
    drawNext(layout.next, ink);

    if (!state.positionText.empty() && timeStartFormat_) {
        context_->DrawText(state.positionText.c_str(),
                           static_cast<UINT32>(state.positionText.size()),
                           timeStartFormat_.Get(), layout.startTime, secondaryBrush_.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
    if (!state.durationText.empty() && !state.volumePopup && timeEndFormat_) {
        context_->DrawText(state.durationText.c_str(),
                           static_cast<UINT32>(state.durationText.size()),
                           timeEndFormat_.Get(), layout.endTime, secondaryBrush_.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    const bool seekActive = state.videoHover == VideoBarHit::SeekBar ||
                            state.videoPressed == VideoBarHit::SeekBar;
    const float trackHeight = (seekActive ? 4.0f : 3.0f) * scale;
    const float seekCenterY = (layout.seek.top + layout.seek.bottom) * 0.5f;
    const D2D1_RECT_F trackRect =
        D2D1::RectF(layout.seek.left, seekCenterY - trackHeight * 0.5f, layout.seek.right,
                    seekCenterY + trackHeight * 0.5f);
    if (trackRect.right > trackRect.left) {
        videoBarBrush_->SetColor(D2D1::ColorF(0x000000, 0.14f));
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(trackRect, trackHeight * 0.5f, trackHeight * 0.5f),
            videoBarBrush_.Get());
        double ratio = 0.0;
        if (state.duration > 0.0) {
            ratio = std::clamp(state.position / state.duration, 0.0, 1.0);
        }
        const float knobX =
            trackRect.left + (trackRect.right - trackRect.left) * static_cast<float>(ratio);
        if (knobX > trackRect.left) {
            context_->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(trackRect.left, trackRect.top, knobX, trackRect.bottom),
                    trackHeight * 0.5f, trackHeight * 0.5f),
                ink);
        }
        context_->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(knobX, seekCenterY),
                          (seekActive ? 5.4f : 4.6f) * scale,
                          (seekActive ? 5.4f : 4.6f) * scale),
            ink);
    }

    chipFill(layout.volume, VideoBarHit::Volume);
    edit_icons::DrawVolumeGlyph(context_.Get(), layout.volume, scale, ink,
                                state.muted || state.volume <= 0.5);
    chipFill(layout.repeat, VideoBarHit::Repeat);
    drawRepeat(layout.repeat, ink, state.repeat);
    chipFill(layout.speed, VideoBarHit::Speed);
    if (speedFormat_) {
        // 倍速直接以数值呈现；仅默认 1× 使用次要色，非默认状态回归主文字色。
        const std::wstring speedText = FormatVideoSpeedLabel(state.speed);
        ID2D1Brush* speedBrush =
            std::abs(state.speed - 1.0) > 0.001 ? ink : secondaryBrush_.Get();
        context_->DrawText(speedText.c_str(), static_cast<UINT32>(speedText.size()),
                           speedFormat_.Get(), layout.speed, speedBrush,
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    if (state.volumePopup) {
        videoBarBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassSurfaceAlpha));
        toastBorderBrush_->SetColor(D2D1::ColorF(0x000000, kGlassBorderAlpha));
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(layout.volumePopup, panelRadius, panelRadius),
            videoBarBrush_.Get());
        context_->DrawRoundedRectangle(
            D2D1::RoundedRect(layout.volumePopup, panelRadius, panelRadius),
            toastBorderBrush_.Get(), 1.0f);

        // 竖直滑块自弹层底部向顶部增长，底端为 0、顶端为 100。
        const float volumeRatio =
            static_cast<float>(std::clamp(state.volume / 100.0, 0.0, 1.0));
        const D2D1_RECT_F volumeTrack = layout.volumeTrack;
        if (volumeTrack.bottom > volumeTrack.top) {
            const float trackRadius = (volumeTrack.right - volumeTrack.left) * 0.5f;
            videoBarBrush_->SetColor(D2D1::ColorF(0x000000, 0.14f));
            context_->FillRoundedRectangle(
                D2D1::RoundedRect(volumeTrack, trackRadius, trackRadius),
                videoBarBrush_.Get());
            const float fillTop =
                volumeTrack.bottom - (volumeTrack.bottom - volumeTrack.top) * volumeRatio;
            if (fillTop < volumeTrack.bottom) {
                context_->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(volumeTrack.left, fillTop, volumeTrack.right,
                                    volumeTrack.bottom),
                        trackRadius, trackRadius),
                    ink);
            }
            context_->FillEllipse(
                D2D1::Ellipse(
                    D2D1::Point2F((volumeTrack.left + volumeTrack.right) * 0.5f, fillTop),
                    4.2f * scale, 4.2f * scale),
                ink);
        }
    }

    // 倍速胶囊浮于芯片上方，当前倍速与悬停行以文字色区分。
    if (state.speedPopup) {
        // 倍速胶囊与音量弹层同源：白玻璃面、细描边、行内玻璃芯片表达悬停。
        videoBarBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassSurfaceAlpha));
        toastBorderBrush_->SetColor(D2D1::ColorF(0x000000, kGlassBorderAlpha));
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(layout.speedPopup, panelRadius, panelRadius),
            videoBarBrush_.Get());
        context_->DrawRoundedRectangle(
            D2D1::RoundedRect(layout.speedPopup, panelRadius, panelRadius),
            toastBorderBrush_.Get(), 1.0f);
        for (int index = 0; index < kVideoSpeedPresetCount; ++index) {
            const D2D1_RECT_F& row = layout.speedOptions[index];
            const bool hovered = index == state.speedHover;
            if (hovered) {
                videoBarBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassHoverAlpha));
                context_->FillRoundedRectangle(D2D1::RoundedRect(row, chipRadius, chipRadius),
                                               videoBarBrush_.Get());
            }
            if (!speedFormat_) {
                continue;
            }
            const bool selected =
                std::abs(state.speed - kVideoSpeedPresets[index]) < 0.001;
            ID2D1Brush* brush = (selected || hovered) ? ink : secondaryBrush_.Get();
            const std::wstring label = FormatVideoSpeedLabel(kVideoSpeedPresets[index]);
            context_->DrawText(label.c_str(), static_cast<UINT32>(label.size()),
                               speedFormat_.Get(), row, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP,
                               DWRITE_MEASURING_MODE_NATURAL);
        }
    }

    const D2D1_RECT_F* hoverAnchor = nullptr;
    const wchar_t* hoverLabel = nullptr;
    // 底栏按钮悬停提示：统一浮于控制栏上沿，文案随播放与循环状态切换。
    switch (state.videoHover) {
        case VideoBarHit::Previous:
            hoverAnchor = &layout.previous;
            hoverLabel = L"上一个";
            break;
        case VideoBarHit::Rewind:
            hoverAnchor = &layout.rewind;
            hoverLabel = L"快退 5 秒";
            break;
        case VideoBarHit::PlayButton:
            hoverAnchor = &layout.play;
            hoverLabel = state.paused ? L"播放" : L"暂停";
            break;
        case VideoBarHit::Forward:
            hoverAnchor = &layout.forward;
            hoverLabel = L"快进 5 秒";
            break;
        case VideoBarHit::Next:
            hoverAnchor = &layout.next;
            hoverLabel = L"下一个";
            break;
        case VideoBarHit::Repeat:
            hoverAnchor = &layout.repeat;
            hoverLabel = state.repeat ? L"关闭循环播放" : L"循环播放";
            break;
        case VideoBarHit::Volume:
            // 音量弹层展开时滑轨已表达用途，避免提示与胶囊重叠。
            if (!state.volumePopup) {
                hoverAnchor = &layout.volume;
                hoverLabel = L"音量";
            }
            break;
        case VideoBarHit::Speed:
            // 倍速弹层已展示全部预设，展开时不再叠加提示。
            if (!state.speedPopup) {
                hoverAnchor = &layout.speed;
                hoverLabel = L"播放速度";
            }
            break;
        default:
            break;
    }
    if (hoverAnchor != nullptr && hoverLabel != nullptr && state.videoHintVisible) {
        toastSurfaceBrush_->SetColor(D2D1::ColorF(0xFFFFFF, kGlassStrongAlpha));
        toastBorderBrush_->SetColor(D2D1::ColorF(0x000000, kGlassBorderStrongAlpha));
        toastTextBrush_->SetColor(D2D1::ColorF(0x1A1A1A));
        edit_icons::DrawTooltip(
            context_.Get(), D2D1::RectF(0.0f, 0.0f, state.width, state.height),
            *hoverAnchor, hoverLabel, scale, toastSurfaceBrush_.Get(),
            toastBorderBrush_.Get(), toastTextBrush_.Get(), toastFormat_.Get(),
            edit_icons::TooltipPlacement::Above);
    }
    if (layered) {
        context_->PopLayer();
    }
}

// 自绘右键菜单：白底细描边、克制圆角，悬停仅用浅灰底表达。
void UiRenderer::DrawContextMenu(const ChromePaintState& state, float scale) {
    if (!menuFormat_) {
        return;
    }
    const MediaContextMenuLayout layout = ComputeMediaContextMenuLayout(
        state.contextMenuAnchor.x, state.contextMenuAnchor.y, state.width, state.height, scale,
        state.contextMenuHasMedia);
    if (!layout.visible) {
        return;
    }
    context_->SetTransform(D2D1::Matrix3x2F::Identity());
    const float panelRadius = 10.0f * scale;
    const float itemRadius = 8.0f * scale;
    context_->FillRoundedRectangle(
        D2D1::RoundedRect(layout.panel, panelRadius, panelRadius), barBrush_.Get());
    context_->DrawRoundedRectangle(
        D2D1::RoundedRect(layout.panel, panelRadius, panelRadius), borderBrush_.Get(), 1.0f);

    for (int slot = 0; slot < layout.visibleCount; ++slot) {
        const int index = layout.visibleIndices[slot];
        const MediaContextMenuItem& item = kMediaContextMenuItems[index];
        const D2D1_RECT_F& row = layout.items[index];
        if (item.separator) {
            const float centerY = (row.top + row.bottom) * 0.5f;
            context_->DrawLine(D2D1::Point2F(row.left + 4.0f * scale, centerY),
                               D2D1::Point2F(row.right - 4.0f * scale, centerY),
                               hairlineBrush_.Get(), 1.0f);
            continue;
        }
        const bool highlighted =
            state.contextMenuHover == index || state.contextMenuPressed == index;
        if (highlighted) {
            ID2D1Brush* fill =
                state.contextMenuPressed == index ? pressedBrush_.Get() : hoverBrush_.Get();
            context_->FillRoundedRectangle(D2D1::RoundedRect(row, itemRadius, itemRadius),
                                           fill);
        }
        const wchar_t* label = item.label;
        ID2D1Brush* inkBrush = item.danger ? dangerBrush_.Get() : textBrush_.Get();
        const D2D1_RECT_F textRect = D2D1::RectF(row.left + 12.0f * scale, row.top,
                                                 row.right - 10.0f * scale, row.bottom);
        context_->DrawText(label, static_cast<UINT32>(wcslen(label)), menuFormat_.Get(), textRect,
                           inkBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
}

// 文件属性面板：居中白底细描边卡片，只读展示，点击空白或 Esc 由窗口层关闭。
void UiRenderer::DrawPropertyPanel(const ChromePaintState& state, float scale) {
    if (!titleFormat_ || !menuFormat_ || !barBrush_ || !borderBrush_ || !textBrush_ ||
        !mutedBrush_ || !hairlineBrush_) {
        return;
    }
    const PropertyPanelLayout layout = ComputePropertyPanelLayout(
        static_cast<int>(state.propertyPanelRows.size()), state.width, state.height, scale);
    if (!layout.visible) {
        return;
    }
    context_->SetTransform(D2D1::Matrix3x2F::Identity());
    const float panelRadius = 12.0f * scale;
    context_->FillRoundedRectangle(
        D2D1::RoundedRect(layout.panel, panelRadius, panelRadius), barBrush_.Get());
    context_->DrawRoundedRectangle(
        D2D1::RoundedRect(layout.panel, panelRadius, panelRadius), borderBrush_.Get(), 1.0f);

    context_->DrawText(L"属性", 2, titleFormat_.Get(), layout.title, textBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    const float lineY = layout.title.bottom + 4.0f * scale;
    context_->DrawLine(
        D2D1::Point2F(layout.panel.left + 22.0f * scale, lineY),
        D2D1::Point2F(layout.panel.right - 22.0f * scale, lineY), hairlineBrush_.Get(), 1.0f);

    for (int index = 0; index < layout.rowCount; ++index) {
        const PropertyPanelRow& row = state.propertyPanelRows[static_cast<size_t>(index)];
        context_->DrawText(row.label.c_str(), static_cast<UINT32>(row.label.size()),
                           menuFormat_.Get(), layout.labels[index], mutedBrush_.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        context_->DrawText(row.value.c_str(), static_cast<UINT32>(row.value.size()),
                           menuFormat_.Get(), layout.values[index], textBrush_.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
}

}  // namespace mediapeek
