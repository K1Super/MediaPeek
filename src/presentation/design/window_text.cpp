#include "presentation/design/window_text.h"

#include "foundation/platform/path_utils.h"

namespace mediapeek {

std::wstring BuildWindowTitle(const std::wstring& currentPath) {
    std::wstring title = L"MediaPeek";
    if (!currentPath.empty()) {
        title += L"    ";
        title += GetFileName(currentPath);
    }
    return title;
}

std::wstring BuildTrackWindowTitle(const std::wstring& title, const std::wstring& artist) {
    std::wstring result = L"MediaPeek";
    if (!title.empty()) {
        result += L"    ";
        result += title;
    }
    if (!artist.empty()) {
        if (!title.empty()) {
            result += L" · ";
        } else {
            result += L"    ";
        }
        result += artist;
    }
    return result;
}

}  // namespace mediapeek
