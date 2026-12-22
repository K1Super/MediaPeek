#include "domain/image/wic_decoder.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "foundation/diagnostics/perf.h"
#include "domain/image/jpeg_header_probe.h"
#include "foundation/platform/win32_error.h"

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
        L"/eXIf/ifd/{ushort=274}",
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

SourceContainer ContainerFromGuid(const GUID& guid) {
    if (IsEqualGUID(guid, GUID_ContainerFormatJpeg)) {
        return SourceContainer::Jpeg;
    }
    if (IsEqualGUID(guid, GUID_ContainerFormatPng)) {
        return SourceContainer::Png;
    }
    if (IsEqualGUID(guid, GUID_ContainerFormatBmp)) {
        return SourceContainer::Bmp;
    }
    if (IsEqualGUID(guid, GUID_ContainerFormatTiff)) {
        return SourceContainer::Tiff;
    }
    if (IsEqualGUID(guid, GUID_ContainerFormatGif)) {
        return SourceContainer::Gif;
    }
    if (IsEqualGUID(guid, GUID_ContainerFormatIco)) {
        return SourceContainer::Ico;
    }
    return SourceContainer::Unknown;
}

void FillPixelFormatCaps(const GUID& format, SourceCaps& caps) {
    caps.bitsPerComponent = 8;
    caps.componentCount = 0;
    caps.hasAlpha = false;
    caps.isIndexed = false;
    caps.isCmyk = false;
    if (IsEqualGUID(format, GUID_WICPixelFormat1bppIndexed) ||
        IsEqualGUID(format, GUID_WICPixelFormat2bppIndexed) ||
        IsEqualGUID(format, GUID_WICPixelFormat4bppIndexed) ||
        IsEqualGUID(format, GUID_WICPixelFormat8bppIndexed)) {
        caps.componentCount = 1;
        caps.isIndexed = true;
    } else if (IsEqualGUID(format, GUID_WICPixelFormat8bppGray) ||
               IsEqualGUID(format, GUID_WICPixelFormat8bppAlpha)) {
        caps.componentCount = 1;
    } else if (IsEqualGUID(format, GUID_WICPixelFormat24bppBGR) ||
               IsEqualGUID(format, GUID_WICPixelFormat32bppBGR)) {
        caps.componentCount = 3;
    } else if (IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA) ||
               IsEqualGUID(format, GUID_WICPixelFormat32bppPBGRA)) {
        caps.componentCount = 4;
        caps.hasAlpha = true;
    } else if (IsEqualGUID(format, GUID_WICPixelFormat64bppRGBA) ||
               IsEqualGUID(format, GUID_WICPixelFormat64bppBGRA) ||
               IsEqualGUID(format, GUID_WICPixelFormat64bppPRGBA) ||
               IsEqualGUID(format, GUID_WICPixelFormat64bppPBGRA)) {
        caps.componentCount = 4;
        caps.bitsPerComponent = 16;
        caps.hasAlpha = true;
    } else if (IsEqualGUID(format, GUID_WICPixelFormat128bppRGBAFloat) ||
               IsEqualGUID(format, GUID_WICPixelFormat128bppPRGBAFloat)) {
        caps.componentCount = 4;
        caps.bitsPerComponent = 32;
        caps.hasAlpha = true;
    } else if (IsEqualGUID(format, GUID_WICPixelFormat32bppCMYK)) {
        caps.componentCount = 4;
        caps.isCmyk = true;
    }
}

void FillSourceCaps(const std::wstring& path, IWICBitmapDecoder* decoder,
                    IWICBitmapFrameDecode* frame, uint32_t storedWidth, uint32_t storedHeight,
                    uint16_t orientation, bool downscaled, SourceCaps& caps) {
    caps = SourceCaps{};
    caps.storedWidth = storedWidth;
    caps.storedHeight = storedHeight;
    caps.orientation = orientation;
    caps.previewDownscaled = downscaled;
    const bool swaps = orientation >= 5 && orientation <= 8;
    caps.logicalWidth = swaps ? storedHeight : storedWidth;
    caps.logicalHeight = swaps ? storedWidth : storedHeight;

    GUID container{};
    if (SUCCEEDED(decoder->GetContainerFormat(&container))) {
        caps.container = ContainerFromGuid(container);
    }
    UINT frameCount = 0;
    if (SUCCEEDED(decoder->GetFrameCount(&frameCount)) && frameCount > 0) {
        caps.frameCount = frameCount;
    }
    GUID pixelFormat{};
    if (SUCCEEDED(frame->GetPixelFormat(&pixelFormat))) {
        FillPixelFormatCaps(pixelFormat, caps);
    }
    UINT colorContextCount = 0;
    if (SUCCEEDED(frame->GetColorContexts(0, nullptr, &colorContextCount))) {
        caps.colorContextCount = colorContextCount;
    }
    if (caps.container == SourceContainer::Jpeg) {
        JpegHeaderInfo header;
        std::wstring ignored;
        if (ProbeJpegHeaderFile(path, header, ignored)) {
            caps.jpegHeaderValid = true;
            caps.isProgressive = header.progressive;
            caps.isArithmetic = header.arithmetic;
            caps.hasMpf = header.hasMpf;
            caps.componentCount = header.componentCount;
            caps.isCmyk = header.componentCount == 4;
        }
    }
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
    FillSourceCaps(path, decoder.Get(), frame.Get(), width, height, orientation,
                   maxDimension > kMaxTextureDimension, out.sourceCaps);
    out.pixels = std::move(pixels);
    return true;
}

}  // namespace mediapeek
