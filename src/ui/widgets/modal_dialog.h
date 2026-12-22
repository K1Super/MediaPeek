#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <vector>

namespace mediapeek {

enum class DialogButtonStyle {
    Primary,
    Secondary,
    Danger,
};

struct DialogButton {
    std::wstring label;
    DialogButtonStyle style = DialogButtonStyle::Secondary;
};

struct DialogRequest {
    std::wstring message;
    std::wstring detail;
    std::vector<DialogButton> buttons;
    int defaultButton = 0;
    int cancelButton = -1;
};

// 调用方请求窗口层展示模态卡片；返回 false 表示当前无法展示。
using ShowDialogCallback = std::function<bool(DialogRequest, std::function<void(int)>)>;

using ConfirmHandler = std::function<int(const DialogRequest&)>;

// 无法展示弹窗时的安全回退：优先取取消键，其次取末位按钮。
int DialogCancelIndex(const DialogRequest& request);

// 窗口内模态卡片：统一自绘遮罩、正文与按钮，替代码原生 MessageBox。
// 输入期间只接管鼠标、键盘与关闭消息，绘制与异步服务消息仍走主窗口原有链路。
class ModalDialog {
public:
    bool Initialize(ID2D1DeviceContext* context);
    void Shutdown();
    bool Reinitialize(ID2D1DeviceContext* context);
    void SetDpiScale(float scale);

    void Begin(HWND hwnd, const DialogRequest& request, std::function<void()> requestRender);
    void End();
    bool active() const { return active_; }
    int result() const { return result_; }

    // 返回 true 表示消息已被弹层消费，主窗口不应再向下路由。
    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void Draw(ID2D1DeviceContext* context, float width, float height);

private:
    struct Layout {
        D2D1_RECT_F panel{};
        D2D1_RECT_F message{};
        D2D1_RECT_F detail{};
        D2D1_RECT_F buttons[3]{};
        int buttonCount = 0;
    };

    void CreateVisuals();
    void ShutdownVisuals();
    void CreateTextFormats();
    Layout ComputeLayout(float width, float height) const;
    int HitTestButton(const Layout& layout, float x, float y) const;
    void SetHover(int index);
    void Finish(int index);
    void Cancel();
    float MeasureWidth(IDWriteTextFormat* format, const std::wstring& text) const;
    float MeasureHeight(IDWriteTextFormat* format, const std::wstring& text,
                        float maxWidth) const;

    HWND hwnd_ = nullptr;
    DialogRequest request_{};
    std::function<void()> requestRender_;
    bool active_ = false;
    int result_ = -1;
    int hover_ = -1;
    int pressed_ = -1;
    float dpiScale_ = 1.0f;

    Microsoft::WRL::ComPtr<ID2D1DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> surfaceBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryPressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dangerBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dangerHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> scrimBrush_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> messageFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> detailFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> buttonFormat_;
};

}  // namespace mediapeek
