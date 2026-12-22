#include "foundation/shell/association_registry_win32.h"

#include <windows.h>

#include <utility>
#include <vector>

namespace mediapeek {
namespace {

const wchar_t* ValueName(const std::wstring& name) {
    return name.empty() ? nullptr : name.c_str();
}

RegistryReadResult ReadStringValue(HKEY root, const std::wstring& path,
                                   const std::wstring& name) {
    HKEY handle = nullptr;
    const LONG openStatus =
        RegOpenKeyExW(root, path.c_str(), 0, KEY_QUERY_VALUE, &handle);
    if (openStatus != ERROR_SUCCESS) {
        const bool missing =
            openStatus == ERROR_FILE_NOT_FOUND || openStatus == ERROR_PATH_NOT_FOUND;
        return {missing ? RegistryReadState::Missing : RegistryReadState::Error, {}};
    }

    DWORD type = 0;
    DWORD bytes = 0;
    LONG status = RegQueryValueExW(handle, ValueName(name), nullptr, &type, nullptr, &bytes);
    if (status == ERROR_FILE_NOT_FOUND) {
        RegCloseKey(handle);
        return {RegistryReadState::Missing, {}};
    }
    if (status != ERROR_SUCCESS) {
        RegCloseKey(handle);
        return {RegistryReadState::Error, {}};
    }
    if (type != REG_SZ) {
        RegCloseKey(handle);
        return {RegistryReadState::TypeMismatch, {}};
    }

    std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 1, L'\0');
    DWORD read = bytes;
    status = RegQueryValueExW(handle, ValueName(name), nullptr, &type,
                              reinterpret_cast<LPBYTE>(buffer.data()), &read);
    RegCloseKey(handle);
    if (status != ERROR_SUCCESS) {
        return {RegistryReadState::Error, {}};
    }
    if (read < sizeof(wchar_t)) {
        return {RegistryReadState::Value, {}};
    }
    buffer[read / sizeof(wchar_t)] = L'\0';
    return {RegistryReadState::Value, std::wstring(buffer.data())};
}

}  // namespace

Win32AssociationRegistry::Win32AssociationRegistry(std::wstring rootPrefix)
    : rootPrefix_(std::move(rootPrefix)) {}

std::wstring Win32AssociationRegistry::FullPath(const std::wstring& key) const {
    if (rootPrefix_.empty()) {
        return key;
    }
    if (key.empty()) {
        return rootPrefix_;
    }
    return rootPrefix_ + L"\\" + key;
}

RegistryReadResult Win32AssociationRegistry::ReadValue(const std::wstring& key,
                                                       const std::wstring& name) {
    return ReadStringValue(HKEY_CURRENT_USER, FullPath(key), name);
}

RegistryReadResult Win32AssociationRegistry::ReadValueHklm(const std::wstring& key,
                                                           const std::wstring& name) {
    return ReadStringValue(HKEY_LOCAL_MACHINE, key, name);
}

std::vector<std::wstring> Win32AssociationRegistry::ListValueNames(
    const std::wstring& key) {
    std::vector<std::wstring> names;
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, FullPath(key).c_str(), 0, KEY_QUERY_VALUE,
                      &handle) != ERROR_SUCCESS) {
        return names;
    }

    DWORD index = 0;
    for (;;) {
        std::vector<wchar_t> buffer(256, L'\0');
        DWORD length = static_cast<DWORD>(buffer.size());
        LONG status = RegEnumValueW(handle, index, buffer.data(), &length, nullptr, nullptr,
                                    nullptr, nullptr);
        if (status == ERROR_MORE_DATA) {
            buffer.resize(static_cast<size_t>(length) + 1, L'\0');
            length = static_cast<DWORD>(buffer.size());
            status = RegEnumValueW(handle, index, buffer.data(), &length, nullptr, nullptr,
                                   nullptr, nullptr);
        }
        if (status == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (status != ERROR_SUCCESS) {
            ++index;
            continue;
        }
        names.emplace_back(buffer.data(), length);
        ++index;
    }
    RegCloseKey(handle);
    return names;
}

std::vector<std::wstring> Win32AssociationRegistry::ListSubKeyNames(
    const std::wstring& key) {
    std::vector<std::wstring> names;
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, FullPath(key).c_str(), 0, KEY_QUERY_VALUE,
                      &handle) != ERROR_SUCCESS) {
        return names;
    }

    DWORD index = 0;
    for (;;) {
        std::vector<wchar_t> buffer(256, L'\0');
        DWORD length = static_cast<DWORD>(buffer.size());
        LONG status = RegEnumKeyExW(handle, index, buffer.data(), &length, nullptr, nullptr,
                                    nullptr, nullptr);
        if (status == ERROR_MORE_DATA) {
            buffer.resize(static_cast<size_t>(length) + 1, L'\0');
            length = static_cast<DWORD>(buffer.size());
            status = RegEnumKeyExW(handle, index, buffer.data(), &length, nullptr, nullptr,
                                   nullptr, nullptr);
        }
        if (status == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (status != ERROR_SUCCESS) {
            ++index;
            continue;
        }
        names.emplace_back(buffer.data(), length);
        ++index;
    }
    RegCloseKey(handle);
    return names;
}

bool Win32AssociationRegistry::KeyExists(const std::wstring& key) {
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, FullPath(key).c_str(), 0, KEY_QUERY_VALUE,
                      &handle) != ERROR_SUCCESS) {
        return false;
    }
    RegCloseKey(handle);
    return true;
}

bool Win32AssociationRegistry::WriteValue(const std::wstring& key, const std::wstring& name,
                                          const std::wstring& data) {
    HKEY handle = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, FullPath(key).c_str(), 0, nullptr, 0, KEY_WRITE,
                        nullptr, &handle, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
    const LONG status =
        RegSetValueExW(handle, ValueName(name), 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(data.c_str()), bytes);
    RegCloseKey(handle);
    return status == ERROR_SUCCESS;
}

RegistryDeleteResult Win32AssociationRegistry::DeleteValue(const std::wstring& key,
                                                           const std::wstring& name) {
    const LONG status =
        RegDeleteKeyValueW(HKEY_CURRENT_USER, FullPath(key).c_str(), ValueName(name));
    if (status == ERROR_SUCCESS) {
        return RegistryDeleteResult::Deleted;
    }
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return RegistryDeleteResult::NotFound;
    }
    return RegistryDeleteResult::Failed;
}

RegistryDeleteResult Win32AssociationRegistry::DeleteKeyTree(const std::wstring& key) {
    const LONG status = RegDeleteTreeW(HKEY_CURRENT_USER, FullPath(key).c_str());
    if (status == ERROR_SUCCESS) {
        return RegistryDeleteResult::Deleted;
    }
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return RegistryDeleteResult::NotFound;
    }
    return RegistryDeleteResult::Failed;
}

}  // namespace mediapeek
