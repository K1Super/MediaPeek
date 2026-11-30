#pragma once

#include <windows.h>

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_d3d11.h>

#include <string>
#include <type_traits>

namespace mediapeek {

// libmpv 动态加载表。DLL 与 EXE 同目录，不使用 PATH 搜索；版本与导出必须全部匹配。
struct MpvApi {
    HMODULE module = nullptr;

    decltype(&mpv_client_api_version) client_api_version = nullptr;
    decltype(&mpv_error_string) error_string = nullptr;
    decltype(&mpv_create) create = nullptr;
    decltype(&mpv_initialize) initialize = nullptr;
    decltype(&mpv_terminate_destroy) terminate_destroy = nullptr;
    decltype(&mpv_set_option_string) set_option_string = nullptr;
    decltype(&mpv_set_property) set_property = nullptr;
    decltype(&mpv_set_property_string) set_property_string = nullptr;
    decltype(&mpv_get_property) get_property = nullptr;
    decltype(&mpv_command) command = nullptr;
    decltype(&mpv_wait_event) wait_event = nullptr;
    decltype(&mpv_wakeup) wakeup = nullptr;
    decltype(&mpv_free) free = nullptr;
    decltype(&mpv_render_context_create) render_context_create = nullptr;
    decltype(&mpv_render_context_set_update_callback) render_context_set_update_callback =
        nullptr;
    decltype(&mpv_render_context_update) render_context_update = nullptr;
    decltype(&mpv_render_context_render) render_context_render = nullptr;
    decltype(&mpv_render_context_report_swap) render_context_report_swap = nullptr;
    decltype(&mpv_render_context_free) render_context_free = nullptr;

    bool Load(std::wstring& error);
    void Unload();
};

}  // namespace mediapeek
