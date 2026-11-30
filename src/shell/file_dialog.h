#pragma once

#include <windows.h>

#include <optional>
#include <string>

namespace mediapeek {

// 打开系统媒体文件选择器；用户取消或对话框不可用时返回空。
std::optional<std::wstring> PromptOpenMediaFile(HWND owner);

}  // namespace mediapeek
