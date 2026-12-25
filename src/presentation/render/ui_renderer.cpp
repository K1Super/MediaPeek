#include "presentation/render/ui_renderer.h"

#include <d2d1_1helper.h>
#include <d2d1helper.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <vector>

#include "presentation/design/resource_ids.h"
#include "presentation/design/context_menu.h"
#include "presentation/design/components/ui_components.h"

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
    homeTitleFormat_.Reset();
    homeTitleSmallFormat_.Reset();
    homeSubFormat_.Reset();
    toastFormat_.Reset();
    timeStartFormat_.Reset();
    timeEndFormat_.Reset();
    speedFormat_.Reset();
    speedBoldFormat_.Reset();
    menuFormat_.Reset();
    ellipsisSign_.Reset();
    barBrush_.Reset();
    hairlineBrush_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    closeHoverBrush_.Reset();
    videoBarLayer_.Reset();
    borderBrush_.Reset();
    borderInactiveBrush_.Reset();
    toastTextBrush_.Reset();
    darkTextBrush_.Reset();
    darkSecondaryBrush_.Reset();
    darkHairlineBrush_.Reset();
    darkDangerBrush_.Reset();
    videoTimeFormat_.Reset();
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
           hoverBrush_ && pressedBrush_ && closeHoverBrush_ && borderBrush_ &&
           borderInactiveBrush_ && toastTextBrush_ && darkTextBrush_ && darkSecondaryBrush_ &&
           darkHairlineBrush_ && darkDangerBrush_ && playGeometry_;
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
    barBrush_.Attach(CreateBrush(context_.Get(), kCanvasColor));
    hairlineBrush_.Attach(CreateBrush(context_.Get(), kHairlineColor));
    textBrush_.Attach(CreateBrush(context_.Get(), kTextColor));
    secondaryBrush_.Attach(CreateBrush(context_.Get(), kSecondaryTextColor));
    hoverBrush_.Attach(CreateBrush(context_.Get(), kHoverFillColor));
    pressedBrush_.Attach(CreateBrush(context_.Get(), kPressedFillColor));
    closeHoverBrush_.Attach(CreateBrush(context_.Get(), kDangerHoverColor));
    borderBrush_.Attach(CreateBrush(context_.Get(), kBorderColor));
    borderInactiveBrush_.Attach(CreateBrush(context_.Get(), kBorderInactiveColor));
    toastTextBrush_.Attach(CreateBrush(context_.Get(), kDarkTextColor, kDarkTextAlpha));
    darkTextBrush_.Attach(CreateBrush(context_.Get(), kDarkTextColor, kDarkTextAlpha));
    darkSecondaryBrush_.Attach(
        CreateBrush(context_.Get(), kDarkTextColor, kDarkSecondaryTextAlpha));
    darkHairlineBrush_.Attach(
        CreateBrush(context_.Get(), kDarkTextColor, kDarkHairlineAlpha));
    darkDangerBrush_.Attach(CreateBrush(context_.Get(), kDarkDangerColor));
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
    return barBrush_ && hairlineBrush_ && textBrush_ && secondaryBrush_ && hoverBrush_ &&
           pressedBrush_ && closeHoverBrush_ && borderBrush_ && borderInactiveBrush_ &&
           toastTextBrush_ && darkTextBrush_ && darkSecondaryBrush_ && darkHairlineBrush_ &&
           darkDangerBrush_ && playGeometry_;
}

void UiRenderer::CreateTextFormats() {
    titleFormat_.Reset();
    brandFormat_.Reset();
    homeTitleFormat_.Reset();
    homeTitleSmallFormat_.Reset();
    homeSubFormat_.Reset();
    toastFormat_.Reset();
    timeStartFormat_.Reset();
    timeEndFormat_.Reset();
    videoTimeFormat_.Reset();
    speedFormat_.Reset();
    menuFormat_.Reset();
    ellipsisSign_.Reset();
    if (!dwriteFactory_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontBodySmDip * scale, L"zh-CN", &titleFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     14.5f * scale, L"zh-CN", &brandFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontHeroDip * scale, L"zh-CN", &homeTitleFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontTitleDip * scale, L"zh-CN", &homeTitleSmallFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontBodySmDip * scale, L"zh-CN", &homeSubFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontCaptionDip * scale, L"zh-CN", &toastFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontCaptionDip * scale, L"zh-CN", &timeStartFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontCaptionDip * scale, L"zh-CN", &timeEndFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontCaptionDip * scale, L"zh-CN", &videoTimeFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontCaptionDip * scale, L"zh-CN", &speedFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontCaptionDip * scale, L"zh-CN", &speedBoldFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     kFontBodySmDip * scale, L"zh-CN", &menuFormat_);

    const auto configure = [](IDWriteTextFormat* format, DWRITE_TEXT_ALIGNMENT alignment) {
        if (format != nullptr) {
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetTextAlignment(alignment);
        }
    };
    configure(titleFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(brandFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(homeTitleFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(homeTitleSmallFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(homeSubFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(toastFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(timeStartFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(timeEndFormat_.Get(), DWRITE_TEXT_ALIGNMENT_TRAILING);
    configure(videoTimeFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(speedFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(speedBoldFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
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
        if (state.homeEmpty) {
            DrawHomeEmpty(state, layout, scale);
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

// 底部居中媒体索引：第几个 / 总数，与视频底栏同款暗场玻璃保证在任意画面上都可读。
void UiRenderer::DrawMediaCounter(const ChromePaintState& state, float scale) {
    if (state.counter.empty() || !toastFormat_ || !dwriteFactory_ || !toastTextBrush_) {
        return;
    }
    const float opacity = std::clamp(state.counterOpacity, 0.0f, 1.0f);
    if (opacity <= 0.01f) {
        return;
    }
    const float paddingX = kCounterPaddingXDip * scale;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> textLayout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            state.counter.c_str(), static_cast<UINT32>(state.counter.size()),
            toastFormat_.Get(), 320.0f * scale, kCounterHeightDip * scale,
            textLayout.GetAddressOf()))) {
        return;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(textLayout->GetMetrics(&metrics))) {
        return;
    }
    const float height = kCounterHeightDip * scale;
    const float width = std::max(kCounterMinWidthDip * scale, metrics.width + paddingX * 2.0f);
    const float bottom = state.height - state.bottomInset - kCounterBottomGapDip * scale;
    const float left = (state.width - width) * 0.5f;
    const D2D1_RECT_F pill = D2D1::RectF(left, bottom - height, left + width, bottom);

    // 媒体索引与视频底栏同款暗场玻璃。
    ui::DrawGlassPanel(context_.Get(), pill, kControlRadiusDip * scale, scale, opacity);
    toastTextBrush_->SetColor(D2D1::ColorF(kDarkTextColor, kDarkTextAlpha * opacity));
    const D2D1_RECT_F textRect =
        D2D1::RectF(pill.left + paddingX, pill.top, pill.right - paddingX, pill.bottom);
    context_->DrawText(state.counter.c_str(), static_cast<UINT32>(state.counter.size()),
                       toastFormat_.Get(), textRect, toastTextBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    // 恢复共享文字画刷基准色，避免淡出透明度残留到后续 Toast。
    toastTextBrush_->SetColor(D2D1::ColorF(kDarkTextColor, kDarkTextAlpha));
}

// 顶部居中 Toast：与视频底栏同款暗场玻璃，随状态时间线淡入淡出。
void UiRenderer::DrawStatusToast(const ChromePaintState& state, const ChromeLayout& layout,
                                 float scale) {
    if (state.status.empty() || state.statusOpacity <= 0.01f || !toastFormat_ ||
        !dwriteFactory_ || !toastTextBrush_) {
        return;
    }
    const float opacity = std::clamp(state.statusOpacity, 0.0f, 1.0f);
    const float paddingX = kToastPaddingXDip * scale;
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
    const float height = kToastHeightDip * scale;
    const float width = std::max(kToastMinWidthDip * scale, textWidth + paddingX * 2.0f);
    const float top = state.fullscreen ? kToastFullscreenTopDip * scale
                                       : layout.titleBar.bottom + kToastTopGapDip * scale;
    const float left = (state.width - width) * 0.5f;
    const D2D1_RECT_F toast = D2D1::RectF(left, top, left + width, top + height);

    // Toast 与视频底栏同款暗场玻璃。
    ui::DrawGlassPanel(context_.Get(), toast, kPanelRadiusDip * scale, scale, opacity);
    toastTextBrush_->SetColor(D2D1::ColorF(
        state.statusError ? kDarkDangerColor : kDarkTextColor,
        state.statusError ? opacity : kDarkTextAlpha * opacity));
    const D2D1_RECT_F textRect =
        D2D1::RectF(toast.left + paddingX, toast.top, toast.right - paddingX, toast.bottom);
    context_->DrawText(state.status.c_str(), static_cast<UINT32>(state.status.size()),
                       toastFormat_.Get(), textRect, toastTextBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    // 恢复共享文字画刷基准色，避免错误色或淡出透明度残留到后续计数/Toast。
    toastTextBrush_->SetColor(D2D1::ColorF(kDarkTextColor, kDarkTextAlpha));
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
            // 悬停方块固定 30 DIP，圆角 8，与标题栏其余控件保持同一令牌。
            const float side = kCaptionHoverSizeDip * scale;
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
                D2D1::RoundedRect(fill, kControlRadiusDip * scale, kControlRadiusDip * scale),
                brush);
        }
        const bool closeHover = button == ChromeButton::Close && highlighted;
        ID2D1Brush* glyph = closeHover ? barBrush_.Get() : textBrush_.Get();
        DrawCaptionGlyph(button, rect, glyph, state.maximized, scale);
    }
}

// 主页/空态：纯色基底之上只绘制两行静态文案，不提供任何按钮或命中区域。
void UiRenderer::DrawHomeEmpty(const ChromePaintState& state, const ChromeLayout& layout,
                               float scale) {
    if (!homeTitleFormat_ || !homeTitleSmallFormat_ || !homeSubFormat_ || !textBrush_ ||
        !secondaryBrush_) {
        return;
    }
    const float contentTop = layout.titleBar.bottom;
    const float contentHeight = std::max(1.0f, state.height - contentTop - state.bottomInset);
    const float centerY = contentTop + contentHeight * 0.53f;
    const bool wide = state.width >= 900.0f * scale;
    IDWriteTextFormat* titleFormat =
        wide ? homeTitleFormat_.Get() : homeTitleSmallFormat_.Get();
    const float titleHeight = (wide ? kFontHeroDip : kFontTitleDip) * scale * 1.4f;
    const float subHeight = kFontBodySmDip * scale * 1.6f;
    const float gap = 8.0f * scale;
    const float totalHeight = titleHeight + gap + subHeight;
    const float left = kContentMarginDip * scale;
    const float right = std::max(left + 1.0f, state.width - kContentMarginDip * scale);
    const float top = centerY - totalHeight * 0.5f;
    const D2D1_RECT_F titleRect = D2D1::RectF(left, top, right, top + titleHeight);
    const D2D1_RECT_F subRect =
        D2D1::RectF(left, titleRect.bottom + gap, right, titleRect.bottom + gap + subHeight);
    const wchar_t* title = L"把照片、视频与音乐拖到这里";
    const wchar_t* subtitle = L"或按 Ctrl+O 打开文件 · Ctrl+Shift+O 打开文件夹";
    context_->DrawText(title, static_cast<UINT32>(wcslen(title)), titleFormat, titleRect,
                       textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
    context_->DrawText(subtitle, static_cast<UINT32>(wcslen(subtitle)), homeSubFormat_.Get(),
                       subRect, secondaryBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                       DWRITE_MEASURING_MODE_NATURAL);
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

// 自绘右键菜单：与视频底栏同款暗场玻璃，悬停以白 12% 底色表达。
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
    const float panelRadius = kPanelRadiusDip * scale;
    const float itemRadius = kControlRadiusDip * scale;
    // 右键菜单与视频底栏同款暗场玻璃。
    ui::DrawGlassPanel(context_.Get(), layout.panel, panelRadius, scale);

    for (int slot = 0; slot < layout.visibleCount; ++slot) {
        const int index = layout.visibleIndices[slot];
        const MediaContextMenuItem& item = kMediaContextMenuItems[index];
        const D2D1_RECT_F& row = layout.items[index];
        if (item.separator) {
            const float centerY = (row.top + row.bottom) * 0.5f;
            context_->DrawLine(D2D1::Point2F(row.left + 4.0f * scale, centerY),
                               D2D1::Point2F(row.right - 4.0f * scale, centerY),
                               darkHairlineBrush_.Get(), 1.0f);
            continue;
        }
        const bool highlighted =
            state.contextMenuHover == index || state.contextMenuPressed == index;
        if (highlighted) {
            ui::DrawHoverFill(context_.Get(), row, itemRadius, kDarkTextColor,
                              state.contextMenuPressed == index ? kDarkPressedFillAlpha
                                                                : kDarkHoverFillAlpha);
        }
        const wchar_t* label = item.label;
        ID2D1Brush* inkBrush = item.danger ? darkDangerBrush_.Get() : darkTextBrush_.Get();
        const D2D1_RECT_F textRect = D2D1::RectF(row.left + 12.0f * scale, row.top,
                                                 row.right - 10.0f * scale, row.bottom);
        context_->DrawText(label, static_cast<UINT32>(wcslen(label)), menuFormat_.Get(), textRect,
                           inkBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
}

// 文件属性面板：与视频底栏同款暗场玻璃卡片，只读展示，点击空白或 Esc 由窗口层关闭。
void UiRenderer::DrawPropertyPanel(const ChromePaintState& state, float scale) {
    if (!titleFormat_ || !menuFormat_ || !darkTextBrush_ || !darkSecondaryBrush_ ||
        !darkHairlineBrush_) {
        return;
    }
    const PropertyPanelLayout layout = ComputePropertyPanelLayout(
        static_cast<int>(state.propertyPanelRows.size()), state.width, state.height, scale);
    if (!layout.visible) {
        return;
    }
    context_->SetTransform(D2D1::Matrix3x2F::Identity());
    const float panelRadius = kPanelRadiusDip * scale;
    ui::DrawGlassPanel(context_.Get(), layout.panel, panelRadius, scale);

    context_->DrawText(L"属性", 2, titleFormat_.Get(), layout.title, darkTextBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    const float lineY = layout.title.bottom + 4.0f * scale;
    context_->DrawLine(
        D2D1::Point2F(layout.panel.left + 22.0f * scale, lineY),
        D2D1::Point2F(layout.panel.right - 22.0f * scale, lineY), darkHairlineBrush_.Get(),
        1.0f);

    for (int index = 0; index < layout.rowCount; ++index) {
        const PropertyPanelRow& row = state.propertyPanelRows[static_cast<size_t>(index)];
        context_->DrawText(row.label.c_str(), static_cast<UINT32>(row.label.size()),
                           menuFormat_.Get(), layout.labels[index], darkSecondaryBrush_.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        context_->DrawText(row.value.c_str(), static_cast<UINT32>(row.value.size()),
                           menuFormat_.Get(), layout.values[index], darkTextBrush_.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
}

}  // namespace mediapeek
