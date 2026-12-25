#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>
#include <vector>

#include "presentation/design/ui_theme.h"
#include "presentation/design/video_layout.h"

namespace mediapeek {

// 文件属性面板的一行只读文本；label 为字段名，value 为展示值。
struct PropertyPanelRow {
    std::wstring label;
    std::wstring value;
};

inline constexpr int kPropertyPanelMaxRows = 8;

struct PropertyPanelLayout {
    D2D1_RECT_F panel{};
    D2D1_RECT_F title{};
    D2D1_RECT_F labels[kPropertyPanelMaxRows]{};
    D2D1_RECT_F values[kPropertyPanelMaxRows]{};
    int rowCount = 0;
    bool visible = false;
};

// 属性面板为窗口居中的只读卡片；绘制与点击外部关闭共用同一布局。
inline PropertyPanelLayout ComputePropertyPanelLayout(int rowCount, float clientWidth,
                                                      float clientHeight, float dpiScale) {
    constexpr float kPanelWidthDip = 460.0f;
    constexpr float kPanelPaddingDip = 22.0f;
    constexpr float kTitleHeightDip = 40.0f;
    constexpr float kRowHeightDip = 28.0f;
    constexpr float kLabelWidthDip = 68.0f;
    constexpr float kScreenMarginDip = 24.0f;

    PropertyPanelLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    const int rows = std::clamp(rowCount, 0, kPropertyPanelMaxRows);
    if (rows <= 0 || clientWidth <= 0.0f || clientHeight <= 0.0f) {
        return layout;
    }
    const float margin = kScreenMarginDip * scale;
    const float width =
        std::min(kPanelWidthDip * scale, std::max(1.0f, clientWidth - margin * 2.0f));
    const float height = kPanelPaddingDip * 2.0f * scale + kTitleHeightDip * scale +
                         kRowHeightDip * scale * static_cast<float>(rows);
    const float left = (clientWidth - width) * 0.5f;
    const float top = std::max(margin, (clientHeight - height) * 0.5f);
    layout.panel = D2D1::RectF(left, top, left + width, top + height);
    layout.title = D2D1::RectF(left + kPanelPaddingDip * scale, top + kPanelPaddingDip * scale,
                               left + width - kPanelPaddingDip * scale,
                               top + (kPanelPaddingDip + kTitleHeightDip) * scale);
    float cursor = layout.title.bottom + 6.0f * scale;
    for (int index = 0; index < rows; ++index) {
        layout.labels[index] =
            D2D1::RectF(left + kPanelPaddingDip * scale, cursor,
                        left + (kPanelPaddingDip + kLabelWidthDip) * scale,
                        cursor + kRowHeightDip * scale);
        layout.values[index] =
            D2D1::RectF(left + (kPanelPaddingDip + kLabelWidthDip) * scale, cursor,
                        left + width - kPanelPaddingDip * scale,
                        cursor + kRowHeightDip * scale);
        cursor += kRowHeightDip * scale;
    }
    layout.rowCount = rows;
    layout.visible = true;
    return layout;
}

struct ChromePaintState {
    float width = 0.0f;
    float height = 0.0f;
    float dpiScale = 1.0f;
    bool active = true;
    bool maximized = false;
    bool fullscreen = false;
    bool hasMedia = false;
    bool videoActive = false;
    // 音频模式：抑制标题栏中心灰 Logo。
    bool audioMode = false;
    // 无媒体空态：在纯色基底上绘制主页静态文案。
    bool homeEmpty = false;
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
    // 音量弹层展开/收起进度：0..1，1 表示已完全展开。
    float volumePopupAnim = 1.0f;
    float videoBarOpacity = 0.0f;
    bool videoHintVisible = false;
    // 自绘右键菜单：锚点为客户区坐标，悬停/按压为菜单项原始表下标。
    bool contextMenuOpen = false;
    D2D1_POINT_2F contextMenuAnchor{};
    bool contextMenuHasMedia = false;
    int contextMenuHover = -1;
    int contextMenuPressed = -1;
    // 文件属性面板：与菜单互斥，只展示当前媒体的只读信息。
    bool propertyPanelOpen = false;
    std::vector<PropertyPanelRow> propertyPanelRows;
    double volume = 100.0;
    bool muted = false;
    bool repeat = false;
    // 视频循环开关切换弹跳进度：0..1，1 表示已落位。
    float repeatAnim = 1.0f;
    double speed = 1.0;
    bool speedPopup = false;
    int speedHover = -1;
};

// 轻量自绘 UI：拥有 D2D 画刷、文字格式与内嵌图标，不依赖任何原生控件。
class UiRenderer {
public:
    bool Initialize(ID2D1DeviceContext* context, HINSTANCE instance);
    void Shutdown();
    void SetDpiScale(float dpiScale);
    // 设备相关资源就绪检查与按需重建：任何资源缺失都不允许静默跳过整帧界面。
    bool DeviceResourcesReady() const;
    bool EnsureDeviceResources();
    // 返回 false 表示本帧界面未被绘制，调用方不得把窗口视为可交互。
    bool DrawChrome(const ChromePaintState& state);

private:
    bool CreateDeviceResources();
    void CreateTextFormats();
    bool LoadIcon(int resourceId, Microsoft::WRL::ComPtr<ID2D1Bitmap1>& target);
    void DrawCaptionButtons(const ChromePaintState& state, const ChromeLayout& layout,
                            float scale);
    void DrawHomeEmpty(const ChromePaintState& state, const ChromeLayout& layout, float scale);
    void DrawStatusToast(const ChromePaintState& state, const ChromeLayout& layout,
                         float scale);
    void DrawMediaCounter(const ChromePaintState& state, float scale);
    void DrawCaptionGlyph(ChromeButton button, const D2D1_RECT_F& rect, ID2D1Brush* brush,
                          bool maximized, float scale);
    void DrawVideoControls(const ChromePaintState& state, float scale);
    void DrawContextMenu(const ChromePaintState& state, float scale);
    void DrawPropertyPanel(const ChromePaintState& state, float scale);

    Microsoft::WRL::ComPtr<ID2D1DeviceContext> context_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> barBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hairlineBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> closeHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderInactiveBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> toastTextBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkTextBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkSecondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkHairlineBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkDangerBrush_;

    Microsoft::WRL::ComPtr<ID2D1Bitmap1> logo_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> playGeometry_;
    Microsoft::WRL::ComPtr<ID2D1Layer> videoBarLayer_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> brandFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> homeTitleFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> homeTitleSmallFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> homeSubFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> toastFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeStartFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeEndFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> videoTimeFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> speedFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> speedBoldFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> menuFormat_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsisSign_;

    HINSTANCE instance_ = nullptr;
    float dpiScale_ = 1.0f;
};

}  // namespace mediapeek
