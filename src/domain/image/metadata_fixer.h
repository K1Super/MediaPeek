#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mediapeek {

// 将 JPEG 的 EXIF/XMP 方向归零并更新像素尺寸；删除 IFD1 缩略图。
// 只用于临时文件，成功后由 FileCommit 原子替换。
bool FixJpegMetadataFile(const std::wstring& path, uint32_t width, uint32_t height,
                         std::wstring& error);

// 供单元测试使用的内存版本。
bool FixJpegMetadataBytes(const std::vector<uint8_t>& input, uint32_t width, uint32_t height,
                          std::vector<uint8_t>& output, std::wstring& error);

}  // namespace mediapeek
