#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "foundation/shell/association_registry_win32.h"
#include "foundation/shell/association_sync.h"
#include "foundation/shell/default_player.h"

namespace {

using mediapeek::AssociationRegistry;
using mediapeek::AssociationSyncResult;
using mediapeek::AssociationTarget;
using mediapeek::RegistryDeleteResult;
using mediapeek::RegistryReadResult;
using mediapeek::RegistryReadState;

int failures = 0;

constexpr wchar_t kAppKey[] =
    L"Software\\Classes\\Applications\\MediaPeek.exe";
constexpr wchar_t kSupportedTypesKey[] =
    L"Software\\Classes\\Applications\\MediaPeek.exe\\SupportedTypes";
constexpr wchar_t kCommandKey[] =
    L"Software\\Classes\\Applications\\MediaPeek.exe\\shell\\open\\command";
constexpr wchar_t kLegacyApplicationKey[] =
    L"Software\\Classes\\Applications\\MediaPeek.exe";
constexpr wchar_t kEditKey[] = L"Software\\MediaPeek\\Edit";
constexpr wchar_t kCapabilitiesKey[] = L"Software\\MediaPeek\\Capabilities";
constexpr wchar_t kFileAssociationsKey[] =
    L"Software\\MediaPeek\\Capabilities\\FileAssociations";
constexpr wchar_t kRegisteredApplicationsKey[] = L"Software\\RegisteredApplications";
constexpr wchar_t kAudioProgId[] = L"MediaPeek.Audio";
constexpr wchar_t kAudioProgIdKey[] = L"Software\\Classes\\MediaPeek.Audio";
constexpr wchar_t kFileExtsRoot[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";

void Check(bool condition, const char* message) {
    if (!condition) {
        std::printf("FAILED: %s\n", message);
        ++failures;
    }
}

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

bool StartsWithIgnoreCase(std::wstring_view text, std::wstring_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (size_t index = 0; index < prefix.size(); ++index) {
        if (std::towlower(text[index]) != std::towlower(prefix[index])) {
            return false;
        }
    }
    return true;
}

struct CaseInsensitiveLess {
    bool operator()(const std::wstring& left, const std::wstring& right) const {
        const size_t count = std::min(left.size(), right.size());
        for (size_t index = 0; index < count; ++index) {
            const wint_t leftChar = std::towlower(left[index]);
            const wint_t rightChar = std::towlower(right[index]);
            if (leftChar != rightChar) {
                return leftChar < rightChar;
            }
        }
        return left.size() < right.size();
    }
};

struct FakeValue {
    std::wstring data;
    DWORD type = REG_SZ;
};

struct FakeKey {
    std::map<std::wstring, FakeValue, CaseInsensitiveLess> values;
};

class FakeRegistry final : public AssociationRegistry {
public:
    RegistryReadResult ReadValue(const std::wstring& key,
                                 const std::wstring& name) override {
        const auto keyIt = keys_.find(key);
        if (keyIt == keys_.end()) {
            return {RegistryReadState::Missing, {}};
        }
        if (errorReadKeys_.find(key) != errorReadKeys_.end()) {
            return {RegistryReadState::Error, {}};
        }
        const auto valueIt = keyIt->second.values.find(name);
        if (valueIt == keyIt->second.values.end()) {
            return {RegistryReadState::Missing, {}};
        }
        if (valueIt->second.type != REG_SZ) {
            return {RegistryReadState::TypeMismatch, {}};
        }
        return {RegistryReadState::Value, valueIt->second.data};
    }

    RegistryReadResult ReadValueHklm(const std::wstring& key,
                                     const std::wstring& name) override {
        const auto keyIt = hklmKeys_.find(key);
        if (keyIt == hklmKeys_.end()) {
            return {RegistryReadState::Missing, {}};
        }
        const auto valueIt = keyIt->second.values.find(name);
        if (valueIt == keyIt->second.values.end()) {
            return {RegistryReadState::Missing, {}};
        }
        if (valueIt->second.type != REG_SZ) {
            return {RegistryReadState::TypeMismatch, {}};
        }
        return {RegistryReadState::Value, valueIt->second.data};
    }

    std::vector<std::wstring> ListValueNames(const std::wstring& key) override {
        std::vector<std::wstring> names;
        const auto keyIt = keys_.find(key);
        if (keyIt == keys_.end()) {
            return names;
        }
        for (const auto& entry : keyIt->second.values) {
            names.push_back(entry.first);
        }
        return names;
    }

    std::vector<std::wstring> ListSubKeyNames(const std::wstring& key) override {
        std::set<std::wstring, CaseInsensitiveLess> children;
        const std::wstring prefix = key + L"\\";
        for (const auto& entry : keys_) {
            if (entry.first.size() <= prefix.size() ||
                !StartsWithIgnoreCase(entry.first, prefix)) {
                continue;
            }
            const std::wstring rest = entry.first.substr(prefix.size());
            const size_t slash = rest.find(L'\\');
            children.insert(slash == std::wstring::npos ? rest : rest.substr(0, slash));
        }
        return {children.begin(), children.end()};
    }

    bool KeyExists(const std::wstring& key) override { return HasKey(key); }

    bool WriteValue(const std::wstring& key, const std::wstring& name,
                    const std::wstring& data) override {
        if (failAllWrites_ || failWriteKeys_.find(key) != failWriteKeys_.end()) {
            return false;
        }
        keys_[key].values[name] = FakeValue{data, REG_SZ};
        return true;
    }

    RegistryDeleteResult DeleteValue(const std::wstring& key,
                                     const std::wstring& name) override {
        const auto keyIt = keys_.find(key);
        if (keyIt == keys_.end()) {
            return RegistryDeleteResult::NotFound;
        }
        const auto valueIt = keyIt->second.values.find(name);
        if (valueIt == keyIt->second.values.end()) {
            return RegistryDeleteResult::NotFound;
        }
        keyIt->second.values.erase(valueIt);
        return RegistryDeleteResult::Deleted;
    }

    RegistryDeleteResult DeleteKeyTree(const std::wstring& key) override {
        bool removed = false;
        const std::wstring prefix = key + L"\\";
        for (auto it = keys_.begin(); it != keys_.end();) {
            if (EqualsIgnoreCase(it->first, key) || StartsWithIgnoreCase(it->first, prefix)) {
                it = keys_.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        return removed ? RegistryDeleteResult::Deleted : RegistryDeleteResult::NotFound;
    }

    void SetValue(const std::wstring& key, const std::wstring& name,
                  const std::wstring& data, DWORD type = REG_SZ) {
        keys_[key].values[name] = FakeValue{data, type};
    }

    void SetHklmValue(const std::wstring& key, const std::wstring& name,
                      const std::wstring& data, DWORD type = REG_SZ) {
        hklmKeys_[key].values[name] = FakeValue{data, type};
    }

    void RemoveValue(const std::wstring& key, const std::wstring& name) {
        const auto keyIt = keys_.find(key);
        if (keyIt != keys_.end()) {
            keyIt->second.values.erase(name);
        }
    }

    void FailAllWrites() { failAllWrites_ = true; }
    void FailWritesTo(const std::wstring& key) { failWriteKeys_.insert(key); }
    void FailReadsFrom(const std::wstring& key) { errorReadKeys_.insert(key); }

    bool HasKey(const std::wstring& key) const {
        if (keys_.find(key) != keys_.end()) {
            return true;
        }
        const std::wstring prefix = key + L"\\";
        for (const auto& entry : keys_) {
            if (entry.first.size() > prefix.size() &&
                StartsWithIgnoreCase(entry.first, prefix)) {
                return true;
            }
        }
        return false;
    }

    bool HasValue(const std::wstring& key, const std::wstring& name) const {
        const auto keyIt = keys_.find(key);
        if (keyIt == keys_.end()) {
            return false;
        }
        return keyIt->second.values.find(name) != keyIt->second.values.end();
    }

    std::wstring GetValue(const std::wstring& key, const std::wstring& name) const {
        const auto keyIt = keys_.find(key);
        if (keyIt == keys_.end()) {
            return {};
        }
        const auto valueIt = keyIt->second.values.find(name);
        return valueIt == keyIt->second.values.end() ? std::wstring{} : valueIt->second.data;
    }

private:
    std::map<std::wstring, FakeKey, CaseInsensitiveLess> keys_;
    std::map<std::wstring, FakeKey, CaseInsensitiveLess> hklmKeys_;
    std::set<std::wstring, CaseInsensitiveLess> failWriteKeys_;
    std::set<std::wstring, CaseInsensitiveLess> errorReadKeys_;
    bool failAllWrites_ = false;
};

AssociationTarget MakeTarget(const std::wstring& executablePath,
                             const std::wstring& applicationName = L"MediaPeek.exe") {
    AssociationTarget target;
    target.executablePath = executablePath;
    target.applicationName = applicationName;
    target.imageExtensions = {L".jpg", L".png"};
    target.videoExtensions = {L".mp4"};
    target.audioExtensions = {L".flac"};
    return target;
}

AssociationSyncResult RunSync(
    FakeRegistry& registry, const AssociationTarget& target,
    const std::function<bool(const std::wstring&)>& executableExists,
    uint32_t operationBudget = 2048) {
    return mediapeek::SynchronizeAssociations(target, registry, executableExists,
                                              operationBudget);
}

AssociationSyncResult RunSync(FakeRegistry& registry, const AssociationTarget& target) {
    return RunSync(registry, target, [](const std::wstring&) { return true; });
}

void TestInitialRegistration() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    const AssociationSyncResult result = RunSync(registry, target);

    Check(result.writes == 14, "initial registration writes");
    Check(result.deletes == 0, "initial registration deletes");
    Check(result.failures == 0, "initial registration failures");
    Check(result.notifyRequired, "initial registration notify");
    Check(registry.GetValue(kAppKey, L"FriendlyAppName") == L"MediaPeek",
          "friendly name written");
    Check(registry.GetValue(kCommandKey, L"") == L"\"C:\\Apps\\MediaPeek.exe\" \"%1\"",
          "command written");
    Check(registry.HasValue(kSupportedTypesKey, L".jpg"), "jpg supported");
    Check(registry.HasValue(kSupportedTypesKey, L".png"), "png supported");
    Check(registry.HasValue(kSupportedTypesKey, L".mp4"), "mp4 supported");
    Check(registry.HasValue(kSupportedTypesKey, L".flac"), "flac supported");
    Check(!registry.HasValue(kSupportedTypesKey, L"jpg"), "dotless jpg absent");
    Check(!registry.HasKey(std::wstring(kAppKey) + L"\\DefaultIcon"),
          "default icon not created");
    Check(registry.HasKey(kCapabilitiesKey), "capabilities created");
    Check(registry.GetValue(kFileAssociationsKey, L".flac") == kAudioProgId,
          "audio file association declared");
    Check(registry.HasValue(kRegisteredApplicationsKey, L"MediaPeek"),
          "registered applications created");
    Check(registry.HasKey(kAudioProgIdKey), "audio progid created");
    Check(registry.GetValue(std::wstring(kAudioProgIdKey) + L"\\shell\\open\\command", L"") ==
              L"\"C:\\Apps\\MediaPeek.exe\" \"%1\"",
          "audio progid command");
    Check(registry.HasValue(L"Software\\Classes\\.flac\\OpenWithProgids", kAudioProgId),
          "audio open with progid");
    Check(!registry.HasKey(kFileExtsRoot), "user choice never written");
}

void TestSteadyState() {
    FakeRegistry registry;
    registry.SetValue(kEditKey, L"SkipOverwriteConfirmation", L"1");
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);
    const AssociationSyncResult second = RunSync(registry, target);

    Check(second.writes == 0, "steady state writes");
    Check(second.deletes == 0, "steady state deletes");
    Check(!second.notifyRequired, "steady state notify");
    Check(registry.GetValue(kEditKey, L"SkipOverwriteConfirmation") == L"1",
          "edit setting preserved");
    Check(registry.HasKey(L"Software\\MediaPeek"), "settings root preserved");
}

void TestDotlessLegacyValues() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);
    registry.SetValue(kSupportedTypesKey, L"jpg", L"");

    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.deletes == 1, "dotless value deleted");
    Check(result.notifyRequired, "dotless cleanup notify");
    Check(!registry.HasValue(kSupportedTypesKey, L"jpg"), "dotless value removed");
    Check(registry.HasValue(kSupportedTypesKey, L".jpg"), "dotted value kept");
}

void TestUnknownValuesKept() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);
    registry.SetValue(kSupportedTypesKey, L".xyz", L"");

    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.deletes == 0, "unknown value not deleted");
    Check(!result.notifyRequired, "unknown value no notify");
    Check(registry.HasValue(kSupportedTypesKey, L".xyz"), "unknown value kept");
}

void TestSupportedTypesCorrection() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);
    registry.SetValue(kSupportedTypesKey, L".jpg", L"x");
    registry.SetValue(kSupportedTypesKey, L".png", L"", REG_EXPAND_SZ);

    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.writes == 2, "supported data corrected");
    Check(!result.notifyRequired, "data correction silent");
    Check(registry.GetValue(kSupportedTypesKey, L".jpg").empty(), "jpg data cleared");
    Check(registry.GetValue(kSupportedTypesKey, L".png").empty(), "png type corrected");
}

void TestFriendlyNameCorrection() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);
    registry.SetValue(kAppKey, L"FriendlyAppName", L"Other");

    AssociationSyncResult result = RunSync(registry, target);
    Check(result.writes == 1, "friendly name corrected");
    Check(!result.notifyRequired, "friendly name correction silent");
    Check(registry.GetValue(kAppKey, L"FriendlyAppName") == L"MediaPeek",
          "friendly name value");

    registry.RemoveValue(kAppKey, L"FriendlyAppName");
    result = RunSync(registry, target);
    Check(result.writes == 1, "friendly name recreated");
    Check(result.notifyRequired, "friendly name recreation notify");
}

void TestCommandChanges() {
    FakeRegistry registry;
    std::set<std::wstring> existingPaths = {L"C:\\A\\MediaPeek.exe"};
    const auto executableExists = [&existingPaths](const std::wstring& path) {
        return existingPaths.find(path) != existingPaths.end();
    };

    RunSync(registry, MakeTarget(L"C:\\A\\MediaPeek.exe"), executableExists);

    const AssociationSyncResult moved = RunSync(
        registry, MakeTarget(L"C:\\B\\MediaPeek.exe"), executableExists);
    Check(moved.writes == 3, "command moved writes");
    Check(!moved.notifyRequired, "existing old target stays silent");
    Check(registry.GetValue(std::wstring(kAudioProgIdKey) + L"\\shell\\open\\command", L"") ==
              L"\"C:\\B\\MediaPeek.exe\" \"%1\"",
          "audio progid command moved");

    existingPaths.erase(L"C:\\B\\MediaPeek.exe");
    const AssociationSyncResult missing = RunSync(
        registry, MakeTarget(L"C:\\C\\MediaPeek.exe"), executableExists);
    Check(missing.writes == 3, "command missing writes");
    Check(missing.notifyRequired, "missing old target notify");

    registry.RemoveValue(kCommandKey, L"");
    const AssociationSyncResult recreated = RunSync(
        registry, MakeTarget(L"C:\\C\\MediaPeek.exe"), executableExists);
    Check(recreated.writes == 1, "missing command recreated");
    Check(!recreated.notifyRequired, "missing command silent");
}

void TestLegacyCleanup() {
    FakeRegistry registry;
    registry.SetValue(kEditKey, L"SkipOverwriteConfirmation", L"1");
    registry.SetValue(L"Software\\Classes\\MediaPeek.Image", L"", L"");
    registry.SetValue(L"Software\\Classes\\MediaPeek.Image\\DefaultIcon", L"", L"C:\\old.ico");
    registry.SetValue(L"Software\\Classes\\MediaPeek.Video", L"", L"");
    registry.SetValue(L"Software\\Classes\\Applications\\MediaPeek.exe\\DefaultIcon", L"",
                      L"C:\\old.ico");
    registry.SetValue(L"Software\\MediaPeek\\Capabilities", L"ApplicationName", L"MediaPeek");
    registry.SetValue(L"Software\\RegisteredApplications", L"MediaPeek",
                      L"Software\\MediaPeek\\Capabilities");
    registry.SetValue(L"Software\\Classes\\.jpg\\OpenWithProgids", L"MediaPeek.Image", L"");
    registry.SetValue(L"Software\\Classes\\.mp4\\OpenWithProgids", L"MediaPeek.Video", L"");

    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.deletes == 5, "legacy cleanup deletes");
    Check(result.writes == 12, "legacy cleanup writes");
    Check(result.notifyRequired, "legacy cleanup notify");
    Check(!registry.HasKey(L"Software\\Classes\\MediaPeek.Image"), "image progid removed");
    Check(!registry.HasKey(L"Software\\Classes\\MediaPeek.Video"), "video progid removed");
    Check(!registry.HasKey(std::wstring(kAppKey) + L"\\DefaultIcon"),
          "default icon removed");
    Check(registry.HasKey(kCapabilitiesKey), "capabilities preserved");
    Check(registry.GetValue(kCapabilitiesKey, L"ApplicationDescription").size() > 0,
          "capabilities description ensured");
    Check(registry.HasValue(kRegisteredApplicationsKey, L"MediaPeek"),
          "registered application preserved");
    Check(!registry.HasValue(L"Software\\Classes\\.jpg\\OpenWithProgids",
                             L"MediaPeek.Image"),
          "image open-with value removed");
    Check(!registry.HasValue(L"Software\\Classes\\.mp4\\OpenWithProgids",
                             L"MediaPeek.Video"),
          "video open-with value removed");
    Check(registry.GetValue(kEditKey, L"SkipOverwriteConfirmation") == L"1",
          "edit preserved after cleanup");
    Check(registry.HasKey(L"Software\\MediaPeek"), "settings root kept after cleanup");

    const AssociationSyncResult second = RunSync(registry, target);
    Check(second.writes == 0, "second cleanup writes");
    Check(second.deletes == 0, "second cleanup deletes");
    Check(!second.notifyRequired, "second cleanup notify");
}

void TestUserChoiceGuard() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);

    registry.SetValue(L"Software\\Classes\\MediaPeek.Image", L"", L"");
    registry.SetValue(std::wstring(kFileExtsRoot) + L"\\.jpg\\UserChoice", L"ProgId",
                      L"MediaPeek.Image");
    const AssociationSyncResult referenced = RunSync(registry, target);
    Check(registry.HasKey(L"Software\\Classes\\MediaPeek.Image"),
          "referenced progid kept");
    Check(!referenced.notifyRequired, "referenced progid no notify");

    registry.FailReadsFrom(std::wstring(kFileExtsRoot) + L"\\.jpg\\UserChoice");
    const AssociationSyncResult unreadable = RunSync(registry, target);
    Check(registry.HasKey(L"Software\\Classes\\MediaPeek.Image"),
          "unreadable user choice keeps progid");
    Check(!unreadable.notifyRequired, "unreadable user choice no notify");
}

void TestRenamedExecutable() {
    FakeRegistry registry;
    registry.SetValue(kLegacyApplicationKey, L"FriendlyAppName", L"MediaPeek");
    const AssociationTarget renamed =
        MakeTarget(L"C:\\Apps\\Renamed.exe", L"Renamed.exe");

    const AssociationSyncResult result = RunSync(registry, renamed);
    Check(result.writes == 14, "renamed registration writes");
    Check(result.notifyRequired, "renamed registration notify");
    Check(!registry.HasKey(kLegacyApplicationKey), "legacy application key removed");
    Check(registry.HasKey(L"Software\\Classes\\Applications\\Renamed.exe"),
          "renamed application key created");

    FakeRegistry guarded;
    guarded.SetValue(kLegacyApplicationKey, L"FriendlyAppName", L"MediaPeek");
    guarded.SetValue(std::wstring(kFileExtsRoot) + L"\\.png\\UserChoice", L"ProgId",
                     L"Applications\\MediaPeek.exe");
    const AssociationSyncResult guardedResult = RunSync(guarded, renamed);
    Check(guarded.HasKey(kLegacyApplicationKey), "referenced application key kept");
    Check(guardedResult.writes == 14, "guarded registration writes");
}

void TestWriteFailure() {
    FakeRegistry registry;
    registry.FailAllWrites();
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.writes == 0, "failed writes count");
    Check(result.failures > 0, "failed writes failures");
    Check(!result.notifyRequired, "failed writes no notify");

    FakeRegistry partial;
    partial.FailWritesTo(kSupportedTypesKey);
    const AssociationSyncResult partialResult = RunSync(partial, target);
    Check(partialResult.writes == 10, "partial writes succeeded");
    Check(partialResult.failures == 4, "partial writes failures");
    Check(partialResult.notifyRequired, "partial writes notify");
}

void TestAudioDisabledCleanup() {
    FakeRegistry registry;
    AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    target.audioExtensions.clear();
    registry.SetValue(kAudioProgIdKey, L"", L"MediaPeek 音频");
    registry.SetValue(std::wstring(kAudioProgIdKey) + L"\\shell\\open\\command", L"",
                      L"\"C:\\Apps\\MediaPeek.exe\" \"%1\"");
    registry.SetValue(kFileAssociationsKey, L".flac", kAudioProgId);
    registry.SetValue(L"Software\\Classes\\.flac\\OpenWithProgids", kAudioProgId, L"");
    registry.SetValue(kCapabilitiesKey, L"ApplicationName", L"MediaPeek");
    registry.SetValue(kRegisteredApplicationsKey, L"MediaPeek", kCapabilitiesKey);

    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.writes == 5, "audio disabled writes");
    Check(result.deletes == 5, "audio disabled cleanup deletes");
    Check(result.notifyRequired, "audio disabled cleanup notify");
    Check(!registry.HasValue(kFileAssociationsKey, L".flac"),
          "audio disabled file association removed");
    Check(!registry.HasValue(L"Software\\Classes\\.flac\\OpenWithProgids", kAudioProgId),
          "audio disabled open with removed");
    Check(!registry.HasKey(kAudioProgIdKey), "audio disabled progid removed");
    Check(!registry.HasKey(kCapabilitiesKey), "audio disabled capabilities removed");
    Check(!registry.HasValue(kRegisteredApplicationsKey, L"MediaPeek"),
          "audio disabled registered application removed");

    const AssociationSyncResult second = RunSync(registry, target);
    Check(second.writes == 0, "audio disabled steady writes");
    Check(second.deletes == 0, "audio disabled steady deletes");
    Check(!second.notifyRequired, "audio disabled steady notify");
}

void TestAudioStaleCleanup() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    RunSync(registry, target);
    registry.SetValue(kFileAssociationsKey, L".wma", kAudioProgId);
    registry.SetValue(L"Software\\Classes\\.wma\\OpenWithProgids", kAudioProgId, L"");

    const AssociationSyncResult result = RunSync(registry, target);
    Check(result.deletes == 2, "stale audio association deleted");
    Check(result.notifyRequired, "stale audio association notify");
    Check(!registry.HasValue(kFileAssociationsKey, L".wma"),
          "stale audio association removed");
    Check(!registry.HasValue(L"Software\\Classes\\.wma\\OpenWithProgids", kAudioProgId),
          "stale audio open with removed");
    Check(registry.GetValue(kFileAssociationsKey, L".flac") == kAudioProgId,
          "desired audio association kept");
}

void TestOperationBudget() {
    FakeRegistry registry;
    const AssociationTarget target = MakeTarget(L"C:\\Apps\\MediaPeek.exe");
    const AssociationSyncResult result = RunSync(registry, target, [](const std::wstring&) {
        return true;
    }, 1);
    Check(result.budgetExceeded, "budget exceeded flag");
    Check(result.failures > 0, "budget exceeded failures");
}

void TestWin32RegistryIntegration() {
    const std::wstring root = L"Software\\MediaPeekTests\\" +
                              std::to_wstring(GetCurrentProcessId());
    RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
    struct RootGuard {
        std::wstring path;
        ~RootGuard() { RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()); }
    } guard{root};

    mediapeek::Win32AssociationRegistry registry(root);
    Check(registry.WriteValue(L"Software\\MediaPeek\\Edit",
                              L"SkipOverwriteConfirmation", L"1"),
          "integration edit seed");

    AssociationTarget target;
    target.executablePath = L"C:\\Temp\\MediaPeek.exe";
    target.applicationName = L"MediaPeek.exe";
    target.imageExtensions = {L".jpg"};
    const auto executableExists = [](const std::wstring&) { return true; };

    const AssociationSyncResult first =
        mediapeek::SynchronizeAssociations(target, registry, executableExists);
    Check(first.writes > 0, "integration first writes");
    Check(first.failures == 0, "integration first failures");
    Check(first.notifyRequired, "integration first notify");

    const AssociationSyncResult second =
        mediapeek::SynchronizeAssociations(target, registry, executableExists);
    Check(second.writes == 0, "integration second writes");
    Check(second.deletes == 0, "integration second deletes");
    Check(!second.notifyRequired, "integration second notify");

    const RegistryReadResult supported = registry.ReadValue(
        L"Software\\Classes\\Applications\\MediaPeek.exe\\SupportedTypes", L".jpg");
    Check(supported.hasValue() && supported.data.empty(), "integration dotted value");

    const RegistryReadResult edit = registry.ReadValue(
        L"Software\\MediaPeek\\Edit", L"SkipOverwriteConfirmation");
    Check(edit.hasValue() && edit.data == L"1", "integration edit preserved");
}

void TestDefaultPlayerDetection() {
    using mediapeek::DefaultPlayerState;
    FakeRegistry registry;
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::None,
          "default player missing none");
    registry.SetValue(
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.flac\\UserChoice",
        L"ProgId", L"Other.Audio");
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::Other,
          "default player user choice other");
    registry.SetValue(
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.flac\\UserChoice",
        L"ProgId", kAudioProgId);
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::Ours,
          "default player user choice ours");
    registry.RemoveValue(
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.flac\\UserChoice",
        L"ProgId");
    registry.SetValue(L"Software\\Classes\\.flac", L"", kAudioProgId);
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::Ours,
          "default player hkcu classes ours");
    registry.RemoveValue(L"Software\\Classes\\.flac", L"");
    registry.SetHklmValue(L"Software\\Classes\\.flac", L"", L"Other.Audio");
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::Other,
          "default player hklm classes other");
    registry.SetHklmValue(L"Software\\Classes\\.flac", L"", kAudioProgId);
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::Ours,
          "default player hklm classes ours");
    registry.FailReadsFrom(L"Software\\Classes\\.flac");
    Check(mediapeek::QueryDefaultPlayerState(registry, L".flac") ==
              DefaultPlayerState::None,
          "default player read error none");

    FakeRegistry aggregate;
    aggregate.SetHklmValue(L"Software\\Classes\\.flac", L"", kAudioProgId);
    aggregate.SetValue(L"Software\\Classes\\.mp3", L"", kAudioProgId);
    Check(mediapeek::QueryDefaultPlayerState(
              aggregate, std::vector<std::wstring>{L".flac", L".mp3"}) ==
              DefaultPlayerState::Ours,
          "default player aggregate ours");
    aggregate.RemoveValue(L"Software\\Classes\\.mp3", L"");
    Check(mediapeek::QueryDefaultPlayerState(
              aggregate, std::vector<std::wstring>{L".flac", L".mp3"}) ==
              DefaultPlayerState::None,
          "default player aggregate none");
    aggregate.SetHklmValue(L"Software\\Classes\\.mp3", L"", L"Other.Audio");
    Check(mediapeek::QueryDefaultPlayerState(
              aggregate, std::vector<std::wstring>{L".flac", L".mp3"}) ==
              DefaultPlayerState::Other,
          "default player aggregate other");
}

}  // namespace

int RunAssociationTests() {
    TestInitialRegistration();
    TestSteadyState();
    TestDotlessLegacyValues();
    TestUnknownValuesKept();
    TestSupportedTypesCorrection();
    TestFriendlyNameCorrection();
    TestCommandChanges();
    TestLegacyCleanup();
    TestUserChoiceGuard();
    TestRenamedExecutable();
    TestWriteFailure();
    TestOperationBudget();
    TestAudioStaleCleanup();
    TestAudioDisabledCleanup();
    TestWin32RegistryIntegration();
    TestDefaultPlayerDetection();
    return failures;
}
