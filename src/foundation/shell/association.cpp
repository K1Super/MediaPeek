#include "foundation/shell/association.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "foundation/platform/path_utils.h"
#include "foundation/shell/association_registry_win32.h"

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

// 以长路径形式作为注册基准，避免短路径或大小写差异导致每次启动都判定为漂移。
std::wstring CanonicalExecutablePath() {
    const std::wstring raw = ExecutablePath();
    if (raw.empty()) {
        return raw;
    }
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD length = GetLongPathNameW(raw.c_str(), buffer.data(),
                                              static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return raw;
        }
        if (length < buffer.size()) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(static_cast<size_t>(length) + 1);
    }
}

std::vector<std::wstring> ToVector(std::span<const std::wstring_view> values) {
    std::vector<std::wstring> result;
    result.reserve(values.size());
    for (const std::wstring_view value : values) {
        result.emplace_back(value);
    }
    return result;
}

bool ExecutableExists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

}  // namespace

AssociationSyncResult EnsureMediaAssociations() {
    AssociationSyncResult result;
    const std::wstring executable = CanonicalExecutablePath();
    if (executable.empty()) {
        result.failures = 1;
        return result;
    }

    AssociationTarget target;
    target.executablePath = executable;
    target.applicationName = GetFileName(executable);
    target.imageExtensions = ToVector(ImageExtensions());
    target.videoExtensions = ToVector(VideoExtensions());
    // P1 起音频具备完整播放闭环：允许音频扩展名进入“打开方式”与默认应用候选。
    target.audioExtensions = ToVector(AudioExtensions());

    Win32AssociationRegistry registry;
    result = SynchronizeAssociations(target, registry, &ExecutableExists);
    if (result.notifyRequired) {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT, nullptr, nullptr);
    }
    return result;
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
