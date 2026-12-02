#pragma once

#include <string>

namespace mediapeek {

// 清理旧版本会覆盖文件图标的 ProgID/默认应用注册，并仅注册“打开方式”入口。
// 不写 DefaultIcon、Capabilities 或 UserChoice，避免接管文件图标。
void RefreshMediaAssociations();

bool RevealInExplorer(const std::wstring& path, std::wstring& error);

}  // namespace mediapeek
