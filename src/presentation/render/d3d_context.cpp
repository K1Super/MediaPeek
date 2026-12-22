#include "presentation/render/d3d_context.h"

#include <d2d1helper.h>
#include <dxgi1_3.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iterator>

#include "foundation/platform/win32_error.h"
#include "foundation/diagnostics/perf_log.h"
#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

}  // namespace

bool D3DContext::Initialize(HWND hwnd, uint32_t width, uint32_t height) {
    hwnd_ = hwnd;
    width_ = width;
    height_ = height;
    deviceLost_ = false;
    ownerThreadId_ = GetCurrentThreadId();
    if (!CreateDeviceAndSwapChain(hwnd, width, height)) {
        return false;
    }
    if (!CreateD2DResources()) {
        return false;
    }
    if (!CreateTargetBitmap()) {
        return false;
    }
    return true;
}

void D3DContext::Shutdown() {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    DiscardDevice();
}

bool D3DContext::CreateDeviceAndSwapChain(HWND hwnd, uint32_t width, uint32_t height) {
    const D3D_FEATURE_LEVEL requestedLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        requestedLevels, static_cast<UINT>(std::size(requestedLevels)), D3D11_SDK_VERSION,
        &device_, &featureLevel, &context_);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            requestedLevels, static_cast<UINT>(std::size(requestedLevels)), D3D11_SDK_VERSION,
            &device_, &featureLevel, &context_);
    }
    if (FAILED(hr) || !device_ || !context_) {
        return false;
    }

    ComPtr<IDXGIDevice1> dxgiDevice;
    hr = device_.As(&dxgiDevice);
    if (FAILED(hr)) {
        return false;
    }
    dxgiDevice->SetMaximumFrameLatency(1);

    ComPtr<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetAdapter(&adapter);
    if (FAILED(hr)) {
        return false;
    }
    ComPtr<IDXGIFactory2> factory;
    hr = adapter->GetParent(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = std::max(1u, width);
    description.Height = std::max(1u, height);
    description.Format = kBackBufferFormat;
    description.Stereo = FALSE;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    // 三缓冲 + 可等待对象：UI 线程不再用 Present(1) 阻塞输入。
    description.BufferCount = 3;
    description.Scaling = DXGI_SCALING_STRETCH;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    description.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &description, nullptr, nullptr,
                                         &swapChain_);
    if (FAILED(hr)) {
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    Microsoft::WRL::ComPtr<IDXGISwapChain2> swapChain2;
    if (SUCCEEDED(swapChain_.As(&swapChain2))) {
        swapChain2->SetMaximumFrameLatency(1);
    }
    AcquireFrameLatencyWaitable();
    return true;
}

void D3DContext::AcquireFrameLatencyWaitable() {
    ReleaseFrameLatencyWaitable();
    Microsoft::WRL::ComPtr<IDXGISwapChain2> swapChain2;
    if (swapChain_ && SUCCEEDED(swapChain_.As(&swapChain2))) {
        frameLatencyWaitable_ = swapChain2->GetFrameLatencyWaitableObject();
    }
}

void D3DContext::ReleaseFrameLatencyWaitable() {
    if (frameLatencyWaitable_ != nullptr) {
        CloseHandle(frameLatencyWaitable_);
        frameLatencyWaitable_ = nullptr;
    }
}

bool D3DContext::CreateD2DResources() {
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                   d2dFactory_.GetAddressOf());
    if (FAILED(hr)) {
        return false;
    }
    ComPtr<IDXGIDevice> dxgiDevice;
    hr = device_.As(&dxgiDevice);
    if (FAILED(hr)) {
        return false;
    }
    hr = d2dFactory_->CreateDevice(dxgiDevice.Get(), &d2dDevice_);
    if (FAILED(hr)) {
        return false;
    }
    hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext_);
    if (FAILED(hr)) {
        return false;
    }
    d2dContext_->SetDpi(96.0f, 96.0f);
    hr = d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0x000000, 1.0f), &fillBrush_);
    if (FAILED(hr)) {
        return false;
    }
    return true;
}

bool D3DContext::CreateTargetBitmap() {
    ReleaseTargetBitmap();
    ComPtr<IDXGISurface> surface;
    HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface));
    if (FAILED(hr)) {
        return false;
    }
    const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(kBackBufferFormat, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    hr = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &targetBitmap_);
    if (FAILED(hr)) {
        return false;
    }
    d2dContext_->SetTarget(targetBitmap_.Get());
    return true;
}

void D3DContext::ReleaseTargetBitmap() {
    if (d2dContext_) {
        d2dContext_->SetTarget(nullptr);
    }
    targetBitmap_.Reset();
}

bool D3DContext::Resize(uint32_t width, uint32_t height) {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (width == 0 || height == 0) {
        return true;
    }
    if (!swapChain_) {
        return false;
    }
    if (width == width_ && height == height_) {
        return true;
    }
    ReleaseTargetBitmap();
    ReleaseFrameLatencyWaitable();
    HRESULT hr = swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN,
                                           DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
    if (FAILED(hr)) {
        deviceLost_ = true;
        return false;
    }
    width_ = width;
    height_ = height;
    if (!CreateTargetBitmap()) {
        return false;
    }
    AcquireFrameLatencyWaitable();
    return true;
}

bool D3DContext::BeginFrame() {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (deviceLost_ || !d2dContext_) {
        // 上下文缺失同样属于设备不可用，交给上层走完整重建，避免渲染静默停摆。
        deviceLost_ = true;
        return false;
    }
    if (!targetBitmap_ && !CreateTargetBitmap()) {
        deviceLost_ = true;
        return false;
    }
    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->Clear(D2D1::ColorF(kCanvasColor, 1.0f));
    return true;
}

bool D3DContext::EndFrame() {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!d2dContext_ || !swapChain_) {
        deviceLost_ = true;
        return false;
    }
    const HRESULT drawResult = d2dContext_->EndDraw();
    if (FAILED(drawResult)) {
        // 绘制失败的一帧不完整，禁止提交到屏幕；RECREATE_TARGET 需连同所有
        // 设备相关资源一起重建，而不是只换一个目标位图。
        PerfLogInteger("d2d_enddraw_failed_hr", static_cast<long long>(drawResult));
        ReleaseTargetBitmap();
        deviceLost_ = true;
        return false;
    }

    const HRESULT presentResult = swapChain_->Present(1, 0);
    if (presentResult == DXGI_ERROR_DEVICE_REMOVED || presentResult == DXGI_ERROR_DEVICE_RESET) {
        deviceLost_ = true;
        return false;
    }
    if (FAILED(presentResult)) {
        deviceLost_ = true;
        return false;
    }
    return true;
}

PresentResult D3DContext::EndFrameNoWait() {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!d2dContext_ || !swapChain_) {
        deviceLost_ = true;
        return PresentResult::DeviceLost;
    }
    const HRESULT drawResult = d2dContext_->EndDraw();
    if (FAILED(drawResult)) {
        PerfLogInteger("d2d_enddraw_failed_hr", static_cast<long long>(drawResult));
        ReleaseTargetBitmap();
        deviceLost_ = true;
        return PresentResult::DeviceLost;
    }

    // 调用方已等待 frame latency waitable；此处不再让 UI 线程等待 vsync。
    const HRESULT presentResult = swapChain_->Present(0, 0);
    if (presentResult == DXGI_STATUS_OCCLUDED) {
        return PresentResult::Occluded;
    }
    if (presentResult == DXGI_ERROR_WAS_STILL_DRAWING) {
        return PresentResult::StillDrawing;
    }
    if (FAILED(presentResult)) {
        deviceLost_ = true;
        return PresentResult::DeviceLost;
    }
    return PresentResult::Presented;
}

void D3DContext::DrawImage(const ImageBitmap& image, const D2D1_MATRIX_3X2_F& transform,
                           D2D1_INTERPOLATION_MODE interpolation) {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!d2dContext_ || !image.bitmap) {
        return;
    }
    d2dContext_->SetTransform(transform);
    d2dContext_->DrawImage(
        image.bitmap.Get(), D2D1::Point2F(0.0f, 0.0f),
        D2D1::RectF(0.0f, 0.0f, static_cast<float>(image.width),
                    static_cast<float>(image.height)),
        interpolation, D2D1_COMPOSITE_MODE_SOURCE_OVER);
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
}

void D3DContext::DrawImageRegion(const ImageBitmap& image, const D2D1_RECT_F& destination,
                                 const D2D1_RECT_F& source,
                                 D2D1_INTERPOLATION_MODE interpolation) {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!d2dContext_ || !image.bitmap) {
        return;
    }
    const float sourceWidth = source.right - source.left;
    const float sourceHeight = source.bottom - source.top;
    const float destinationWidth = destination.right - destination.left;
    const float destinationHeight = destination.bottom - destination.top;
    if (sourceWidth <= 0.0f || sourceHeight <= 0.0f || destinationWidth <= 0.0f ||
        destinationHeight <= 0.0f) {
        return;
    }
    const float scale =
        std::min(destinationWidth / sourceWidth, destinationHeight / sourceHeight);
    const float centerX = (destination.left + destination.right) * 0.5f;
    const float centerY = (destination.top + destination.bottom) * 0.5f;
    const float sourceCenterX = (source.left + source.right) * 0.5f;
    const float sourceCenterY = (source.top + source.bottom) * 0.5f;
    const D2D1_MATRIX_3X2_F transform =
        D2D1::Matrix3x2F::Scale(scale, scale) *
        D2D1::Matrix3x2F::Translation(centerX - sourceCenterX * scale,
                                      centerY - sourceCenterY * scale);
    // 先按目标矩形裁剪，再绘制整幅图像并施加缩放/平移。
    // 不使用 DrawImage 的 imageRectangle：其裁剪与变换的组合在不同 D2D 版本上
    // 可能出现偏移，导致裁剪预览整体左移。
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->PushAxisAlignedClip(destination, D2D1_ANTIALIAS_MODE_ALIASED);
    d2dContext_->SetTransform(transform);
    const D2D1_POINT_2F targetOffset = D2D1::Point2F(0.0f, 0.0f);
    d2dContext_->DrawImage(image.bitmap.Get(), &targetOffset, nullptr, interpolation,
                           D2D1_COMPOSITE_MODE_SOURCE_OVER);
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->PopAxisAlignedClip();
}

std::unique_ptr<ImageBitmap> D3DContext::CreateImageBitmap(const ImageData& data,
                                                           std::wstring& error) {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!device_ || !d2dContext_ || data.width == 0 || data.height == 0 || data.pixels.empty()) {
        error = L"图像数据为空";
        return nullptr;
    }
    if (data.pixels.size() < static_cast<size_t>(data.stride) * data.height) {
        error = L"图像像素缓冲区尺寸不足";
        return nullptr;
    }

    D3D11_TEXTURE2D_DESC description{};
    description.Width = data.width;
    description.Height = data.height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = kBackBufferFormat;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    description.CPUAccessFlags = 0;

    D3D11_SUBRESOURCE_DATA initialData{};
    initialData.pSysMem = data.pixels.data();
    initialData.SysMemPitch = data.stride;
    initialData.SysMemSlicePitch = 0;

    auto result = std::make_unique<ImageBitmap>();
    HRESULT hr = device_->CreateTexture2D(&description, &initialData, &result->texture);
    if (FAILED(hr)) {
        error = L"创建图像纹理失败（" + FormatHresult(hr) + L"）";
        return nullptr;
    }

    ComPtr<IDXGISurface> surface;
    hr = result->texture.As(&surface);
    if (FAILED(hr)) {
        error = L"获取图像纹理表面失败（" + FormatHresult(hr) + L"）";
        return nullptr;
    }

    const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(kBackBufferFormat, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    hr = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &result->bitmap);
    if (FAILED(hr)) {
        error = L"创建 D2D 图像位图失败（" + FormatHresult(hr) + L"）";
        return nullptr;
    }

    result->width = data.width;
    result->height = data.height;
    return result;
}

std::unique_ptr<ImageBitmap> D3DContext::CreateRenderTargetBitmap(uint32_t width,
                                                                  uint32_t height,
                                                                  std::wstring& error) {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!device_ || !context_ || !d2dContext_ || width == 0 || height == 0) {
        error = L"图形设备或尺寸无效";
        return nullptr;
    }

    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = kBackBufferFormat;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    description.CPUAccessFlags = 0;

    auto result = std::make_unique<ImageBitmap>();
    HRESULT hr = device_->CreateTexture2D(&description, nullptr, &result->texture);
    if (FAILED(hr)) {
        error = L"创建视频纹理失败（" + FormatHresult(hr) + L"）";
        return nullptr;
    }

    ComPtr<ID3D11RenderTargetView> renderTarget;
    hr = device_->CreateRenderTargetView(result->texture.Get(), nullptr, &renderTarget);
    if (SUCCEEDED(hr)) {
        const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        context_->ClearRenderTargetView(renderTarget.Get(), black);
    }

    ComPtr<IDXGISurface> surface;
    hr = result->texture.As(&surface);
    if (FAILED(hr)) {
        error = L"获取视频纹理表面失败（" + FormatHresult(hr) + L"）";
        return nullptr;
    }
    const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(kBackBufferFormat, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    hr = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &result->bitmap);
    if (FAILED(hr)) {
        error = L"创建视频 D2D 位图失败（" + FormatHresult(hr) + L"）";
        return nullptr;
    }
    result->width = width;
    result->height = height;
    return result;
}

void D3DContext::FillRect(const D2D1_RECT_F& rect, uint32_t color, float opacity) {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (!d2dContext_ || !fillBrush_ || opacity <= 0.0f) {
        return;
    }
    fillBrush_->SetColor(D2D1::ColorF(color, std::clamp(opacity, 0.0f, 1.0f)));
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->FillRectangle(rect, fillBrush_.Get());
}

void D3DContext::ResetContextState() {
    assert(ownerThreadId_ == 0 || GetCurrentThreadId() == ownerThreadId_);
    if (context_) {
        context_->ClearState();
    }
}

void D3DContext::DiscardDevice() {
    ReleaseFrameLatencyWaitable();
    ReleaseTargetBitmap();
    fillBrush_.Reset();
    d2dContext_.Reset();
    d2dDevice_.Reset();
    d2dFactory_.Reset();
    swapChain_.Reset();
    context_.Reset();
    device_.Reset();
}

}  // namespace mediapeek
