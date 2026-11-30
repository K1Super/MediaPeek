#pragma once

#include <cstddef>
#include <string>

namespace mediapeek {

std::wstring BuildWindowTitle(const std::wstring& currentPath);
std::wstring BuildMetaText(bool targetFound, size_t ordinal, size_t count, bool videoActive,
                           bool hasImage, float zoom);

}  // namespace mediapeek
