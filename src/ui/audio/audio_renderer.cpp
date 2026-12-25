#include "ui/audio/audio_renderer.h"

#include <shlwapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "presentation/design/components/ui_components.h"
#include "presentation/design/edit_icons.h"
#include "presentation/design/media_icons.h"
#include "presentation/design/resource_ids.h"
#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

D2D1_POINT_2F Center(const D2D1_RECT_F& rect) {
    return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
}

}  // namespace

bool AudioRenderer::Initialize(ID2D1DeviceContext* context, HINSTANCE instance) {
    context_ = context;
    instance_ = instance;
    if (context_ == nullptr) {
        return false;
    }
    if (!CreateDeviceResources()) {
        Shutdown();
        return false;
    }
    LoadDefaultCover();
    const HRESULT created = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()));
    if (FAILED(created)) {
        Shutdown();
        return false;
    }
    CreateTextFormats();
    return Ready();
}

bool AudioRenderer::LoadDefaultCover() {
    defaultCover_.Reset();
    if (instance_ == nullptr || context_ == nullptr) {
        return false;
    }
    const HRSRC info =
        FindResourceW(instance_, MAKEINTRESOURCEW(IDR_MEDIAPEEK_DEFAULT_COVER), RT_RCDATA);
    if (info == nullptr) {
        return false;
    }
    const HGLOBAL handle = LoadResource(instance_, info);
    const void* data = handle != nullptr ? LockResource(handle) : nullptr;
    const DWORD size = SizeofResource(instance_, info);
    if (data == nullptr || size == 0) {
        return false;
    }
    Microsoft::WRL::ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(static_cast<const BYTE*>(data), size));
    if (!stream) {
        return false;
    }
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wicFactory)))) {
        return false;
    }
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wicFactory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                   WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return false;
    }
    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(wicFactory->CreateFormatConverter(&converter)) ||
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
                                            properties, &defaultCover_));
}

void AudioRenderer::Shutdown() {
    queueRenderer_.Reset();
    playGeometry_.Reset();
    titleFormat_.Reset();
    titleNarrowFormat_.Reset();
    artistFormat_.Reset();
    smallFormat_.Reset();
    tinyFormat_.Reset();
    timeStartFormat_.Reset();
    timeEndFormat_.Reset();
    emptyTitleFormat_.Reset();
    emptySubtitleFormat_.Reset();
    buttonFormat_.Reset();
    hintFormat_.Reset();
    queueTitleFormat_.Reset();
    queueTitleBoldFormat_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    mutedBrush_.Reset();
    hairlineBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    surfaceBrush_.Reset();
    borderBrush_.Reset();
    progressBrush_.Reset();
    trackBrush_.Reset();
    dangerBrush_.Reset();
    iconBrush_.Reset();
    primaryButtonBrush_.Reset();
    primaryHoverBrush_.Reset();
    primaryPressedBrush_.Reset();
    secondaryHoverBrush_.Reset();
    darkInkBrush_.Reset();
    darkMutedBrush_.Reset();
    darkHoverBrush_.Reset();
    darkPressedBrush_.Reset();
    darkHairlineBrush_.Reset();
    darkGlassFillBrush_.Reset();
    darkGlassBorderBrush_.Reset();
    defaultCover_.Reset();
    dwriteFactory_.Reset();
    context_ = nullptr;
    instance_ = nullptr;
}

void AudioRenderer::SetDpiScale(float dpiScale) {
    dpiScale_ = std::max(1.0f, dpiScale);
    CreateTextFormats();
}

bool AudioRenderer::CreateDeviceResources() {
    const auto create = [this](uint32_t color,
                               Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& brush) {
        return SUCCEEDED(context_->CreateSolidColorBrush(D2D1::ColorF(color), &brush));
    };
    const auto createAlpha = [this](uint32_t color, float alpha,
                                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& brush) {
        return SUCCEEDED(context_->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush));
    };
    if (!create(kTextColor, textBrush_) || !create(kSecondaryTextColor, secondaryBrush_) ||
        !create(kMutedTextColor, mutedBrush_) || !create(kHairlineColor, hairlineBrush_) ||
        !create(kHoverFillColor, hoverBrush_) || !create(kPressedFillColor, pressedBrush_) ||
        !create(kCanvasColor, surfaceBrush_) || !create(kBorderColor, borderBrush_) ||
        !create(kTextColor, progressBrush_) || !create(kTrackColor, trackBrush_) ||
        !create(kDangerColor, dangerBrush_) || !create(kTextColor, iconBrush_) ||
        !create(kButtonPrimaryColor, primaryButtonBrush_) ||
        !create(kButtonPrimaryHoverColor, primaryHoverBrush_) ||
        !create(kButtonPrimaryPressedColor, primaryPressedBrush_) ||
        !create(kButtonSecondaryHoverColor, secondaryHoverBrush_) ||
        !createAlpha(kDarkTextColor, kDarkTextAlpha, darkInkBrush_) ||
        !createAlpha(kDarkTextColor, kDarkMutedTextAlpha, darkMutedBrush_) ||
        !createAlpha(kDarkTextColor, kDarkHoverFillAlpha, darkHoverBrush_) ||
        !createAlpha(kDarkTextColor, kDarkPressedFillAlpha, darkPressedBrush_) ||
        !createAlpha(kDarkTextColor, kDarkHairlineAlpha, darkHairlineBrush_) ||
        !createAlpha(kDarkGlassFillColor, kDarkGlassFillAlpha, darkGlassFillBrush_) ||
        !createAlpha(kDarkTextColor, kDarkGlassBorderAlpha, darkGlassBorderBrush_)) {
        return false;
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
    return true;
}

void AudioRenderer::CreateTextFormats() {
    queueRenderer_.Reset();
    titleFormat_.Reset();
    titleNarrowFormat_.Reset();
    artistFormat_.Reset();
    smallFormat_.Reset();
    tinyFormat_.Reset();
    timeStartFormat_.Reset();
    timeEndFormat_.Reset();
    emptyTitleFormat_.Reset();
    emptySubtitleFormat_.Reset();
    buttonFormat_.Reset();
    hintFormat_.Reset();
    queueTitleFormat_.Reset();
    queueTitleBoldFormat_.Reset();
    if (!dwriteFactory_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    const auto create = [this, scale](float size, DWRITE_FONT_WEIGHT weight,
                                      Microsoft::WRL::ComPtr<IDWriteTextFormat>& format,
                                      DWRITE_WORD_WRAPPING wrapping) {
        if (FAILED(dwriteFactory_->CreateTextFormat(
                L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, size * scale, L"zh-CN", &format))) {
            return false;
        }
        format->SetWordWrapping(wrapping);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        return true;
    };
    if (!create(30.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat_,
                DWRITE_WORD_WRAPPING_WRAP) ||
        !create(24.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleNarrowFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(16.0f, DWRITE_FONT_WEIGHT_NORMAL, artistFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(12.5f, DWRITE_FONT_WEIGHT_NORMAL, smallFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(11.5f, DWRITE_FONT_WEIGHT_NORMAL, tinyFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(12.0f, DWRITE_FONT_WEIGHT_NORMAL, timeStartFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(12.0f, DWRITE_FONT_WEIGHT_NORMAL, timeEndFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, emptyTitleFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(12.5f, DWRITE_FONT_WEIGHT_NORMAL, emptySubtitleFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(12.5f, DWRITE_FONT_WEIGHT_NORMAL, buttonFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(12.0f, DWRITE_FONT_WEIGHT_NORMAL, hintFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(13.0f, DWRITE_FONT_WEIGHT_NORMAL, queueTitleFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !create(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, queueTitleBoldFormat_,
                DWRITE_WORD_WRAPPING_NO_WRAP)) {
        return;
    }
    titleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    titleNarrowFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    artistFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    smallFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    tinyFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    timeStartFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    timeEndFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    emptyTitleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    emptySubtitleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    buttonFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    buttonFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    queueTitleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    queueTitleBoldFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
}

bool AudioRenderer::Ready() const {
    return context_ != nullptr && textBrush_ && secondaryBrush_ && mutedBrush_ &&
           hairlineBrush_ && hoverBrush_ && pressedBrush_ && surfaceBrush_ && borderBrush_ &&
           progressBrush_ && trackBrush_ && dangerBrush_ && iconBrush_ &&
           primaryButtonBrush_ && primaryHoverBrush_ && primaryPressedBrush_ &&
           secondaryHoverBrush_ && darkInkBrush_ && darkMutedBrush_ && darkHoverBrush_ &&
           darkPressedBrush_ && darkHairlineBrush_ && darkGlassFillBrush_ &&
           darkGlassBorderBrush_ && titleFormat_ &&
           titleNarrowFormat_ && artistFormat_ &&
           smallFormat_ && tinyFormat_ && timeStartFormat_ && timeEndFormat_ &&
           emptyTitleFormat_ && emptySubtitleFormat_ && buttonFormat_ && hintFormat_ &&
           queueTitleFormat_ && queueTitleBoldFormat_;
}

void AudioRenderer::DrawCenteredText(const std::wstring& text, IDWriteTextFormat* format,
                                     const D2D1_RECT_F& rect, ID2D1Brush* brush) {
    if (text.empty() || format == nullptr || context_ == nullptr) {
        return;
    }
    context_->DrawText(text.c_str(), static_cast<UINT32>(text.size()), format, rect, brush,
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

bool AudioRenderer::Draw(const AudioRenderState& state) {
    if (!Ready() || state.width <= 0.0f || state.height <= 0.0f) {
        return false;
    }
    const float scale = std::max(1.0f, state.dpiScale);
    context_->SetTransform(D2D1::Matrix3x2F::Identity());
    if (!state.layout.visible) {
        return true;
    }
    if (!state.layout.hasTrack) {
        DrawEmptyState(state, scale);
    } else {
        DrawTrack(state, scale);
        if (state.volumePopup) {
            DrawVolumePopup(state, scale);
        }
    }
    if (state.showDefaultPlayerPrompt) {
        DrawDefaultPlayerPrompt(state, scale);
    }
    if (state.queuePanelAnim > 0.001f) {
        DrawQueuePanel(state, scale);
    }
    DrawHoverHint(state, scale);
    return true;
}

void AudioRenderer::DrawActionButton(const D2D1_RECT_F& rect, const std::wstring& text,
                                     float scale, bool primary, bool hovered, bool pressed) {
    if (rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float radius = kControlRadiusDip * scale;
    const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, radius, radius);
    if (primary) {
        context_->FillRoundedRectangle(
            rounded, pressed   ? primaryPressedBrush_.Get()
                     : hovered ? primaryHoverBrush_.Get()
                               : primaryButtonBrush_.Get());
    } else {
        context_->FillRoundedRectangle(
            rounded, pressed   ? pressedBrush_.Get()
                     : hovered ? secondaryHoverBrush_.Get()
                               : surfaceBrush_.Get());
        context_->DrawRoundedRectangle(rounded, borderBrush_.Get(), 1.0f);
    }
    DrawCenteredText(text, buttonFormat_.Get(), rect, textBrush_.Get());
}

void AudioRenderer::DrawEmptyState(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    DrawCenteredText(L"把音乐拖到这里", emptyTitleFormat_.Get(), layout.emptyTitle,
                     textBrush_.Get());
    DrawCenteredText(L"或将音乐文件夹拖入窗口", emptySubtitleFormat_.Get(),
                     layout.emptySubtitle, secondaryBrush_.Get());
    if (!state.errorText.empty() && layout.emptyError.bottom > layout.emptyError.top) {
        DrawCenteredText(state.errorText, emptySubtitleFormat_.Get(), layout.emptyError,
                         dangerBrush_.Get());
    }
    const bool hovered = state.hover == AudioHit::EmptyOpenFolder;
    const bool pressed = state.pressed == AudioHit::EmptyOpenFolder;
    DrawActionButton(layout.emptyAction, L"打开文件夹", scale, true, hovered, pressed);
}

void AudioRenderer::DrawTrack(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    DrawCover(state, scale);

    const bool errorState = state.state == AudioPlaybackState::Error ||
                            state.state == AudioPlaybackState::OutputUnavailable;
    const bool deleting = state.state == AudioPlaybackState::Deleting ||
                          state.state == AudioPlaybackState::AwaitingDeleteConfirm;

    IDWriteTextFormat* titleFormat =
        layout.narrow ? titleNarrowFormat_.Get() : titleFormat_.Get();
    titleFormat->SetTextAlignment(layout.narrow ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                : DWRITE_TEXT_ALIGNMENT_LEADING);
    artistFormat_->SetTextAlignment(layout.narrow ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                  : DWRITE_TEXT_ALIGNMENT_LEADING);
    smallFormat_->SetTextAlignment(layout.narrow ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                 : DWRITE_TEXT_ALIGNMENT_LEADING);
    tinyFormat_->SetTextAlignment(layout.narrow ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                : DWRITE_TEXT_ALIGNMENT_LEADING);

    if (deleting) {
        DrawCenteredText(L"正在删除…", titleFormat, layout.title, textBrush_.Get());
    } else if (!errorState) {
        DrawCenteredText(state.title, titleFormat, layout.title, textBrush_.Get());
    }
    if (!errorState) {
        DrawCenteredText(state.artist, artistFormat_.Get(), layout.artist,
                         secondaryBrush_.Get());
        DrawCenteredText(state.album, smallFormat_.Get(), layout.album, mutedBrush_.Get());
        DrawCenteredText(state.format, tinyFormat_.Get(), layout.format, mutedBrush_.Get());
    }

    if (errorState) {
        DrawErrorState(state, scale);
    } else if (!deleting) {
        DrawProgress(state, scale);
    }
    DrawControls(state, scale);
}

void AudioRenderer::DrawCover(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    if (layout.coverSize <= 0.0f) {
        return;
    }
    // 当前曲目有嵌入封面时优先显示，否则使用内置默认封面，左侧封面位始终存在。
    ID2D1Bitmap1* bitmap = state.cover != nullptr ? state.cover : defaultCover_.Get();
    if (bitmap == nullptr) {
        return;
    }
    const D2D1_SIZE_U size = bitmap->GetPixelSize();
    if (size.width == 0 || size.height == 0) {
        return;
    }
    const float coverWidth = static_cast<float>(size.width);
    const float coverHeight = static_cast<float>(size.height);
    const float ratio =
        std::min(layout.coverSize / coverWidth, layout.coverSize / coverHeight);
    const float width = coverWidth * ratio;
    const float height = coverHeight * ratio;
    const D2D1_POINT_2F center = Center(layout.cover);
    const D2D1_RECT_F destination = D2D1::RectF(center.x - width * 0.5f,
                                                center.y - height * 0.5f,
                                                center.x + width * 0.5f,
                                                center.y + height * 0.5f);
    context_->PushAxisAlignedClip(layout.cover, D2D1_ANTIALIAS_MODE_ALIASED);
    context_->DrawBitmap(bitmap, destination, 1.0f,
                         D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    context_->PopAxisAlignedClip();
    context_->DrawRectangle(layout.cover, hairlineBrush_.Get(), 1.0f);
    (void)scale;
}

void AudioRenderer::DrawProgress(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    const bool interactive = state.state == AudioPlaybackState::Playing ||
                             state.state == AudioPlaybackState::Paused ||
                             state.state == AudioPlaybackState::Idle;
    const bool active = interactive && (state.hover == AudioHit::SeekBar || state.seeking ||
                                        state.pressed == AudioHit::SeekBar);
    const float ratio = std::clamp(state.seeking ? state.seekProgress : state.progress,
                                   0.0f, 1.0f);
    const float trackHeight = (active ? 4.0f : 3.0f) * scale;
    const float trackRadius = trackHeight * 0.5f;
    const float centerY = (layout.progressLine.top + layout.progressLine.bottom) * 0.5f;
    const float left = layout.progressLine.left;
    const float right = layout.progressLine.right;
    const D2D1_RECT_F track =
        D2D1::RectF(left, centerY - trackRadius, right, centerY + trackRadius);
    context_->FillRoundedRectangle(
        D2D1::RoundedRect(track, trackRadius, trackRadius), trackBrush_.Get());
    const float filledRight = left + (right - left) * ratio;
    if (filledRight > left) {
        context_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(left, track.top, filledRight, track.bottom),
                              trackRadius, trackRadius),
            progressBrush_.Get());
    }
    // 滑块与视频播放条共用圆形圆点样式。
    const float knobRadius = (active ? 5.4f : 4.6f) * scale;
    context_->FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(filledRight, centerY), knobRadius, knobRadius),
        progressBrush_.Get());

    timeStartFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    context_->DrawText(state.positionText.c_str(),
                       static_cast<UINT32>(state.positionText.size()),
                       timeStartFormat_.Get(), layout.positionText, mutedBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    context_->DrawText(state.durationText.c_str(),
                       static_cast<UINT32>(state.durationText.size()),
                       timeEndFormat_.Get(), layout.durationText, mutedBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

void AudioRenderer::FillControl(const D2D1_RECT_F& rect, float scale, AudioHit hit,
                                const AudioRenderState& state, bool enabled) {
    if (!enabled) {
        return;
    }
    const bool pressed = state.pressed == hit;
    const bool hovered = state.hover == hit;
    if (!pressed && !hovered) {
        return;
    }
    // 暗场玻璃控件栏内：与视频底栏一致，悬停白 12%、按下/展开白 18%，复用常驻画刷。
    edit_icons::DrawHoverFill(context_, rect, scale,
                              pressed ? darkPressedBrush_.Get() : darkHoverBrush_.Get(), true);
}

void AudioRenderer::DrawControls(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    const bool deleting = state.state == AudioPlaybackState::Deleting ||
                          state.state == AudioPlaybackState::AwaitingDeleteConfirm;
    const bool errorState = state.state == AudioPlaybackState::Error ||
                            state.state == AudioPlaybackState::OutputUnavailable;
    const bool enabled = !deleting && layout.hasTrack;
    const bool previousEnabled = enabled && state.canPrevious;
    const bool nextEnabled = enabled && state.canNext;
    const bool playModeEnabled = enabled && !errorState;
    const bool volumeEnabled = enabled;

    // 玻璃控件栏：与视频底栏同款暗场玻璃（0x1A1A1C 46% + 白 8% 描边）。
    if (layout.controlBar.right > layout.controlBar.left) {
        ui::DrawGlassPanel(context_, layout.controlBar, kPanelRadiusDip * scale, scale, 1.0f,
                           darkGlassFillBrush_.Get(), darkGlassBorderBrush_.Get());
        const float dividerX = (layout.next.right + layout.playMode.left) * 0.5f;
        const float centerY = (layout.controlBar.top + layout.controlBar.bottom) * 0.5f;
        context_->DrawLine(D2D1::Point2F(dividerX, centerY - 8.0f * scale),
                           D2D1::Point2F(dividerX, centerY + 8.0f * scale),
                           darkHairlineBrush_.Get(), kStrokeHairlineDip * scale);
    }

    const D2D1_COLOR_F enabledInk = D2D1::ColorF(kDarkTextColor, kDarkTextAlpha);
    const D2D1_COLOR_F disabledInk = D2D1::ColorF(kDarkTextColor, kDarkMutedTextAlpha);
    iconBrush_->SetColor(previousEnabled ? enabledInk : disabledInk);
    FillControl(layout.previous, scale, AudioHit::Previous, state, previousEnabled);
    media_icons::DrawPrevious(context_, layout.previous, scale, iconBrush_.Get(),
                              playGeometry_.Get());

    iconBrush_->SetColor(enabled ? enabledInk : disabledInk);
    FillControl(layout.play, scale, AudioHit::PlayPause, state, enabled);
    if (state.state == AudioPlaybackState::Playing) {
        media_icons::DrawPause(context_, layout.play, scale, iconBrush_.Get());
    } else {
        media_icons::DrawPlay(context_, layout.play, scale, iconBrush_.Get(),
                              playGeometry_.Get());
    }

    iconBrush_->SetColor(nextEnabled ? enabledInk : disabledInk);
    FillControl(layout.next, scale, AudioHit::Next, state, nextEnabled);
    media_icons::DrawNext(context_, layout.next, scale, iconBrush_.Get(),
                          playGeometry_.Get());

    // 播放模式单按钮三态循环：与其余控制按钮同色，仅以图标形状区分模式。
    iconBrush_->SetColor(playModeEnabled ? enabledInk : disabledInk);
    FillControl(layout.playMode, scale, AudioHit::PlayMode, state, playModeEnabled);
    const media_icons::PlayModeGlyph playModeGlyph =
        state.playMode == AudioPlayMode::Shuffle
            ? media_icons::PlayModeGlyph::Shuffle
            : (state.playMode == AudioPlayMode::Single
                   ? media_icons::PlayModeGlyph::Single
                   : media_icons::PlayModeGlyph::Loop);
    media_icons::DrawPlayModeGlyph(context_, layout.playMode, scale, iconBrush_.Get(),
                                   playModeGlyph, state.playModeAnim);

    const bool queueEnabled = enabled && state.state != AudioPlaybackState::OutputUnavailable;
    if (queueEnabled && state.queuePanelOpen) {
        edit_icons::DrawHoverFill(context_, layout.queue, scale, darkPressedBrush_.Get(), true);
    }
    FillControl(layout.queue, scale, AudioHit::Queue, state, queueEnabled);
    iconBrush_->SetColor(queueEnabled ? enabledInk : disabledInk);
    media_icons::DrawQueue(context_, layout.queue, scale, iconBrush_.Get());

    iconBrush_->SetColor(volumeEnabled ? enabledInk : disabledInk);
    if (volumeEnabled && state.volumePopup) {
        // 弹层展开期间音量键保持激活底色，建立按钮与弹层的归属关系。
        edit_icons::DrawHoverFill(context_, layout.volume, scale, darkPressedBrush_.Get(), true);
    }
    FillControl(layout.volume, scale, AudioHit::Volume, state, volumeEnabled);
    edit_icons::DrawVolumeGlyph(context_, layout.volume, scale, iconBrush_.Get(),
                                state.muted || state.volume <= 0.5);
}

void AudioRenderer::DrawVolumePopup(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    if (layout.volumePopup.right <= layout.volumePopup.left) {
        return;
    }
    const float ratio = std::clamp(static_cast<float>(state.volume / 100.0), 0.0f, 1.0f);
    const float emphasis =
        (state.hover == AudioHit::VolumeSlider || state.pressed == AudioHit::VolumeSlider)
            ? 1.0f
            : 0.0f;
    // 与视频播放条音量弹层共用同一绘制实现：暗场玻璃面 + 竖直音量轨。
    ui::DrawVolumePopup(context_, layout.volumePopup, layout.volumeTrack, ratio, scale,
                        state.volumePopupAnim, emphasis);
}

void AudioRenderer::DrawErrorState(const AudioRenderState& state, float scale) {
    const AudioLayout& layout = state.layout;
    IDWriteTextFormat* titleFormat =
        layout.narrow ? titleNarrowFormat_.Get() : titleFormat_.Get();
    titleFormat->SetTextAlignment(layout.narrow ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                : DWRITE_TEXT_ALIGNMENT_LEADING);
    DrawCenteredText(L"无法播放", titleFormat, layout.title, textBrush_.Get());
    DrawCenteredText(state.errorText, smallFormat_.Get(), layout.errorReason,
                     dangerBrush_.Get());
    const bool retryHovered = state.hover == AudioHit::Retry;
    const bool retryPressed = state.pressed == AudioHit::Retry;
    DrawActionButton(layout.retry, L"重试", scale, true, retryHovered, retryPressed);
    if (state.canNext) {
        const bool nextHovered = state.hover == AudioHit::NextTrack;
        const bool nextPressed = state.pressed == AudioHit::NextTrack;
        DrawActionButton(layout.nextTrack, L"下一首", scale, false, nextHovered, nextPressed);
    }
}

float AudioRenderer::MeasureTextWidth(const std::wstring& text, IDWriteTextFormat* format) {
    if (!dwriteFactory_ || format == nullptr || text.empty()) {
        return 0.0f;
    }
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            text.c_str(), static_cast<UINT32>(text.size()), format, 10000.0f, 10000.0f,
            &layout)) ||
        layout == nullptr) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) {
        return 0.0f;
    }
    return metrics.widthIncludingTrailingWhitespace;
}

void AudioRenderer::DrawDefaultPlayerPrompt(const AudioRenderState& state, float scale) {
    const D2D1_RECT_F rect = state.layout.defaultPlayerLine;
    if (rect.right <= rect.left || rect.bottom <= rect.top || hintFormat_ == nullptr ||
        buttonFormat_ == nullptr) {
        return;
    }
    const std::wstring prefix = L"尚未设为默认播放器 · ";
    const std::wstring action = L"设为默认";
    const float prefixWidth = MeasureTextWidth(prefix, hintFormat_.Get());
    const float actionWidth =
        std::max(52.0f * scale, MeasureTextWidth(action, buttonFormat_.Get()) + 20.0f * scale);
    const float gap = 4.0f * scale;
    const float totalWidth = prefixWidth + gap + actionWidth;
    const float startX = state.layout.narrow ? (rect.left + rect.right - totalWidth) * 0.5f
                                             : rect.left;
    const D2D1_RECT_F prefixRect =
        D2D1::RectF(startX, rect.top, startX + prefixWidth, rect.bottom);
    const D2D1_RECT_F actionRect =
        D2D1::RectF(startX + prefixWidth + gap, rect.top,
                    startX + prefixWidth + gap + actionWidth, rect.bottom);
    context_->DrawText(prefix.c_str(), static_cast<UINT32>(prefix.size()),
                       hintFormat_.Get(), prefixRect, mutedBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    const bool hovered = state.hover == AudioHit::DefaultPlayerLink;
    const bool pressed = state.pressed == AudioHit::DefaultPlayerLink;
    DrawActionButton(actionRect, action, scale, false, hovered, pressed);
}

void AudioRenderer::DrawQueuePanel(const AudioRenderState& state, float scale) {
    if (state.queue == nullptr || queueTitleFormat_ == nullptr ||
        queueTitleBoldFormat_ == nullptr || smallFormat_ == nullptr) {
        return;
    }
    const float progress = std::clamp(state.queuePanelAnim, 0.0f, 1.0f);
    if (progress <= 0.001f) {
        return;
    }
    const AudioQueuePanelLayout panel =
        ComputeAudioQueuePanelLayout(state.width, state.height, state.dpiScale);
    if (!panel.visible) {
        return;
    }
    // 自左侧滑入并同步淡入；收起沿同一曲线反向滑出淡出，命中区域由 Controller 按同一偏移换算。
    const float eased = EaseAudioQueueMotion(progress);
    const bool transitioning = progress < 0.999f;
    // 队列面板与视频底栏同款暗场玻璃，内部文字与悬停底色同步切换为浅色墨色。
    ID2D1Brush* brushes[] = {darkInkBrush_.Get(), darkMutedBrush_.Get(), darkHoverBrush_.Get(),
                             darkPressedBrush_.Get()};
    float previousOpacities[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    if (transitioning) {
        for (int index = 0; index < 4; ++index) {
            previousOpacities[index] = brushes[index]->GetOpacity();
            brushes[index]->SetOpacity(previousOpacities[index] * eased);
        }
    }
    AudioQueueDrawResources resources;
    resources.context = context_;
    resources.dwriteFactory = dwriteFactory_.Get();
    resources.titleFormat = queueTitleFormat_.Get();
    resources.titleBoldFormat = queueTitleBoldFormat_.Get();
    resources.smallFormat = smallFormat_.Get();
    resources.inkBrush = darkInkBrush_.Get();
    resources.mutedBrush = darkMutedBrush_.Get();
    resources.hoverBrush = darkHoverBrush_.Get();
    resources.pressedBrush = darkPressedBrush_.Get();
    resources.glassFillBrush = darkGlassFillBrush_.Get();
    resources.glassBorderBrush = darkGlassBorderBrush_.Get();
    resources.scale = scale;
    queueRenderer_.Draw(resources, *state.queue, state.queueSelected, state.queueHoverRow,
                        state.queuePressedRow, state.queueScrollPx, progress, state.width,
                        state.height);
    if (transitioning) {
        for (int index = 0; index < 4; ++index) {
            brushes[index]->SetOpacity(previousOpacities[index]);
        }
    }
}

void AudioRenderer::DrawHoverHint(const AudioRenderState& state, float scale) {
    if (!state.hintVisible || state.hintTarget < 0) {
        return;
    }
    const AudioHit hit = static_cast<AudioHit>(state.hintTarget);
    const D2D1_RECT_F* anchor = nullptr;
    const wchar_t* label = nullptr;
    switch (hit) {
        case AudioHit::PlayPause:
            anchor = &state.layout.play;
            label = state.state == AudioPlaybackState::Playing ? L"暂停" : L"播放";
            break;
        case AudioHit::Previous:
            anchor = &state.layout.previous;
            label = L"上一首";
            break;
        case AudioHit::Next:
            anchor = &state.layout.next;
            label = L"下一首";
            break;
        case AudioHit::PlayMode:
            anchor = &state.layout.playMode;
            label = AudioPlayModeLabel(state.playMode);
            break;
        case AudioHit::Queue:
            anchor = &state.layout.queue;
            label = L"播放队列";
            break;
        case AudioHit::DefaultPlayerLink:
            anchor = &state.layout.defaultPlayerLine;
            label = L"设为默认播放器";
            break;
        case AudioHit::Volume:
            if (!state.volumePopup) {
                anchor = &state.layout.volume;
                label = L"音量";
            }
            break;
        case AudioHit::EmptyOpenFolder:
            anchor = &state.layout.emptyAction;
            label = L"打开文件夹";
            break;
        case AudioHit::Retry:
            anchor = &state.layout.retry;
            label = L"重试";
            break;
        case AudioHit::NextTrack:
            anchor = &state.layout.nextTrack;
            label = L"下一首";
            break;
        default:
            break;
    }
    if (anchor == nullptr || label == nullptr) {
        return;
    }
    // 提示气泡与全站同款：暗场玻璃填充 + 白 8% 描边 + 白字。
    ui::DrawTooltip(context_, D2D1::RectF(0.0f, 0.0f, state.width, state.height), *anchor, label,
                    scale, hintFormat_.Get(), ui::TooltipPlacement::Above);
}

}  // namespace mediapeek
