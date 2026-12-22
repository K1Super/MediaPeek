#pragma once

#include <string>

#include "foundation/shell/association_sync.h"

namespace mediapeek {

// HKCU 注册表实现；rootPrefix 仅用于测试隔离，生产使用空前缀。
class Win32AssociationRegistry final : public AssociationRegistry {
public:
    explicit Win32AssociationRegistry(std::wstring rootPrefix = {});

    RegistryReadResult ReadValue(const std::wstring& key, const std::wstring& name) override;
    RegistryReadResult ReadValueHklm(const std::wstring& key,
                                     const std::wstring& name) override;
    std::vector<std::wstring> ListValueNames(const std::wstring& key) override;
    std::vector<std::wstring> ListSubKeyNames(const std::wstring& key) override;
    bool KeyExists(const std::wstring& key) override;
    bool WriteValue(const std::wstring& key, const std::wstring& name,
                    const std::wstring& data) override;
    RegistryDeleteResult DeleteValue(const std::wstring& key,
                                     const std::wstring& name) override;
    RegistryDeleteResult DeleteKeyTree(const std::wstring& key) override;

private:
    std::wstring FullPath(const std::wstring& key) const;

    std::wstring rootPrefix_;
};

}  // namespace mediapeek
