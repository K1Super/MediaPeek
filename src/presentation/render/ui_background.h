#pragma once

#include <d2d1_1.h>
#include <wrl/client.h>

namespace mediapeek {

// 背景模式：只决定基底色调（亮场纯白 / 视频深空）、音乐唱片背景与编辑态点阵是否绘制。
enum class BackgroundMode {
    Home,
    Photo,
    Video,
    Audio,
    ImageEdit,
    VideoEdit,
};

// 背景：纯色基底 + 音乐模式黑胶唱片背景 + 编辑态点阵；
// 不绘制径向光场、焦散、噪点、暗角、模糊，也不驱动任何背景动画或指针视差。
class UiBackground {
public:
    bool Initialize(ID2D1DeviceContext* context);
    void Shutdown();
    bool Ready() const;

    void Draw(ID2D1DeviceContext* context, BackgroundMode mode, float width, float height,
              float dpiScale, float dotOpacity = 1.0f, float decorationOpacity = 1.0f);

private:
    bool CreateDotTileBrush(ID2D1DeviceContext* context);
    bool CreateBrushes(ID2D1DeviceContext* context);
    void DrawAudioBackground(ID2D1DeviceContext* context, float width, float height, float scale,
                             float top);

    Microsoft::WRL::ComPtr<ID2D1BitmapBrush> dotGrid_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> white_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dark_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> audioDisc_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> audioGroove_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> audioGrooveStrong_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> audioLabel_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> audioLabelRing_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> audioTonearm_;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> audioSheen_;
};

}  // namespace mediapeek
