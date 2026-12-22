#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "domain/image/exif_transform.h"

namespace mediapeek {

struct JpegInspection {
    bool ok = false;
    bool perfect = false;
    bool progressive = false;
    bool arithmetic = false;
    uint32_t width = 0;
    uint32_t height = 0;
    int componentCount = 0;
    int maxHorizontalSampling = 1;
    int maxVerticalSampling = 1;
};

bool InspectJpegBytes(const std::vector<uint8_t>& source, Dihedral transform,
                      JpegInspection& inspection, std::wstring& error);

// 成功时返回 true。perfect=false 表示该变换无法同时保持尺寸与全部像素，
// 此时 out 为空，调用方必须选择无损另存或高质量重编码，不能静默继续。
bool TransformJpegBytes(const std::vector<uint8_t>& source, Dihedral transform,
                        std::vector<uint8_t>& out, bool& perfect, std::wstring& error);

bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out, std::wstring& error);
bool WriteWholeFile(const std::wstring& path, const uint8_t* data, size_t size,
                    std::wstring& error);

}  // namespace mediapeek
