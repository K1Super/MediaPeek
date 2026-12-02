#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <string>

#include "ui/ui_theme.h"
#include "ui/video_layout.h"

namespace mediapeek {

struct ChromePaintState {
    float width = 0.0f;
    float height = 0.0f;
    float dpiScale = 1.0f;
    bool active = true;
    bool maximized = false;
    bool fullscreen = false;
    bool hasMedia = false;
    bool videoActive = false;
    bool paused = true;
    std::wstring title;
    std::wstring counter;
    float counterOpacity = 1.0f;
    std::wstring status;
    bool statusError = false;
    float statusOpacity = 1.0f;
    float bottomInset = 0.0f;
    ChromeButton hovered = ChromeButton::None;
    ChromeButton pressed = ChromeButton::None;
    double position = 0.0;
    double duration = 0.0;
    std::wstring positionText;
    std::wstring durationText;
    // 视频控制栏的悬停/按压、音量弹层与播放选项，由窗口层维护。
    VideoBarHit videoHover = VideoBarHit::None;
    VideoBarHit videoPressed = VideoBarHit::None;
    bool volumePopup = false;
    float videoBarOpacity = 0.0f;
    bool videoHintVisible = false;
    double volume = 100.0;
    bool muted = false;
    bool repeat = false;
};

// 轻量自绘 UI：拥有 D2D 画刷、文字格式与内嵌图标，不依赖任何原生控件。
class UiRenderer {
public:
    bool Initialize(ID2D1DeviceContext* context, HINSTANCE instance);
    void Shutdown();
    void SetDpiScale(float dpiScale);
    void DrawChrome(const ChromePaintState& state);

private:
    bool CreateDeviceResources();
    void CreateTextFormats();
    bool LoadIcon(int resourceId, Microsoft::WRL::ComPtr<ID2D1Bitmap1>& target);
    void DrawCaptionButtons(const ChromePaintState& state, const ChromeLayout& layout,
                            float scale);
    void DrawStatusToast(const ChromePaintState& state, const ChromeLayout& layout,
                         float scale);
    void DrawMediaCounter(const ChromePaintState& state, float scale);
    void DrawCaptionGlyph(ChromeButton button, const D2D1_RECT_F& rect, ID2D1Brush* brush,
                          bool maximized, float scale);
    void DrawVideoControls(const ChromePaintState& state, float scale);

    Microsoft::WRL::ComPtr<ID2D1DeviceContext> context_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> barBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hairlineBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> mutedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dangerBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> closeHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> videoBarBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderInactiveBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> toastSurfaceBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> toastBorderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> toastTextBrush_;

    Microsoft::WRL::ComPtr<ID2D1Bitmap1> logo_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> playGeometry_;
    Microsoft::WRL::ComPtr<ID2D1Layer> videoBarLayer_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> brandFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> toastFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeStartFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeEndFormat_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsisSign_;

    HINSTANCE instance_ = nullptr;
    float dpiScale_ = 1.0f;
};

}  // namespace mediapeek
