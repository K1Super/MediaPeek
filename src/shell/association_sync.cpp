#include "shell/association_sync.h"

#include <cwctype>
#include <string_view>
#include <utility>

namespace mediapeek {
namespace {

constexpr wchar_t kClassesRoot[] = L"Software\\Classes";
constexpr wchar_t kRegisteredApplicationsKey[] = L"Software\\RegisteredApplications";
constexpr wchar_t kRegisteredApplicationName[] = L"MediaPeek";
constexpr wchar_t kCapabilitiesKey[] = L"Software\\MediaPeek\\Capabilities";
constexpr wchar_t kFileExtsKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";
constexpr wchar_t kImageProgId[] = L"MediaPeek.Image";
constexpr wchar_t kVideoProgId[] = L"MediaPeek.Video";
constexpr wchar_t kLegacyApplicationName[] = L"MediaPeek.exe";
constexpr wchar_t kFriendlyApplicationName[] = L"MediaPeek";
constexpr wchar_t kCommandPlaceholder[] = L"\"%1\"";

bool EqualsIgnoreCase(std::wstring_view left, std::wstring_view right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t index = 0; index < left.size(); ++index) {
        if (std::towlower(left[index]) != std::towlower(right[index])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCase(const std::vector<std::wstring>& values, std::wstring_view target) {
    for (const std::wstring& value : values) {
        if (EqualsIgnoreCase(value, target)) {
            return true;
        }
    }
    return false;
}

std::wstring ApplicationsKey(const std::wstring& applicationName) {
    return std::wstring(kClassesRoot) + L"\\Applications\\" + applicationName;
}

std::wstring ExecutableFromCommand(std::wstring_view command) {
    if (command.size() < 2 || command.front() != L'"') {
        return {};
    }
    const size_t closing = command.find(L'"', 1);
    if (closing == std::wstring_view::npos || closing == 1) {
        return {};
    }
    return std::wstring(command.substr(1, closing - 1));
}

bool IsDotlessFormOfDesired(const std::wstring& name,
                            const std::vector<std::wstring>& desired) {
    if (name.empty() || name.front() == L'.') {
        return false;
    }
    const std::wstring dotted = L"." + name;
    return ContainsIgnoreCase(desired, dotted);
}

// 每次注册表访问都扣减预算，异常环境下也能在有限的调用数内结束。
class BudgetedRegistry {
public:
    BudgetedRegistry(AssociationRegistry& registry, uint32_t budget)
        : registry_(registry), remaining_(budget) {}

    RegistryReadResult ReadValue(const std::wstring& key, const std::wstring& name) {
        if (!Take()) {
            return {};
        }
        return registry_.ReadValue(key, name);
    }

    std::vector<std::wstring> ListValueNames(const std::wstring& key) {
        if (!Take()) {
            return {};
        }
        return registry_.ListValueNames(key);
    }

    std::vector<std::wstring> ListSubKeyNames(const std::wstring& key) {
        if (!Take()) {
            return {};
        }
        return registry_.ListSubKeyNames(key);
    }

    bool KeyExists(const std::wstring& key) {
        if (!Take()) {
            return false;
        }
        return registry_.KeyExists(key);
    }

    bool WriteValue(const std::wstring& key, const std::wstring& name,
                    const std::wstring& data) {
        if (!Take()) {
            return false;
        }
        return registry_.WriteValue(key, name, data);
    }

    RegistryDeleteResult DeleteValue(const std::wstring& key, const std::wstring& name) {
        if (!Take()) {
            return RegistryDeleteResult::NotFound;
        }
        return registry_.DeleteValue(key, name);
    }

    RegistryDeleteResult DeleteKeyTree(const std::wstring& key) {
        if (!Take()) {
            return RegistryDeleteResult::NotFound;
        }
        return registry_.DeleteKeyTree(key);
    }

    bool exhausted() const { return exhausted_; }

private:
    bool Take() {
        if (remaining_ == 0) {
            exhausted_ = true;
            return false;
        }
        --remaining_;
        return true;
    }

    AssociationRegistry& registry_;
    uint32_t remaining_;
    bool exhausted_ = false;
};

void RecordDelete(RegistryDeleteResult status, AssociationSyncResult& result) {
    if (status == RegistryDeleteResult::Deleted) {
        ++result.deletes;
        result.notifyRequired = true;
    } else if (status == RegistryDeleteResult::Failed) {
        ++result.failures;
    }
}

// 旧 ProgID 或旧 Applications 键可能仍被默认应用设置引用；读取失败按“被引用”处理。
bool ReferencedByUserChoice(BudgetedRegistry& registry, const std::wstring& progId) {
    const std::vector<std::wstring> extensions = registry.ListSubKeyNames(kFileExtsKey);
    if (registry.exhausted()) {
        return true;
    }
    for (const std::wstring& extension : extensions) {
        if (registry.exhausted()) {
            return true;
        }
        const RegistryReadResult current = registry.ReadValue(
            std::wstring(kFileExtsKey) + L"\\" + extension + L"\\UserChoice", L"ProgId");
        if (registry.exhausted()) {
            return true;
        }
        if (current.state == RegistryReadState::Error) {
            return true;
        }
        if (current.hasValue() && EqualsIgnoreCase(current.data, progId)) {
            return true;
        }
    }
    return false;
}

}  // namespace

AssociationSyncResult SynchronizeAssociations(
    const AssociationTarget& target, AssociationRegistry& registry,
    const std::function<bool(const std::wstring&)>& executableExists,
    uint32_t operationBudget) {
    AssociationSyncResult result;
    if (operationBudget == 0) {
        operationBudget = 1;
    }
    BudgetedRegistry budget(registry, operationBudget);

    const bool completed = [&]() -> bool {
        const std::wstring applicationsKey = ApplicationsKey(target.applicationName);
        const std::wstring supportedTypesKey = applicationsKey + L"\\SupportedTypes";
        const std::wstring commandKey = applicationsKey + L"\\shell\\open\\command";
        const std::wstring legacyApplicationsKey = ApplicationsKey(kLegacyApplicationName);
        const bool renamedApplication =
            !EqualsIgnoreCase(target.applicationName, kLegacyApplicationName);

        const bool applicationsKeyExisted = budget.KeyExists(applicationsKey);
        if (budget.exhausted()) {
            return false;
        }

        const RegistryReadResult friendlyName =
            budget.ReadValue(applicationsKey, L"FriendlyAppName");
        if (budget.exhausted()) {
            return false;
        }
        if (!friendlyName.hasValue() ||
            !EqualsIgnoreCase(friendlyName.data, kFriendlyApplicationName)) {
            if (budget.WriteValue(applicationsKey, L"FriendlyAppName",
                                  kFriendlyApplicationName)) {
                ++result.writes;
                // 新建键或补上缺失的名称会改变“打开方式”列表内容。
                if (!applicationsKeyExisted || friendlyName.state == RegistryReadState::Missing) {
                    result.notifyRequired = true;
                }
            } else {
                ++result.failures;
            }
        }
        if (budget.exhausted()) {
            return false;
        }

        const std::wstring desiredCommand =
            L"\"" + target.executablePath + L"\" " + kCommandPlaceholder;
        const RegistryReadResult command = budget.ReadValue(commandKey, L"");
        if (budget.exhausted()) {
            return false;
        }
        if (!command.hasValue()) {
            if (budget.WriteValue(commandKey, L"", desiredCommand)) {
                ++result.writes;
                // 已有键补命令只影响启动目标，不改变列表内容，无需刷新 Shell。
                if (!applicationsKeyExisted) {
                    result.notifyRequired = true;
                }
            } else {
                ++result.failures;
            }
        } else if (!EqualsIgnoreCase(command.data, desiredCommand)) {
            const std::wstring previousExecutable = ExecutableFromCommand(command.data);
            if (budget.WriteValue(commandKey, L"", desiredCommand)) {
                ++result.writes;
                // 旧命令仍可执行时不刷新桌面；旧目标失效或无法解析时才通知一次。
                if (!applicationsKeyExisted || previousExecutable.empty() ||
                    !executableExists || !executableExists(previousExecutable)) {
                    result.notifyRequired = true;
                }
            } else {
                ++result.failures;
            }
        }
        if (budget.exhausted()) {
            return false;
        }

        std::vector<std::wstring> desiredExtensions;
        desiredExtensions.reserve(target.imageExtensions.size() +
                                  target.videoExtensions.size());
        desiredExtensions.insert(desiredExtensions.end(), target.imageExtensions.begin(),
                                 target.imageExtensions.end());
        desiredExtensions.insert(desiredExtensions.end(), target.videoExtensions.begin(),
                                 target.videoExtensions.end());

        const std::vector<std::wstring> existingValues =
            budget.ListValueNames(supportedTypesKey);
        if (budget.exhausted()) {
            return false;
        }
        for (const std::wstring& extension : desiredExtensions) {
            if (budget.exhausted()) {
                return false;
            }
            const RegistryReadResult current = budget.ReadValue(supportedTypesKey, extension);
            if (budget.exhausted()) {
                return false;
            }
            if (current.hasValue() && current.data.empty()) {
                continue;
            }
            if (budget.WriteValue(supportedTypesKey, extension, L"")) {
                ++result.writes;
                // 仅值名从无到有时改变列表内容；已有值的类型或数据修正保持静默。
                if (current.state == RegistryReadState::Missing) {
                    result.notifyRequired = true;
                }
            } else {
                ++result.failures;
            }
        }
        if (budget.exhausted()) {
            return false;
        }
        for (const std::wstring& name : existingValues) {
            if (budget.exhausted()) {
                return false;
            }
            if (ContainsIgnoreCase(desiredExtensions, name) ||
                !IsDotlessFormOfDesired(name, desiredExtensions)) {
                continue;
            }
            RecordDelete(budget.DeleteValue(supportedTypesKey, name), result);
        }
        if (budget.exhausted()) {
            return false;
        }

        for (const std::wstring& extension : target.imageExtensions) {
            if (budget.exhausted()) {
                return false;
            }
            RecordDelete(budget.DeleteValue(
                             std::wstring(kClassesRoot) + L"\\" + extension +
                                 L"\\OpenWithProgids",
                             kImageProgId),
                         result);
        }
        for (const std::wstring& extension : target.videoExtensions) {
            if (budget.exhausted()) {
                return false;
            }
            RecordDelete(budget.DeleteValue(
                             std::wstring(kClassesRoot) + L"\\" + extension +
                                 L"\\OpenWithProgids",
                             kVideoProgId),
                         result);
        }
        if (budget.exhausted()) {
            return false;
        }

        if (budget.KeyExists(std::wstring(kClassesRoot) + L"\\" + kImageProgId) &&
            !ReferencedByUserChoice(budget, kImageProgId)) {
            RecordDelete(budget.DeleteKeyTree(std::wstring(kClassesRoot) + L"\\" +
                                              kImageProgId),
                         result);
        }
        if (budget.exhausted()) {
            return false;
        }
        if (budget.KeyExists(std::wstring(kClassesRoot) + L"\\" + kVideoProgId) &&
            !ReferencedByUserChoice(budget, kVideoProgId)) {
            RecordDelete(budget.DeleteKeyTree(std::wstring(kClassesRoot) + L"\\" +
                                              kVideoProgId),
                         result);
        }
        if (budget.exhausted()) {
            return false;
        }

        RecordDelete(budget.DeleteKeyTree(applicationsKey + L"\\DefaultIcon"), result);
        if (renamedApplication) {
            RecordDelete(budget.DeleteKeyTree(legacyApplicationsKey + L"\\DefaultIcon"),
                         result);
        }
        RecordDelete(budget.DeleteKeyTree(kCapabilitiesKey), result);
        RecordDelete(budget.DeleteValue(kRegisteredApplicationsKey,
                                        kRegisteredApplicationName),
                     result);
        if (budget.exhausted()) {
            return false;
        }

        if (renamedApplication && budget.KeyExists(legacyApplicationsKey) &&
            !ReferencedByUserChoice(budget, L"Applications\\MediaPeek.exe")) {
            RecordDelete(budget.DeleteKeyTree(legacyApplicationsKey), result);
        }
        return !budget.exhausted();
    }();

    if (!completed) {
        result.budgetExceeded = true;
        ++result.failures;
    }
    return result;
}

}  // namespace mediapeek
