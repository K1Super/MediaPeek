#pragma once

#include <windows.h>

#include <optional>
#include <string>

namespace mediapeek {

// 打开系统媒体文件选择器；用户取消或对话框不可用时返回空。
std::optional<std::wstring> PromptOpenMediaFile(HWND owner);
// 音频文件夹选择：目录即专辑，用于「打开文件夹」入口。
std::optional<std::wstring> PromptOpenFolder(HWND owner);
std::optional<std::wstring> PromptSaveImageFile(HWND owner, const std::wstring& defaultName,
                                                const std::wstring& defaultExtension);
std::optional<std::wstring> PromptSaveVideoFile(HWND owner, const std::wstring& defaultName);

}  // namespace mediapeek
