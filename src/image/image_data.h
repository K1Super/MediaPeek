#pragma once

#include <cstdint>
#include <vector>

namespace mediapeek {

// 像素格式固定为 32 位预乘 BGRA，宽高已按 EXIF 方向转正。
// pixels 的布局为 top-down，stride = width * 4。
struct ImageData {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint32_t sourceOrientation = 1;
    double decodeMs = 0.0;
    std::vector<uint8_t> pixels;
};

}  // namespace mediapeek
