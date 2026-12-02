#pragma once

#include <string>

#include "shell/association_sync.h"

namespace mediapeek {

// 保证 MediaPeek 出现在“打开方式”中：只维护 Applications 入口与 SupportedTypes，
// 不写 UserChoice、DefaultIcon、Capabilities，不接管默认应用与文件图标。
// 仅在注册内容需要刷新 Shell 时广播一次关联变更；任何路径都不会删除应用设置。
AssociationSyncResult EnsureMediaAssociations();

bool RevealInExplorer(const std::wstring& path, std::wstring& error);

}  // namespace mediapeek
