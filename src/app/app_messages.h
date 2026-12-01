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

}  // namespace mediapeek
