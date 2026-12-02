#pragma once

#include <windows.h>

namespace mediapeek {

constexpr UINT WM_APP_OPEN_PATH = WM_APP + 1;
constexpr UINT WM_APP_IMAGE_READY = WM_APP + 2;
constexpr UINT WM_APP_INDEX_READY = WM_APP + 3;
constexpr UINT WM_APP_DELETE_RESULT = WM_APP + 4;
constexpr UINT WM_APP_VIDEO_FRAME = WM_APP + 5;
constexpr UINT WM_APP_VIDEO_EVENT = WM_APP + 6;
constexpr UINT WM_APP_EDIT_PROGRESS = WM_APP + 7;
constexpr UINT WM_APP_EDIT_FINISHED = WM_APP + 8;
constexpr UINT WM_APP_VIDEO_PROBE = WM_APP + 9;
constexpr UINT WM_APP_VIDEO_EXPORT_PROGRESS = WM_APP + 10;
constexpr UINT WM_APP_VIDEO_EXPORT_FINISHED = WM_APP + 11;
constexpr UINT WM_APP_PERF_PING = WM_APP + 12;
constexpr UINT WM_APP_VIDEO_RESUME_TIMEOUT = WM_APP + 13;
constexpr UINT WM_APP_VIDEO_RELEASE_TIMEOUT = WM_APP + 14;
constexpr UINT WM_APP_VIDEO_ENGINE_RETIRED = WM_APP + 15;
constexpr UINT WM_APP_PRESENT = WM_APP + 16;
constexpr UINT WM_APP_VIDEO_PRELOAD_READY = WM_APP + 17;

}  // namespace mediapeek
