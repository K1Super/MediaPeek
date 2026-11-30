#include "image/wic_decoder.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "diagnostics/perf.h"
#include "platform/win32_error.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kMaxTextureDimension = 8192;

bool CreateWicFactory(ComPtr<IWICImagingFactory>& factory) {
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&factory));
    }
    return SUCCEEDED(hr);
}

uint16_t ReadOrientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader))) {
        return 1;
    }
    const wchar_t* queries[] = {
        L"/app1/ifd/{ushort=274}",
        L"/ifd/{ushort=274}",
    };
    for (const wchar_t* query : queries) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(reader->GetMetadataByName(query, &value))) {
            uint16_t orientation = 1;
            if (value.vt == VT_UI2) {
                orientation = value.uiVal;
            } else if (value.vt == VT_UI4 && value.ulVal <= 8) {
                orientation = static_cast<uint16_t>(value.ulVal);
            }
            PropVariantClear(&value);
            if (orientation >= 1 && orientation <= 8) {
                return orientation;
            }
        } else {
            PropVariantClear(&value);
        }
    }
    return 1;
}

std::vector<uint8_t> ApplyOrientation(const std::vector<uint8_t>& source, uint32_t width,
                                      uint32_t height, uint16_t orientation, uint32_t& outWidth,
                                      uint32_t& outHeight) {
    if (orientation <= 1 || orientation > 8) {
        outWidth = width;
        outHeight = height;
        return {};
    }
    const bool swapsDimensions = orientation >= 5;
    outWidth = swapsDimensions ? height : width;
    outHeight = swapsDimensions ? width : height;
    std::vector<uint8_t> destination(static_cast<size_t>(outWidth) * outHeight * 4);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            uint32_t destinationX = x;
            uint32_t destinationY = y;
            switch (orientation) {
                case 2:
                    destinationX = width - 1 - x;
                    break;
                case 3:
                    destinationX = width - 1 - x;
                    destinationY = height - 1 - y;
                    break;
                case 4:
                    destinationY = height - 1 - y;
                    break;
                case 5:
                    destinationX = y;
                    destinationY = x;
                    break;
                case 6:
                    destinationX = height - 1 - y;
                    destinationY = x;
                    break;
                case 7:
                    destinationX = height - 1 - y;
                    destinationY = width - 1 - x;
                    break;
                case 8:
                    destinationX = y;
                    destinationY = width - 1 - x;
                    break;
                default:
                    break;
            }
            const size_t sourceOffset = (static_cast<size_t>(y) * width + x) * 4;
            const size_t destinationOffset =
                (static_cast<size_t>(destinationY) * outWidth + destinationX) * 4;
            std::memcpy(destination.data() + destinationOffset, source.data() + sourceOffset, 4);
        }
    }
    return destination;
}

}  // namespace

bool DecodeImageWithWic(const std::wstring& path, ImageData& out, std::wstring& error) {
    Stopwatch totalStopwatch;
    // 属性检查在解码工作线程执行，避免断连网络路径阻塞 UI。
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        error = L"文件不存在或无法访问（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        error = L"暂不支持文件夹";
        return false;
    }

    ComPtr<IWICImagingFactory> factory;
    if (!CreateWicFactory(factory)) {
        error = L"无法创建 WIC 解码器工厂";
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromFilename(
        path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) {
        error = L"无法打开图像文件（" + FormatHresult(hr) + L"）";
        return false;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) {
        error = L"无法读取图像帧（" + FormatHresult(hr) + L"）";
        return false;
    }

    UINT width = 0;
    UINT height = 0;
    hr = frame->GetSize(&width, &height);
    if (FAILED(hr) || width == 0 || height == 0) {
        error = L"图像尺寸无效";
        return false;
    }

    const uint16_t orientation = ReadOrientation(frame.Get());

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) {
        hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
    }
    if (FAILED(hr)) {
        error = L"图像像素格式转换失败（" + FormatHresult(hr) + L"）";
        return false;
    }

    ComPtr<IWICBitmapSource> source;
    hr = converter.As(&source);
    if (FAILED(hr)) {
        error = L"无法读取图像位图源（" + FormatHresult(hr) + L"）";
        return false;
    }
    uint32_t targetWidth = width;
    uint32_t targetHeight = height;
    const uint32_t maxDimension = std::max(width, height);
    if (maxDimension > kMaxTextureDimension) {
        const double scale =
            static_cast<double>(kMaxTextureDimension) / static_cast<double>(maxDimension);
        targetWidth = std::max<uint32_t>(1, static_cast<uint32_t>(width * scale));
        targetHeight = std::max<uint32_t>(1, static_cast<uint32_t>(height * scale));
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr)) {
            hr = scaler->Initialize(converter.Get(), targetWidth, targetHeight,
                                    WICBitmapInterpolationModeHighQualityCubic);
        }
        if (FAILED(hr)) {
            error = L"图像缩放失败（" + FormatHresult(hr) + L"）";
            return false;
        }
        hr = scaler.As(&source);
        if (FAILED(hr)) {
            error = L"无法读取缩放后的图像（" + FormatHresult(hr) + L"）";
            return false;
        }
    }

    const uint32_t stride = targetWidth * 4;
    const size_t byteCount = static_cast<size_t>(stride) * targetHeight;
    std::vector<uint8_t> pixels(byteCount);
    hr = source->CopyPixels(nullptr, stride, static_cast<UINT>(byteCount), pixels.data());
    if (FAILED(hr)) {
        error = L"读取图像像素失败（" + FormatHresult(hr) + L"）";
        return false;
    }

    uint32_t orientedWidth = targetWidth;
    uint32_t orientedHeight = targetHeight;
    if (orientation >= 2 && orientation <= 8) {
        std::vector<uint8_t> oriented =
            ApplyOrientation(pixels, targetWidth, targetHeight, orientation, orientedWidth,
                             orientedHeight);
        pixels = std::move(oriented);
    }

    out.width = orientedWidth;
    out.height = orientedHeight;
    out.stride = orientedWidth * 4;
    out.sourceOrientation = orientation;
    out.decodeMs = totalStopwatch.ElapsedMs();
    out.pixels = std::move(pixels);
    return true;
}

}  // namespace mediapeek
