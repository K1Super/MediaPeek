#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "image/image_data.h"

namespace mediapeek {

struct RgbaBitmap {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    bool hasAlpha = false;
    bool isGrayscale = false;
    std::vector<uint8_t> pixels;  // straight RGBA, top-down
};

// 解码到直通 RGBA，并按 EXIF 方向转正。
bool LoadOrientedRgba(const std::wstring& path, const SourceCaps& caps, RgbaBitmap& bitmap,
                      std::wstring& error);

// 90° 倍数旋转 + 水平/垂直翻转；像素置换，不重采样。
bool ApplyD4Transform(const RgbaBitmap& input, int quarterTurns, bool flipHorizontal,
                      bool flipVertical, RgbaBitmap& output, std::wstring& error);

// 使用 WIC 编码；JPEG 质量 0.95，保留源 ICC，并保留 EXIF/XMP 元数据块供随后按字节修补
// 方向与尺寸。PNG/TIFF/BMP 输出不继承源元数据块，避免把已转正像素的旧方向再次写入，
// ICC 色彩配置仍单独复制。
bool EncodeRgba(const std::wstring& sourcePath, const std::wstring& destinationPath,
                const RgbaBitmap& bitmap, SourceContainer container, double jpegQuality,
                std::wstring& error);

// 读取文件中的 EXIF 方向（无方向元数据时返回 1）。
bool ReadOrientationFromFile(const std::wstring& path, uint16_t& orientation,
                             std::wstring& error);

}  // namespace mediapeek
