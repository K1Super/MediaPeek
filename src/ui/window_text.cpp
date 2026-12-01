#include "ui/window_text.h"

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

}  // namespace mediapeek
