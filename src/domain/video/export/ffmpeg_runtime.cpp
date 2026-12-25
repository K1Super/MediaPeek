#include "domain/video/export/ffmpeg_runtime.h"

#include <windows.h>

#include <mutex>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include "foundation/platform/path_utils.h"
#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

enum class RuntimeState {
    Unknown,
    Available,
    Unavailable,
};

std::mutex g_mutex;
RuntimeState g_state = RuntimeState::Unknown;
std::vector<HMODULE> g_modules;

struct ModuleSpec {
    const wchar_t* prefix;  // 不含版本号与扩展名
    const char* displayName;
};

// 版本号随 FFmpeg 主版本变化，按前缀匹配避免把版本号写死在代码里。
constexpr ModuleSpec kModules[] = {
    {L"avutil-", "avutil"},
    {L"avcodec-", "avcodec"},
    {L"swresample-", "swresample"},
    {L"swscale-", "swscale"},
    {L"avfilter-", "avfilter"},
    {L"avformat-", "avformat"},
};

bool FindModulePath(const std::wstring& directory, const wchar_t* prefix,
                    std::wstring& path, std::wstring& error) {
    const std::wstring pattern =
        directory + L"\\" + prefix + L"*.dll";
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        error = L"缺少 FFmpeg 运行库：" + std::wstring(prefix) + L"*.dll";
        return false;
    }
    path = directory + L"\\" + data.cFileName;
    // 同一前缀存在多个版本时拒绝加载，避免 ABI 混用。
    const bool second = FindNextFileW(find, &data) != FALSE;
    FindClose(find);
    if (second) {
        error = L"检测到多个 FFmpeg 版本：" + std::wstring(prefix) + L"*.dll";
        path.clear();
        return false;
    }
    return true;
}

bool LoadModules(std::wstring& error) {
    wchar_t executablePath[MAX_PATH]{};
    const DWORD length =
        GetModuleFileNameW(nullptr, executablePath, static_cast<DWORD>(MAX_PATH));
    if (length == 0 || length >= MAX_PATH) {
        error = L"无法定位应用程序目录";

        return false;
    }
    const std::wstring directory = GetParentDirectory(executablePath) + L"\\runtime";
    for (const ModuleSpec& spec : kModules) {
        std::wstring path;
        if (!FindModulePath(directory, spec.prefix, path, error)) {
            return false;
        }
        HMODULE module = LoadLibraryExW(
            path.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module == nullptr) {
            error = L"无法加载 FFmpeg 组件 " + GetFileName(path) + L"（" +
                    FormatWin32Error(GetLastError()) + L"）";
            return false;
        }
        g_modules.push_back(module);
    }
    return true;
}

bool VerifyVersions(std::wstring& error) {
    const unsigned int avutil = avutil_version();
    const unsigned int avcodec = avcodec_version();
    const unsigned int avformat = avformat_version();
    const unsigned int swscale = swscale_version();
    const unsigned int swresample = swresample_version();
    const unsigned int avfilter = avfilter_version();
    if (avutil != LIBAVUTIL_VERSION_INT || avcodec != LIBAVCODEC_VERSION_INT ||
        avformat != LIBAVFORMAT_VERSION_INT || swscale != LIBSWSCALE_VERSION_INT ||
        swresample != LIBSWRESAMPLE_VERSION_INT || avfilter != LIBAVFILTER_VERSION_INT) {
        error = L"FFmpeg 运行库与程序版本不匹配";
        return false;
    }
    av_log_set_level(AV_LOG_ERROR);
    return true;
}

}  // namespace

bool FfmpegRuntime::EnsureLoaded(std::wstring& error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_state == RuntimeState::Available) {
        return true;
    }
    if (g_state == RuntimeState::Unavailable) {
        error = L"FFmpeg 运行库不可用";
        return false;
    }
    if (!LoadModules(error)) {
        g_state = RuntimeState::Unavailable;
        return false;
    }
    if (!VerifyVersions(error)) {
        g_state = RuntimeState::Unavailable;
        return false;
    }
    g_state = RuntimeState::Available;
    return true;
}

bool FfmpegRuntime::Available() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state == RuntimeState::Available;
}

}  // namespace mediapeek
