#include "domain/image/save_render.h"

#include <windows.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

bool CreateDevice(ComPtr<ID3D11Device>& device, ComPtr<ID3D11DeviceContext>& context) {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                   &device, &level, &context);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                               static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                               &device, &level, &context);
    }
    return SUCCEEDED(hr);
}

bool BuildPremultipliedBgra(const RgbaBitmap& bitmap, std::vector<uint8_t>& output,
                            uint32_t& stride) {
    stride = bitmap.width * 4;
    output.resize(static_cast<size_t>(stride) * bitmap.height);
    for (uint32_t y = 0; y < bitmap.height; ++y) {
        const uint8_t* source = bitmap.pixels.data() + static_cast<size_t>(y) * bitmap.stride;
        uint8_t* destination = output.data() + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < bitmap.width; ++x) {
            const uint8_t red = source[x * 4 + 0];
            const uint8_t green = source[x * 4 + 1];
            const uint8_t blue = source[x * 4 + 2];
            const uint8_t alpha = bitmap.hasAlpha ? source[x * 4 + 3] : 255;
            const uint16_t premultiply = static_cast<uint16_t>(alpha + 1);
            destination[x * 4 + 0] = static_cast<uint8_t>((blue * premultiply) >> 8);
            destination[x * 4 + 1] = static_cast<uint8_t>((green * premultiply) >> 8);
            destination[x * 4 + 2] = static_cast<uint8_t>((red * premultiply) >> 8);
            destination[x * 4 + 3] = alpha;
        }
    }
    return true;
}

void ConvertToStraightRgba(const uint8_t* source, uint32_t sourceStride, uint32_t width,
                           uint32_t height, bool unpremultiply, RgbaBitmap& output) {
    output = RgbaBitmap{};
    output.width = width;
    output.height = height;
    output.stride = width * 4;
    output.hasAlpha = unpremultiply;
    output.pixels.resize(static_cast<size_t>(output.stride) * height);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* sourceRow = source + static_cast<size_t>(y) * sourceStride;
        uint8_t* destinationRow = output.pixels.data() + static_cast<size_t>(y) * output.stride;
        for (uint32_t x = 0; x < width; ++x) {
            const uint8_t blue = sourceRow[x * 4 + 0];
            const uint8_t green = sourceRow[x * 4 + 1];
            const uint8_t red = sourceRow[x * 4 + 2];
            const uint8_t alpha = unpremultiply ? sourceRow[x * 4 + 3] : 255;
            uint8_t straightRed = red;
            uint8_t straightGreen = green;
            uint8_t straightBlue = blue;
            if (unpremultiply && alpha > 0) {
                straightRed = static_cast<uint8_t>(
                    std::min<uint32_t>(255, (static_cast<uint32_t>(red) * 255u) / alpha));
                straightGreen = static_cast<uint8_t>(
                    std::min<uint32_t>(255, (static_cast<uint32_t>(green) * 255u) / alpha));
                straightBlue = static_cast<uint8_t>(
                    std::min<uint32_t>(255, (static_cast<uint32_t>(blue) * 255u) / alpha));
            }
            destinationRow[x * 4 + 0] = straightRed;
            destinationRow[x * 4 + 1] = straightGreen;
            destinationRow[x * 4 + 2] = straightBlue;
            destinationRow[x * 4 + 3] = alpha;
        }
    }
}

}  // namespace

bool RenderWithMatrix(const RgbaBitmap& source, const D2D1_MATRIX_3X2_F& textureToOutput,
                      uint32_t outputWidth, uint32_t outputHeight, bool opaqueBackground,
                      RgbaBitmap& output, std::wstring& error) {
    if (source.width == 0 || source.height == 0 || outputWidth == 0 || outputHeight == 0 ||
        source.pixels.empty()) {
        error = L"渲染输入无效";
        return false;
    }
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> immediate;
    if (!CreateDevice(device, immediate)) {
        error = L"无法创建保存渲染设备";
        return false;
    }
    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(device.As(&dxgiDevice))) {
        error = L"无法获取 DXGI 设备";
        return false;
    }
    ComPtr<ID2D1Factory1> factory;
    D2D1_FACTORY_OPTIONS factoryOptions{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                 &factoryOptions,
                                 reinterpret_cast<void**>(factory.GetAddressOf())))) {
        error = L"无法创建 D2D 工厂";
        return false;
    }
    ComPtr<ID2D1Device> d2dDevice;
    if (FAILED(factory->CreateDevice(dxgiDevice.Get(), &d2dDevice))) {
        error = L"无法创建 D2D 设备";
        return false;
    }
    ComPtr<ID2D1DeviceContext> context;
    if (FAILED(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &context))) {
        error = L"无法创建 D2D 上下文";
        return false;
    }
    context->SetDpi(96.0f, 96.0f);

    D3D11_TEXTURE2D_DESC targetDescription{};
    targetDescription.Width = outputWidth;
    targetDescription.Height = outputHeight;
    targetDescription.MipLevels = 1;
    targetDescription.ArraySize = 1;
    targetDescription.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    targetDescription.SampleDesc.Count = 1;
    targetDescription.Usage = D3D11_USAGE_DEFAULT;
    targetDescription.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> targetTexture;
    if (FAILED(device->CreateTexture2D(&targetDescription, nullptr, &targetTexture))) {
        error = L"无法创建保存目标纹理";
        return false;
    }
    ComPtr<IDXGISurface> targetSurface;
    if (FAILED(targetTexture.As(&targetSurface))) {
        error = L"无法获取保存目标表面";
        return false;
    }
    const D2D1_BITMAP_PROPERTIES1 targetProperties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
        96.0f);
    ComPtr<ID2D1Bitmap1> targetBitmap;
    if (FAILED(context->CreateBitmapFromDxgiSurface(targetSurface.Get(), &targetProperties,
                                                    &targetBitmap))) {
        error = L"无法创建 D2D 目标位图";
        return false;
    }

    std::vector<uint8_t> premultiplied;
    uint32_t sourceStride = 0;
    BuildPremultipliedBgra(source, premultiplied, sourceStride);
    const D2D1_BITMAP_PROPERTIES sourceProperties = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
        96.0f);
    ComPtr<ID2D1Bitmap> sourceBitmap;
    if (FAILED(context->CreateBitmap(D2D1::SizeU(source.width, source.height),
                                     premultiplied.data(), sourceStride, &sourceProperties,
                                     &sourceBitmap))) {
        error = L"无法创建 D2D 源位图";
        return false;
    }

    context->SetTarget(targetBitmap.Get());
    context->BeginDraw();
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    context->Clear(opaqueBackground ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f)
                                    : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    context->SetTransform(textureToOutput);
    context->DrawImage(sourceBitmap.Get(), D2D1::Point2F(0.0f, 0.0f),
                       D2D1::RectF(0.0f, 0.0f, static_cast<float>(source.width),
                                   static_cast<float>(source.height)),
                       D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,
                       D2D1_COMPOSITE_MODE_SOURCE_OVER);
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    const HRESULT drawResult = context->EndDraw();
    context->SetTarget(nullptr);
    if (FAILED(drawResult)) {
        error = L"高质量旋转渲染失败（" + FormatHresult(drawResult) + L"）";
        return false;
    }

    D3D11_TEXTURE2D_DESC stagingDescription = targetDescription;
    stagingDescription.Usage = D3D11_USAGE_STAGING;
    stagingDescription.BindFlags = 0;
    stagingDescription.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&stagingDescription, nullptr, &staging))) {
        error = L"无法创建回读纹理";
        return false;
    }
    immediate->CopyResource(staging.Get(), targetTexture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(immediate->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        error = L"无法回读渲染结果";
        return false;
    }
    ConvertToStraightRgba(static_cast<const uint8_t*>(mapped.pData), mapped.RowPitch,
                          outputWidth, outputHeight, !opaqueBackground, output);
    immediate->Unmap(staging.Get(), 0);
    return true;
}

}  // namespace mediapeek
