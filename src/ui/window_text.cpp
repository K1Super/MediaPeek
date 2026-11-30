#include "ui/window_text.h"

#include <cmath>

#include "platform/path_utils.h"

namespace mediapeek {

std::wstring BuildWindowTitle(const std::wstring& currentPath) {
    std::wstring title = L"MediaPeek";
    if (!currentPath.empty()) {
        title += L"    ";
        title += GetFileName(currentPath);
    }
    return title;
}

std::wstring BuildMetaText(bool targetFound, size_t ordinal, size_t count, bool videoActive,
                           bool hasImage, float zoom) {
    std::wstring meta;
    if (targetFound && ordinal > 0) {
        meta = std::to_wstring(ordinal) + L" / " + std::to_wstring(count);
    }
    if (!videoActive && hasImage) {
        if (!meta.empty()) {
            meta += L"    ";
        }
        const int percent = static_cast<int>(std::lround(zoom * 100.0f));
        meta += std::to_wstring(percent) + L"%";
    }
    return meta;
}

}  // namespace mediapeek
