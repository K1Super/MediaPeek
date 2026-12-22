#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "foundation/shell/association_sync.h"

namespace mediapeek {

enum class DefaultPlayerState {
    Ours,
    Other,
    None,
};

// 只读检查单个音频扩展名的默认关联：UserChoice -> HKCU Classes -> HKLM Classes。
// 检测失败按 None 处理，不阻塞引导。
DefaultPlayerState QueryDefaultPlayerState(AssociationRegistry& registry,
                                           const std::wstring& extension);

// 聚合检查全部音频扩展名：全部为 Ours 才算完成；任一 Other 返回 Other，否则 None。
DefaultPlayerState QueryDefaultPlayerState(AssociationRegistry& registry,
                                           const std::vector<std::wstring>& extensions);

// 按顺序尝试打开系统默认应用设置、旧版关联界面、打开方式对话框；全部失败返回 false。
bool LaunchDefaultPlayerGuide(HWND owner, const std::wstring& currentPath,
                              const std::wstring& fallbackExtension, std::wstring& error);

}  // namespace mediapeek
