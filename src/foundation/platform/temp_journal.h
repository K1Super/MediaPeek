#pragma once

#include <string>

namespace mediapeek {

// 记录覆盖保存期间创建的临时文件；启动时仅清理符合本应用命名规则的残留。
class TempJournal {
public:
    static void CleanupStale();
    static bool Record(const std::wstring& path, std::wstring& error);
    static void Forget(const std::wstring& path);
};

}  // namespace mediapeek
