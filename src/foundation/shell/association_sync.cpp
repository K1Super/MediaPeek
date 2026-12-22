#include "foundation/shell/association_sync.h"

#include <cwctype>
#include <string_view>
#include <utility>

namespace mediapeek {
namespace {

constexpr wchar_t kClassesRoot[] = L"Software\\Classes";
constexpr wchar_t kRegisteredApplicationsKey[] = L"Software\\RegisteredApplications";
constexpr wchar_t kRegisteredApplicationName[] = L"MediaPeek";
constexpr wchar_t kCapabilitiesKey[] = L"Software\\MediaPeek\\Capabilities";
constexpr wchar_t kFileAssociationsKey[] = L"Software\\MediaPeek\\Capabilities\\FileAssociations";
constexpr wchar_t kFileExtsKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";
constexpr wchar_t kImageProgId[] = L"MediaPeek.Image";
constexpr wchar_t kVideoProgId[] = L"MediaPeek.Video";
constexpr const wchar_t* kAudioProgId = kMediaPeekAudioProgId;
constexpr wchar_t kAudioProgIdDescription[] = L"MediaPeek 音频";
constexpr wchar_t kApplicationDescription[] = L"图片、视频与音乐查看器";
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
        const std::wstring audioProgIdKey = std::wstring(kClassesRoot) + L"\\" + kAudioProgId;
        const std::wstring audioCommandKey = audioProgIdKey + L"\\shell\\open\\command";
        const bool renamedApplication =
            !EqualsIgnoreCase(target.applicationName, kLegacyApplicationName);

        const bool applicationsKeyExisted = budget.KeyExists(applicationsKey);
        if (budget.exhausted()) {
            return false;
        }

        // 预期值统一走差分写入：值缺失才广播，数据修正保持静默。
        const auto ensureValue = [&](const std::wstring& key, const std::wstring& name,
                                     const std::wstring& desired, bool notifyOnMissing,
                                     bool notifyOnChange) -> bool {
            const RegistryReadResult current = budget.ReadValue(key, name);
            if (budget.exhausted()) {
                return false;
            }
            if (current.hasValue() && current.data == desired) {
                return true;
            }
            if (budget.WriteValue(key, name, desired)) {
                ++result.writes;
                if (notifyOnChange ||
                    (notifyOnMissing && current.state == RegistryReadState::Missing)) {
                    result.notifyRequired = true;
                }
            } else {
                ++result.failures;
            }
            return true;
        };

        const RegistryReadResult friendlyName = budget.ReadValue(applicationsKey, L"FriendlyAppName");
        if (budget.exhausted()) {
            return false;
        }
        if (!friendlyName.hasValue() ||
            !EqualsIgnoreCase(friendlyName.data, kFriendlyApplicationName)) {
            if (!ensureValue(applicationsKey, L"FriendlyAppName", kFriendlyApplicationName,
                             true, false)) {
                return false;
            }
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
                                  target.videoExtensions.size() +
                                  target.audioExtensions.size());
        desiredExtensions.insert(desiredExtensions.end(), target.imageExtensions.begin(),
                                 target.imageExtensions.end());
        desiredExtensions.insert(desiredExtensions.end(), target.videoExtensions.begin(),
                                 target.videoExtensions.end());
        desiredExtensions.insert(desiredExtensions.end(), target.audioExtensions.begin(),
                                 target.audioExtensions.end());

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

        // P0 暂不启用音频关联；只有 P1 音频会话接入后才写入音频能力。
        const bool audioEnabled = !target.audioExtensions.empty();
        if (audioEnabled) {
            for (const std::wstring& extension : target.audioExtensions) {
                if (budget.exhausted()) {
                    return false;
                }
                if (!ensureValue(std::wstring(kClassesRoot) + L"\\" + extension +
                                     L"\\OpenWithProgids",
                                 kAudioProgId, L"", true, false)) {
                    return false;
                }
            }
            if (!ensureValue(audioProgIdKey, L"", kAudioProgIdDescription, true, false) ||
                !ensureValue(audioCommandKey, L"", desiredCommand, true, false)) {
                return false;
            }
            if (!ensureValue(kCapabilitiesKey, L"ApplicationName", kFriendlyApplicationName,
                             true, false) ||
                !ensureValue(kCapabilitiesKey, L"ApplicationDescription",
                             kApplicationDescription, true, false) ||
                !ensureValue(kCapabilitiesKey, L"ApplicationIcon",
                             L"\"" + target.executablePath + L"\",0", true, false)) {
                return false;
            }
            for (const std::wstring& extension : target.audioExtensions) {
                if (!ensureValue(kFileAssociationsKey, extension, kAudioProgId, true, false)) {
                    return false;
                }
            }
            if (!ensureValue(kRegisteredApplicationsKey, kRegisteredApplicationName,
                             kCapabilitiesKey, true, false)) {
                return false;
            }
        }
        if (budget.exhausted()) {
            return false;
        }

        // 清理不再支持的音频扩展名关联值；未启用音频时清空全部旧残留。
        const std::vector<std::wstring> fileAssociations =
            budget.ListValueNames(kFileAssociationsKey);
        if (budget.exhausted()) {
            return false;
        }
        for (const std::wstring& name : fileAssociations) {
            if (budget.exhausted()) {
                return false;
            }
            if (ContainsIgnoreCase(target.audioExtensions, name)) {
                continue;
            }
            const RegistryReadResult current = budget.ReadValue(kFileAssociationsKey, name);
            if (budget.exhausted()) {
                return false;
            }
            if (current.hasValue() && EqualsIgnoreCase(current.data, kAudioProgId)) {
                RecordDelete(budget.DeleteValue(kFileAssociationsKey, name), result);
                // 同一扩展名的“打开方式”值必须一起收敛，否则 Shell 仍会列出本程序。
                RecordDelete(budget.DeleteValue(
                                 std::wstring(kClassesRoot) + L"\\" + name +
                                     L"\\OpenWithProgids",
                                 kAudioProgId),
                             result);
            }
        }
        if (budget.exhausted()) {
            return false;
        }
        if (!audioEnabled) {
            if (budget.KeyExists(audioProgIdKey) &&
                !ReferencedByUserChoice(budget, kAudioProgId)) {
                RecordDelete(budget.DeleteKeyTree(audioProgIdKey), result);
            }
            if (budget.exhausted()) {
                return false;
            }
            // 应用级音频能力一并移除，避免出现在系统默认应用列表。
            RecordDelete(budget.DeleteKeyTree(kCapabilitiesKey), result);
            RecordDelete(budget.DeleteValue(kRegisteredApplicationsKey,
                                            kRegisteredApplicationName),
                         result);
        }

        // 旧图片/视频 OpenWithProgids 值与 ProgID 清理保持原行为。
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
