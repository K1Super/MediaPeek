#include "video/mpv_api.h"

#include <vector>

#include "platform/win32_error.h"

namespace mediapeek {
namespace {

std::wstring ModuleDirectory() {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                                static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            std::wstring path(buffer.data(), length);
            const size_t slash = path.find_last_of(L"\\/");
            return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
        }
        buffer.resize(buffer.size() * 2);
    }
}

}  // namespace

bool MpvApi::Load(std::wstring& error) {
    Unload();

    const std::wstring directory = ModuleDirectory();
    if (directory.empty()) {
        error = L"无法确定程序目录";
        return false;
    }
    const std::wstring dllPath = directory + L"\\libmpv-2.dll";
    HMODULE loaded = LoadLibraryExW(dllPath.c_str(), nullptr,
                                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                        LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (loaded == nullptr) {
        error = L"无法加载 libmpv-2.dll（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }

    bool resolved = true;
    const auto resolve = [&](const char* name, auto& functionPointer, const wchar_t* display) {
        functionPointer = reinterpret_cast<std::decay_t<decltype(functionPointer)>>(
            GetProcAddress(loaded, name));
        if (functionPointer == nullptr) {
            error = std::wstring(L"libmpv 缺少导出：") + display;
            resolved = false;
        }
    };

    resolve("mpv_client_api_version", client_api_version, L"mpv_client_api_version");
    resolve("mpv_error_string", error_string, L"mpv_error_string");
    resolve("mpv_create", create, L"mpv_create");
    resolve("mpv_initialize", initialize, L"mpv_initialize");
    resolve("mpv_terminate_destroy", terminate_destroy, L"mpv_terminate_destroy");
    resolve("mpv_set_option_string", set_option_string, L"mpv_set_option_string");
    resolve("mpv_set_property", set_property, L"mpv_set_property");
    resolve("mpv_set_property_string", set_property_string, L"mpv_set_property_string");
    resolve("mpv_get_property", get_property, L"mpv_get_property");
    resolve("mpv_command", command, L"mpv_command");
    resolve("mpv_wait_event", wait_event, L"mpv_wait_event");
    resolve("mpv_wakeup", wakeup, L"mpv_wakeup");
    resolve("mpv_free", free, L"mpv_free");
    resolve("mpv_render_context_create", render_context_create,
            L"mpv_render_context_create");
    resolve("mpv_render_context_set_update_callback", render_context_set_update_callback,
            L"mpv_render_context_set_update_callback");
    resolve("mpv_render_context_update", render_context_update,
            L"mpv_render_context_update");
    resolve("mpv_render_context_render", render_context_render, L"mpv_render_context_render");
    resolve("mpv_render_context_report_swap", render_context_report_swap,
            L"mpv_render_context_report_swap");
    resolve("mpv_render_context_free", render_context_free, L"mpv_render_context_free");

    if (!resolved) {
        FreeLibrary(loaded);
        Unload();
        return false;
    }

    const unsigned long version = client_api_version();
    if ((version >> 16) != (MPV_CLIENT_API_VERSION >> 16)) {
        error = L"libmpv 客户端 API 主版本不匹配";
        FreeLibrary(loaded);
        Unload();
        return false;
    }

    module = loaded;
    return true;
}

void MpvApi::Unload() {
    if (module != nullptr) {
        FreeLibrary(module);
        module = nullptr;
    }
    client_api_version = nullptr;
    error_string = nullptr;
    create = nullptr;
    initialize = nullptr;
    terminate_destroy = nullptr;
    set_option_string = nullptr;
    set_property = nullptr;
    set_property_string = nullptr;
    get_property = nullptr;
    command = nullptr;
    wait_event = nullptr;
    wakeup = nullptr;
    free = nullptr;
    render_context_create = nullptr;
    render_context_set_update_callback = nullptr;
    render_context_update = nullptr;
    render_context_render = nullptr;
    render_context_report_swap = nullptr;
    render_context_free = nullptr;
}

}  // namespace mediapeek
