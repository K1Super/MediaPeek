#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mediapeek {

inline constexpr wchar_t kMediaPeekAudioProgId[] = L"MediaPeek.Audio";

// 注册表读取结果区分缺失、有效值与类型不符；类型不符会按需重写为 REG_SZ。
enum class RegistryReadState {
    Missing,
    Value,
    TypeMismatch,
    Error,
};

struct RegistryReadResult {
    RegistryReadState state = RegistryReadState::Missing;
    std::wstring data;

    bool hasValue() const { return state == RegistryReadState::Value; }
};

enum class RegistryDeleteResult {
    Deleted,
    NotFound,
    Failed,
};

// 关联维护只通过该接口访问 HKCU；生产实现见 Win32AssociationRegistry。
class AssociationRegistry {
public:
    virtual ~AssociationRegistry() = default;

    virtual RegistryReadResult ReadValue(const std::wstring& key, const std::wstring& name) = 0;
    // 只读检查 HKLM 默认关联，不提供任何 HKLM 写入能力。
    virtual RegistryReadResult ReadValueHklm(const std::wstring& key,
                                             const std::wstring& name) {
        (void)key;
        (void)name;
        return {};
    }
    virtual std::vector<std::wstring> ListValueNames(const std::wstring& key) = 0;
    virtual std::vector<std::wstring> ListSubKeyNames(const std::wstring& key) = 0;
    virtual bool KeyExists(const std::wstring& key) = 0;
    virtual bool WriteValue(const std::wstring& key, const std::wstring& name,
                            const std::wstring& data) = 0;
    virtual RegistryDeleteResult DeleteValue(const std::wstring& key,
                                             const std::wstring& name) = 0;
    virtual RegistryDeleteResult DeleteKeyTree(const std::wstring& key) = 0;
};

struct AssociationTarget {
    // 已规范化的完整路径，用于生成“打开方式”的启动命令。
    std::wstring executablePath;
    // 可执行文件名，用于定位 Applications 注册键。
    std::wstring applicationName;
    // 含前导点的扩展名，SupportedTypes 的值名必须保持该形式。
    std::vector<std::wstring> imageExtensions;
    std::vector<std::wstring> videoExtensions;
    // 音频扩展名：额外维护 ProgID、OpenWithProgids、Capabilities 与 RegisteredApplications。
    std::vector<std::wstring> audioExtensions;
};

struct AssociationSyncResult {
    uint32_t writes = 0;
    uint32_t deletes = 0;
    uint32_t failures = 0;
    // 表示需要一次 Shell 关联刷新；稳态为零。
    bool notifyRequired = false;
    // 注册表操作数超过预算，本次未完成全部收敛。
    bool budgetExceeded = false;
};

// 只读快照后仅写入差异：稳态零写入、零通知。
// executableExists 用于判断旧启动命令是否仍可执行，避免无意义的桌面刷新。
// operationBudget 限制单次同步的注册表操作数，防止异常环境拖慢启动。
AssociationSyncResult SynchronizeAssociations(
    const AssociationTarget& target, AssociationRegistry& registry,
    const std::function<bool(const std::wstring&)>& executableExists,
    uint32_t operationBudget = 2048);

}  // namespace mediapeek
