#include "shell/association.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cwchar>
#include <string>
#include <vector>

#include "platform/path_utils.h"

namespace mediapeek {
namespace {

std::wstring ExecutablePath() {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                                static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(buffer.size() * 2);
    }
}

void SetKeyValue(const std::wstring& subKey, const wchar_t* name, const wchar_t* value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    const DWORD bytes =
        value == nullptr ? 0 : static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t));
    RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value), bytes);
    RegCloseKey(key);
}

void RegisterSupportedTypes(const std::wstring& applicationsKey) {
    const std::wstring supportedKey = applicationsKey + L"\\SupportedTypes";
    for (const std::wstring_view extension : ImageExtensions()) {
        const std::wstring name(extension.substr(1));
        SetKeyValue(supportedKey, name.c_str(), L"");
    }
    for (const std::wstring_view extension : VideoExtensions()) {
        const std::wstring name(extension.substr(1));
        SetKeyValue(supportedKey, name.c_str(), L"");
    }
}

}  // namespace

void RefreshMediaAssociations() {
    // 旧版本把应用图标注册为媒体文件类型图标，并写入默认应用能力；先清理这些遗留项。
    // UserChoice 属于 Windows 默认应用设置，不在此处修改。
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\MediaPeek.Image");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\MediaPeek.Video");
    RegDeleteTreeW(HKEY_CURRENT_USER,
                   L"Software\\Classes\\Applications\\MediaPeek.exe\\DefaultIcon");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\MediaPeek");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"MediaPeek");

    for (const std::wstring_view extension : ImageExtensions()) {
        const std::wstring key =
            L"Software\\Classes\\" + std::wstring(extension) + L"\\OpenWithProgids";
        RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), L"MediaPeek.Image");
    }
    for (const std::wstring_view extension : VideoExtensions()) {
        const std::wstring key =
            L"Software\\Classes\\" + std::wstring(extension) + L"\\OpenWithProgids";
        RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), L"MediaPeek.Video");
    }

    // 仅注册 Applications 入口，让 MediaPeek 出现在“打开方式”中；
    // 不写 DefaultIcon 与 Capabilities，因此不会覆盖文件自身缩略图。
    const std::wstring executable = ExecutablePath();
    if (executable.empty()) {
        return;
    }
    const std::wstring command = L"\"" + executable + L"\" \"%1\"";
    const std::wstring applicationsKey = L"Software\\Classes\\Applications\\MediaPeek.exe";
    SetKeyValue(applicationsKey, L"FriendlyAppName", L"MediaPeek");
    SetKeyValue(applicationsKey + L"\\shell\\open\\command", nullptr, command.c_str());
    RegisterSupportedTypes(applicationsKey);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

bool OpenDefaultAppsSettings(std::wstring& error) {
    HINSTANCE result = ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr,
                                     nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        error = L"无法打开系统默认应用设置";
        return false;
    }
    return true;
}

bool RevealInExplorer(const std::wstring& path, std::wstring& error) {
    PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str());
    if (item == nullptr) {
        error = L"无法定位文件";
        return false;
    }
    const HRESULT result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    ILFree(item);
    if (FAILED(result)) {
        error = L"无法打开资源管理器";
        return false;
    }
    return true;
}

}  // namespace mediapeek
