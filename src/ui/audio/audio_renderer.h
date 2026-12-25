#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>

#include "domain/audio/audio_engine.h"
#include "domain/audio/audio_queue.h"
#include "presentation/design/audio_layout.h"
#include "ui/audio/audio_queue_renderer.h"

namespace mediapeek {

struct AudioRenderState {
    float width = 0.0f;
    float height = 0.0f;
    float dpiScale = 1.0f;
    AudioLayout layout;
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring format;
    std::wstring positionText;
    std::wstring durationText;
    std::wstring errorText;
    float progress = 0.0f;
    double volume = 100.0;
    bool muted = false;
    AudioPlayMode playMode = AudioPlayMode::Loop;
    float playModeAnim = 1.0f;
    AudioPlaybackState state = AudioPlaybackState::Empty;
    // 当前曲目嵌入封面；为空时绘制内置默认封面。
    ID2D1Bitmap1* cover = nullptr;
    AudioHit hover = AudioHit::None;
    AudioHit pressed = AudioHit::None;
    bool seeking = false;
    float seekProgress = 0.0f;
    bool canNext = true;
    bool canPrevious = true;
    bool volumePopup = false;
    float volumePopupAnim = 1.0f;
    bool volumeDragging = false;
    bool hintVisible = false;
    int hintTarget = -1;
    bool showDefaultPlayerPrompt = false;
    bool queuePanelOpen = false;
    float queuePanelAnim = 0.0f;
    const AudioQueue* queue = nullptr;
    size_t queueSelected = 0;
    float queueScrollPx = 0.0f;
    int queueHoverRow = -1;
    int queuePressedRow = -1;
};

// 音频界面 D2D 绘制：纯白画布、灰阶文字、无阴影/渐变，全部控件使用原创单色路径。
class AudioRenderer {
public:
    bool Initialize(ID2D1DeviceContext* context, HINSTANCE instance);
    void Shutdown();
    void SetDpiScale(float dpiScale);
    bool Ready() const;
    bool Draw(const AudioRenderState& state);

private:
    bool CreateDeviceResources();
    bool LoadDefaultCover();
    void CreateTextFormats();
    void DrawEmptyState(const AudioRenderState& state, float scale);
    void DrawTrack(const AudioRenderState& state, float scale);
    void DrawCover(const AudioRenderState& state, float scale);
    void DrawProgress(const AudioRenderState& state, float scale);
    void DrawControls(const AudioRenderState& state, float scale);
    void DrawVolumePopup(const AudioRenderState& state, float scale);
    void DrawErrorState(const AudioRenderState& state, float scale);
    void DrawHoverHint(const AudioRenderState& state, float scale);
    void DrawDefaultPlayerPrompt(const AudioRenderState& state, float scale);
    void DrawQueuePanel(const AudioRenderState& state, float scale);
    float MeasureTextWidth(const std::wstring& text, IDWriteTextFormat* format);
    void FillControl(const D2D1_RECT_F& rect, float scale, AudioHit hit,
                     const AudioRenderState& state, bool enabled);
    void DrawActionButton(const D2D1_RECT_F& rect, const std::wstring& text, float scale,
                          bool primary, bool hovered, bool pressed);
    void DrawCenteredText(const std::wstring& text, IDWriteTextFormat* format,
                          const D2D1_RECT_F& rect, ID2D1Brush* brush);

    ID2D1DeviceContext* context_ = nullptr;
    HINSTANCE instance_ = nullptr;
    AudioQueueRenderer queueRenderer_;
    // 无嵌入封面时的内置默认封面（设计参考稿 art-album）。
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> defaultCover_;
    // 播放三角共用几何，避免每帧为上一首/播放/下一首重复创建路径。
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> playGeometry_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> mutedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hairlineBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> surfaceBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> progressBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dangerBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> iconBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryButtonBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryPressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryHoverBrush_;
    // 视频同款暗场玻璃（0x1A1A1C 46% + 白 8% 描边）内部使用的浅色墨色与悬停底色。
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkInkBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkMutedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkPressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkHairlineBrush_;
    // 暗场玻璃常驻画刷：填充与描边，避免热路径逐帧创建临时画刷。
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkGlassFillBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkGlassBorderBrush_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleNarrowFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> artistFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> smallFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tinyFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeStartFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeEndFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> emptyTitleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> emptySubtitleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> buttonFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> hintFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> queueTitleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> queueTitleBoldFormat_;
    float dpiScale_ = 1.0f;
};

}  // namespace mediapeek
