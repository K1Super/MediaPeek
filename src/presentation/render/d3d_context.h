#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>

#include "domain/image/image_data.h"

namespace mediapeek {

struct ImageBitmap {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    uint32_t width = 0;
    uint32_t height = 0;
};

enum class PresentResult {
    Presented,
    StillDrawing,
    Occluded,
    DeviceLost,
    Failed,
};

// 单窗口单设备渲染器。图像与 UI 共用同一个 flip-model swapchain，避免子窗口合成问题。
// 所有方法必须在创建窗口的 UI 线程调用。
class D3DContext {
public:
    bool Initialize(HWND hwnd, uint32_t width, uint32_t height);
    void Shutdown();

    bool Resize(uint32_t width, uint32_t height);
    bool BeginFrame();
    // 照片/编辑路径：按 vsync 提交，单次绘制不构成连续帧压力。
    bool EndFrame();
    // 视频路径：调用方必须先确认 frame latency waitable 已信号，再调用此函数。
    PresentResult EndFrameNoWait();
    HANDLE frame_latency_waitable() const { return frameLatencyWaitable_; }

    void DrawImage(const ImageBitmap& image, const D2D1_MATRIX_3X2_F& transform,
                   D2D1_INTERPOLATION_MODE interpolation = D2D1_INTERPOLATION_MODE_LINEAR);
    // 把源子矩形等比缩放到目标矩形，用于裁剪后的视频预览。
    void DrawImageRegion(const ImageBitmap& image, const D2D1_RECT_F& destination,
                         const D2D1_RECT_F& source,
                         D2D1_INTERPOLATION_MODE interpolation);
    // 纯色半透明矩形：用于画布过渡中让黑边平滑淡出。
    void FillRect(const D2D1_RECT_F& rect, uint32_t color, float opacity);

    std::unique_ptr<ImageBitmap> CreateImageBitmap(const ImageData& data, std::wstring& error);
    std::unique_ptr<ImageBitmap> CreateRenderTargetBitmap(uint32_t width, uint32_t height,
                                                          std::wstring& error);

    ID3D11Device* device() const { return device_.Get(); }
    ID2D1DeviceContext* d2d_context() const { return d2dContext_.Get(); }
    void ResetContextState();

    bool IsDeviceLost() const { return deviceLost_; }

private:
    bool CreateDeviceAndSwapChain(HWND hwnd, uint32_t width, uint32_t height);
    bool CreateD2DResources();
    bool CreateTargetBitmap();
    void ReleaseTargetBitmap();
    void AcquireFrameLatencyWaitable();
    void ReleaseFrameLatencyWaitable();
    void DiscardDevice();

    HWND hwnd_ = nullptr;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    bool deviceLost_ = false;
    // 设备与交换链的创建线程；所有渲染资源操作必须在该线程执行。
    DWORD ownerThreadId_ = 0;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dContext_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> targetBitmap_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush_;
    HANDLE frameLatencyWaitable_ = nullptr;
};

}  // namespace mediapeek
