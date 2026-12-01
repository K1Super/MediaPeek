#include "image/wic_transform.h"

#include <windows.h>
#include <wincodec.h>
#include <wincodecsdk.h>
#include <wrl/client.h>
#include <propvarutil.h>

#include <algorithm>
#include <cstring>

#include "platform/win32_error.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

bool CreateFactory(ComPtr<IWICImagingFactory>& factory) {
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&factory));
    }
    return SUCCEEDED(hr);
}

bool OpenSourceFrame(const std::wstring& path, ComPtr<IWICImagingFactory>& factory,
                     ComPtr<IWICBitmapDecoder>& decoder, ComPtr<IWICBitmapFrameDecode>& frame,
                     std::wstring& error) {
    if (!CreateFactory(factory)) {
        error = L"无法创建 WIC 工厂";
        return false;
    }
    HRESULT hr = factory->CreateDecoderFromFilename(
        path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) {
        error = L"无法打开图像（" + FormatHresult(hr) + L"）";
        return false;
    }
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) {
        error = L"无法读取图像帧（" + FormatHresult(hr) + L"）";
        return false;
    }
    return true;
}

bool CopyToRgba(IWICBitmapSource* source, uint32_t width, uint32_t height, RgbaBitmap& bitmap,
                std::wstring& error) {
    bitmap.width = width;
    bitmap.height = height;
    bitmap.stride = width * 4;
    bitmap.pixels.resize(static_cast<size_t>(bitmap.stride) * height);
    const HRESULT hr = source->CopyPixels(nullptr, bitmap.stride,
                                          static_cast<UINT>(bitmap.pixels.size()),
                                          bitmap.pixels.data());
    if (FAILED(hr)) {
        error = L"读取图像像素失败（" + FormatHresult(hr) + L"）";
        return false;
    }
    return true;
}

bool RemapOrientation(const RgbaBitmap& source, uint16_t orientation, RgbaBitmap& output) {
    if (orientation <= 1 || orientation > 8) {
        output = source;
        return true;
    }
    const bool swaps = orientation >= 5;
    output = RgbaBitmap{};
    output.width = swaps ? source.height : source.width;
    output.height = swaps ? source.width : source.height;
    output.stride = output.width * 4;
    output.hasAlpha = source.hasAlpha;
    output.isGrayscale = source.isGrayscale;
    output.pixels.resize(static_cast<size_t>(output.stride) * output.height);
    for (uint32_t y = 0; y < source.height; ++y) {
        for (uint32_t x = 0; x < source.width; ++x) {
            uint32_t destinationX = x;
            uint32_t destinationY = y;
            switch (orientation) {
                case 2:
                    destinationX = source.width - 1 - x;
                    break;
                case 3:
                    destinationX = source.width - 1 - x;
                    destinationY = source.height - 1 - y;
                    break;
                case 4:
                    destinationY = source.height - 1 - y;
                    break;
                case 5:
                    destinationX = y;
                    destinationY = x;
                    break;
                case 6:
                    destinationX = source.height - 1 - y;
                    destinationY = x;
                    break;
                case 7:
                    destinationX = source.height - 1 - y;
                    destinationY = source.width - 1 - x;
                    break;
                case 8:
                    destinationX = y;
                    destinationY = source.width - 1 - x;
                    break;
                default:
                    break;
            }
            const size_t sourceOffset =
                static_cast<size_t>(y) * source.stride + static_cast<size_t>(x) * 4;
            const size_t destinationOffset =
                static_cast<size_t>(destinationY) * output.stride +
                static_cast<size_t>(destinationX) * 4;
            std::memcpy(output.pixels.data() + destinationOffset,
                        source.pixels.data() + sourceOffset, 4);
        }
    }
    return true;
}

bool BuildBgr(const RgbaBitmap& bitmap, std::vector<uint8_t>& output, uint32_t& stride) {
    stride = bitmap.width * 3;
    output.resize(static_cast<size_t>(stride) * bitmap.height);
    for (uint32_t y = 0; y < bitmap.height; ++y) {
        const uint8_t* source = bitmap.pixels.data() + static_cast<size_t>(y) * bitmap.stride;
        uint8_t* destination = output.data() + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < bitmap.width; ++x) {
            destination[x * 3 + 0] = source[x * 4 + 2];
            destination[x * 3 + 1] = source[x * 4 + 1];
            destination[x * 3 + 2] = source[x * 4 + 0];
        }
    }
    return true;
}

bool BuildRgb(const RgbaBitmap& bitmap, std::vector<uint8_t>& output, uint32_t& stride) {
    stride = bitmap.width * 3;
    output.resize(static_cast<size_t>(stride) * bitmap.height);
    for (uint32_t y = 0; y < bitmap.height; ++y) {
        const uint8_t* source = bitmap.pixels.data() + static_cast<size_t>(y) * bitmap.stride;
        uint8_t* destination = output.data() + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < bitmap.width; ++x) {
            destination[x * 3 + 0] = source[x * 4 + 0];
            destination[x * 3 + 1] = source[x * 4 + 1];
            destination[x * 3 + 2] = source[x * 4 + 2];
        }
    }
    return true;
}

bool BuildBgra(const RgbaBitmap& bitmap, std::vector<uint8_t>& output, uint32_t& stride) {
    stride = bitmap.width * 4;
    output.resize(static_cast<size_t>(stride) * bitmap.height);
    for (uint32_t y = 0; y < bitmap.height; ++y) {
        const uint8_t* source = bitmap.pixels.data() + static_cast<size_t>(y) * bitmap.stride;
        uint8_t* destination = output.data() + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < bitmap.width; ++x) {
            destination[x * 4 + 0] = source[x * 4 + 2];
            destination[x * 4 + 1] = source[x * 4 + 1];
            destination[x * 4 + 2] = source[x * 4 + 0];
            destination[x * 4 + 3] = source[x * 4 + 3];
        }
    }
    return true;
}

bool BuildGray(const RgbaBitmap& bitmap, std::vector<uint8_t>& output, uint32_t& stride) {
    stride = bitmap.width;
    output.resize(static_cast<size_t>(stride) * bitmap.height);
    for (uint32_t y = 0; y < bitmap.height; ++y) {
        const uint8_t* source = bitmap.pixels.data() + static_cast<size_t>(y) * bitmap.stride;
        uint8_t* destination = output.data() + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < bitmap.width; ++x) {
            destination[x] = source[x * 4 + 1];
        }
    }
    return true;
}

bool CopyMetadataAndColor(const std::wstring& sourcePath, IWICBitmapFrameEncode* destination,
                          bool copyMetadataBlocks, std::wstring& error) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (!OpenSourceFrame(sourcePath, factory, decoder, frame, error)) {
        return false;
    }
    ComPtr<IWICMetadataBlockReader> blockReader;
    ComPtr<IWICMetadataBlockWriter> blockWriter;
    if (copyMetadataBlocks && SUCCEEDED(frame.As(&blockReader)) &&
        SUCCEEDED(destination->QueryInterface(IID_PPV_ARGS(&blockWriter)))) {
        blockWriter->InitializeFromBlockReader(blockReader.Get());
    }
    UINT colorCount = 0;
    if (SUCCEEDED(frame->GetColorContexts(0, nullptr, &colorCount)) && colorCount > 0) {
        std::vector<IWICColorContext*> contexts(colorCount, nullptr);
        if (SUCCEEDED(frame->GetColorContexts(colorCount, contexts.data(), &colorCount))) {
            destination->SetColorContexts(colorCount, contexts.data());
        }
        for (IWICColorContext* context : contexts) {
            if (context != nullptr) {
                context->Release();
            }
        }
    }
    return true;
}

bool SetOrientationOne(IWICBitmapFrameEncode* frame) {
    ComPtr<IWICMetadataQueryWriter> writer;
    if (FAILED(frame->GetMetadataQueryWriter(&writer))) {
        return false;
    }
    const wchar_t* queries[] = {
        L"/ifd/{ushort=274}",
        L"/app1/ifd/{ushort=274}",
    };
    for (const wchar_t* query : queries) {
        PROPVARIANT value;
        PropVariantInit(&value);
        value.vt = VT_UI2;
        value.uiVal = 1;
        const HRESULT hr = writer->SetMetadataByName(query, &value);
        PropVariantClear(&value);
        if (SUCCEEDED(hr)) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool LoadOrientedRgba(const std::wstring& path, const SourceCaps& caps, RgbaBitmap& bitmap,
                      std::wstring& error) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (!OpenSourceFrame(path, factory, decoder, frame, error)) {
        return false;
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0) {
        error = L"图像尺寸无效";
        return false;
    }
    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) {
        hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
    }
    if (FAILED(hr)) {
        error = L"像素格式转换失败（" + FormatHresult(hr) + L"）";
        return false;
    }
    RgbaBitmap decoded;
    if (!CopyToRgba(converter.Get(), width, height, decoded, error)) {
        return false;
    }
    decoded.hasAlpha = caps.hasAlpha;
    decoded.isGrayscale = caps.componentCount == 1 && !caps.hasAlpha;
    const uint16_t orientation = caps.orientation >= 1 && caps.orientation <= 8 ? caps.orientation : 1;
    return RemapOrientation(decoded, orientation, bitmap);
}

bool ApplyD4Transform(const RgbaBitmap& input, int quarterTurns, bool flipHorizontal,
                      bool flipVertical, RgbaBitmap& output, std::wstring& error) {
    RgbaBitmap current = input;
    if (flipHorizontal || flipVertical) {
        RgbaBitmap flipped = current;
        flipped.pixels.assign(current.pixels.size(), 0);
        for (uint32_t y = 0; y < current.height; ++y) {
            for (uint32_t x = 0; x < current.width; ++x) {
                const uint32_t sourceX = flipHorizontal ? current.width - 1 - x : x;
                const uint32_t sourceY = flipVertical ? current.height - 1 - y : y;
                const size_t sourceOffset =
                    static_cast<size_t>(sourceY) * current.stride + static_cast<size_t>(sourceX) * 4;
                const size_t destinationOffset =
                    static_cast<size_t>(y) * flipped.stride + static_cast<size_t>(x) * 4;
                std::memcpy(flipped.pixels.data() + destinationOffset,
                            current.pixels.data() + sourceOffset, 4);
            }
        }
        current = std::move(flipped);
    }
    const int turns = ((quarterTurns % 4) + 4) % 4;
    if (turns == 0) {
        output = std::move(current);
        return true;
    }
    const bool swaps = turns % 2 == 1;
    RgbaBitmap rotated;
    rotated.width = swaps ? current.height : current.width;
    rotated.height = swaps ? current.width : current.height;
    rotated.stride = rotated.width * 4;
    rotated.hasAlpha = current.hasAlpha;
    rotated.isGrayscale = current.isGrayscale;
    rotated.pixels.resize(static_cast<size_t>(rotated.stride) * rotated.height);
    for (uint32_t y = 0; y < current.height; ++y) {
        for (uint32_t x = 0; x < current.width; ++x) {
            uint32_t destinationX = x;
            uint32_t destinationY = y;
            if (turns == 1) {
                destinationX = current.height - 1 - y;
                destinationY = x;
            } else if (turns == 2) {
                destinationX = current.width - 1 - x;
                destinationY = current.height - 1 - y;
            } else {
                destinationX = y;
                destinationY = current.width - 1 - x;
            }
            const size_t sourceOffset =
                static_cast<size_t>(y) * current.stride + static_cast<size_t>(x) * 4;
            const size_t destinationOffset =
                static_cast<size_t>(destinationY) * rotated.stride +
                static_cast<size_t>(destinationX) * 4;
            std::memcpy(rotated.pixels.data() + destinationOffset,
                        current.pixels.data() + sourceOffset, 4);
        }
    }
    output = std::move(rotated);
    return true;
}

bool EncodeRgba(const std::wstring& sourcePath, const std::wstring& destinationPath,
                const RgbaBitmap& bitmap, SourceContainer container, double jpegQuality,
                std::wstring& error) {
    ComPtr<IWICImagingFactory> factory;
    if (!CreateFactory(factory)) {
        error = L"无法创建 WIC 工厂";
        return false;
    }
    GUID containerFormat = GUID_ContainerFormatPng;
    if (container == SourceContainer::Jpeg) {
        containerFormat = GUID_ContainerFormatJpeg;
    } else if (container == SourceContainer::Bmp) {
        containerFormat = GUID_ContainerFormatBmp;
    } else if (container == SourceContainer::Tiff) {
        containerFormat = GUID_ContainerFormatTiff;
    }
    ComPtr<IWICStream> stream;
    HRESULT hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr)) {
        hr = stream->InitializeFromFilename(destinationPath.c_str(), GENERIC_WRITE);
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (SUCCEEDED(hr)) {
        hr = factory->CreateEncoder(containerFormat, nullptr, &encoder);
    }
    if (SUCCEEDED(hr)) {
        hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    }
    if (FAILED(hr)) {
        error = L"创建图像编码器失败（" + FormatHresult(hr) + L"）";
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    hr = encoder->CreateNewFrame(&frame, &properties);
    if (FAILED(hr)) {
        error = L"创建图像帧失败（" + FormatHresult(hr) + L"）";
        return false;
    }
    if (container == SourceContainer::Jpeg && properties) {
        PROPBAG2 option{};
        option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = static_cast<float>(std::clamp(jpegQuality, 0.0, 1.0));
        properties->Write(1, &option, &value);
    }
    hr = frame->Initialize(properties.Get());
    if (SUCCEEDED(hr)) {
        hr = frame->SetSize(bitmap.width, bitmap.height);
    }
    WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat32bppRGBA;
    if (container == SourceContainer::Jpeg) {
        pixelFormat = bitmap.isGrayscale && !bitmap.hasAlpha ? GUID_WICPixelFormat8bppGray
                                                            : GUID_WICPixelFormat24bppRGB;
    } else if (container == SourceContainer::Bmp) {
        pixelFormat = GUID_WICPixelFormat24bppRGB;
    }
    if (SUCCEEDED(hr)) {
        hr = frame->SetPixelFormat(&pixelFormat);
    }
    if (FAILED(hr)) {
        error = L"设置编码像素格式失败（" + FormatHresult(hr) + L"）";
        return false;
    }
    CopyMetadataAndColor(sourcePath, frame.Get(), container == SourceContainer::Jpeg, error);

    std::vector<uint8_t> converted;
    uint32_t stride = bitmap.stride;
    const uint8_t* pixels = bitmap.pixels.data();
    if (IsEqualGUID(pixelFormat, GUID_WICPixelFormat24bppBGR)) {
        BuildBgr(bitmap, converted, stride);
        pixels = converted.data();
    } else if (IsEqualGUID(pixelFormat, GUID_WICPixelFormat24bppRGB)) {
        BuildRgb(bitmap, converted, stride);
        pixels = converted.data();
    } else if (IsEqualGUID(pixelFormat, GUID_WICPixelFormat32bppBGRA)) {
        BuildBgra(bitmap, converted, stride);
        pixels = converted.data();
    } else if (IsEqualGUID(pixelFormat, GUID_WICPixelFormat8bppGray)) {
        BuildGray(bitmap, converted, stride);
        pixels = converted.data();
    }
    hr = frame->WritePixels(bitmap.height, stride,
                            static_cast<UINT>(static_cast<size_t>(stride) * bitmap.height),
                            const_cast<BYTE*>(pixels));
    if (SUCCEEDED(hr)) {
        // JPEG 由 FixJpegMetadataFile 在字节层兜底修补方向与尺寸；TIFF 必须在此写入方向，
        // 否则可能残留旋转语义。PNG/BMP 不继承元数据块，无需写方向。
        if (container == SourceContainer::Tiff && !SetOrientationOne(frame.Get())) {
            error = L"无法写入方向元数据";
            return false;
        }
        if (container == SourceContainer::Jpeg) {
            SetOrientationOne(frame.Get());
        }
        hr = frame->Commit();
    }
    if (SUCCEEDED(hr)) {
        hr = encoder->Commit();
    }
    if (FAILED(hr)) {
        error = L"编码图像失败（" + FormatHresult(hr) + L"）";
        return false;
    }
    return true;
}

bool ReadOrientationFromFile(const std::wstring& path, uint16_t& orientation,
                             std::wstring& error) {
    orientation = 1;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (!OpenSourceFrame(path, factory, decoder, frame, error)) {
        return false;
    }
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader))) {
        return true;
    }
    const wchar_t* queries[] = {
        L"/ifd/{ushort=274}",
        L"/app1/ifd/{ushort=274}",
        L"/eXIf/ifd/{ushort=274}",
    };
    for (const wchar_t* query : queries) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(reader->GetMetadataByName(query, &value))) {
            if (value.vt == VT_UI2 && value.uiVal >= 1 && value.uiVal <= 8) {
                orientation = value.uiVal;
            } else if (value.vt == VT_UI4 && value.ulVal >= 1 && value.ulVal <= 8) {
                orientation = static_cast<uint16_t>(value.ulVal);
            }
            PropVariantClear(&value);
            if (orientation != 1) {
                return true;
            }
        } else {
            PropVariantClear(&value);
        }
    }
    return true;
}

}  // namespace mediapeek
