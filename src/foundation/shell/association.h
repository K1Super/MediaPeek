#pragma once

#include <string>

#include "foundation/shell/association_sync.h"

namespace mediapeek {

// 保证 MediaPeek 出现在“打开方式”与系统默认应用列表中：维护 Applications 入口、
// SupportedTypes、音频 ProgID、OpenWithProgids、Capabilities 与 RegisteredApplications。
// 音频关联在 P1 播放闭环落地后启用；标签解析与播放失败不会回滚关联。
// 不写 UserChoice、不写扩展名默认值、不接管文件图标；默认播放器由用户在系统界面确认。
// 仅在注册内容需要刷新 Shell 时广播一次关联变更；任何路径都不会删除应用设置。
AssociationSyncResult EnsureMediaAssociations();

bool RevealInExplorer(const std::wstring& path, std::wstring& error);

}  // namespace mediapeek
