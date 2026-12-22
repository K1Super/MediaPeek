#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace mediapeek {

// 从 JPEG 头部有界读取的能力信息，用于决定编辑路径。
struct JpegHeaderInfo {
    bool isJpeg = false;
    bool progressive = false;
    bool arithmetic = false;
    bool hasMpf = false;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t precision = 8;
    uint8_t componentCount = 0;
};

// 只解析内存中的字节，不访问文件系统。
bool ProbeJpegHeader(const uint8_t* data, size_t size, JpegHeaderInfo& info);

// 最多读取 256KB；失败时 error 为可展示中文信息。
bool ProbeJpegHeaderFile(const std::wstring& path, JpegHeaderInfo& info, std::wstring& error);

}  // namespace mediapeek
