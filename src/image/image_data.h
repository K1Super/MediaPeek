#pragma once

#include <cstdint>
#include <vector>

namespace mediapeek {

enum class SourceContainer : uint8_t {
    Unknown,
    Jpeg,
    Png,
    Bmp,
    Tiff,
    Gif,
    Webp,
    Heif,
    Avif,
    Ico,
};

// 源文件能力信息。浏览解码时采集，编辑保存只依赖这里的真实尺寸，
// 绝不使用预览纹理尺寸。
struct SourceCaps {
    uint32_t storedWidth = 0;
    uint32_t storedHeight = 0;
    uint32_t logicalWidth = 0;
    uint32_t logicalHeight = 0;
    uint16_t orientation = 1;
    bool previewDownscaled = false;
    SourceContainer container = SourceContainer::Unknown;
    uint16_t bitsPerComponent = 8;
    uint16_t componentCount = 0;
    bool hasAlpha = false;
    bool isIndexed = false;
    bool isCmyk = false;
    bool isProgressive = false;
    bool isArithmetic = false;
    bool hasMpf = false;
    bool jpegHeaderValid = false;
    uint32_t frameCount = 1;
    uint32_t colorContextCount = 0;
};

// 像素格式固定为 32 位预乘 BGRA，宽高已按 EXIF 方向转正。
// pixels 的布局为 top-down，stride = width * 4。
// width/height 是显示用预览尺寸；sourceCaps 保存真实源尺寸与能力。
struct ImageData {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint32_t sourceOrientation = 1;
    double decodeMs = 0.0;
    SourceCaps sourceCaps;
    std::vector<uint8_t> pixels;
};

}  // namespace mediapeek
