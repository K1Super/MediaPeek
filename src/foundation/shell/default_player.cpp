#include "foundation/shell/default_player.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <cwchar>

namespace mediapeek {
namespace {

constexpr wchar_t kUserChoiceRoot[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";
constexpr wchar_t kClassesRoot[] = L"Software\\Classes";
constexpr wchar_t kRegisteredApplicationName[] = L"MediaPeek";

bool EqualsIgnoreCase(const std::wstring& left, const wchar_t* right) {
    return _wcsicmp(left.c_str(), right) == 0;
}

DefaultPlayerState StateFromProgId(const std::wstring& progId) {
    return EqualsIgnoreCase(progId, kMediaPeekAudioProgId) ? DefaultPlayerState::Ours
                                                           : DefaultPlayerState::Other;
}

}  // namespace

DefaultPlayerState QueryDefaultPlayerState(AssociationRegistry& registry,
                                           const std::wstring& extension) {
    if (extension.empty()) {
        return DefaultPlayerState::None;
    }
    const RegistryReadResult userChoice = registry.ReadValue(
        std::wstring(kUserChoiceRoot) + L"\\" + extension + L"\\UserChoice", L"ProgId");
    if (userChoice.hasValue()) {
        return StateFromProgId(userChoice.data);
    }
    if (userChoice.state != RegistryReadState::Missing) {
        return DefaultPlayerState::None;
    }

    const RegistryReadResult userClasses =
        registry.ReadValue(std::wstring(kClassesRoot) + L"\\" + extension, L"");
    if (userClasses.hasValue()) {
        return StateFromProgId(userClasses.data);
    }
    if (userClasses.state != RegistryReadState::Missing) {
        return DefaultPlayerState::None;
    }

    const RegistryReadResult machineClasses =
        registry.ReadValueHklm(std::wstring(kClassesRoot) + L"\\" + extension, L"");
    if (machineClasses.hasValue()) {
        return StateFromProgId(machineClasses.data);
    }
    return DefaultPlayerState::None;
}

DefaultPlayerState QueryDefaultPlayerState(AssociationRegistry& registry,
                                           const std::vector<std::wstring>& extensions) {
    if (extensions.empty()) {
        return DefaultPlayerState::None;
    }
    bool sawMissing = false;
    for (const std::wstring& extension : extensions) {
        const DefaultPlayerState state = QueryDefaultPlayerState(registry, extension);
        if (state == DefaultPlayerState::Other) {
            return DefaultPlayerState::Other;
        }
        if (state == DefaultPlayerState::None) {
            sawMissing = true;
        }
    }
    return sawMissing ? DefaultPlayerState::None : DefaultPlayerState::Ours;
}

bool LaunchDefaultPlayerGuide(HWND owner, const std::wstring& currentPath,
                              const std::wstring& fallbackExtension, std::wstring& error) {
    const HINSTANCE settings = ShellExecuteW(
        owner, L"open", L"ms-settings:defaultapps?registeredAppUser=MediaPeek", nullptr,
        nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(settings) > 32) {
        return true;
    }

    using Microsoft::WRL::ComPtr;
    ComPtr<IApplicationAssociationRegistrationUI> associationUi;
    if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationAssociationRegistrationUI, nullptr,
                                   CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&associationUi))) &&
        associationUi != nullptr &&
        SUCCEEDED(associationUi->LaunchAdvancedAssociationUI(kRegisteredApplicationName))) {
        return true;
    }

    OPENASINFO info{};
    if (!currentPath.empty()) {
        info.pcszFile = currentPath.c_str();
    } else if (!fallbackExtension.empty()) {
        info.pcszClass = fallbackExtension.c_str();
    } else {
        error = L"无法打开系统默认应用设置，请手动前往系统设置指定默认播放器";
        return false;
    }
    info.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_EXEC;
    if (SUCCEEDED(SHOpenWithDialog(owner, &info))) {
        return true;
    }
    error = L"无法打开系统默认应用设置，请手动前往系统设置指定默认播放器";
    return false;
}

}  // namespace mediapeek
