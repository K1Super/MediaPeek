#pragma once

#include <windows.h>

namespace mediapeek {

enum class MediaContextCommand {
    None,
    OpenFile,
    RevealInExplorer,
    DefaultAppsSettings,
    DeleteCurrent,
};

// 只负责展示菜单并返回用户选择，具体动作由窗口层执行。
MediaContextCommand ShowMediaContextMenu(HWND owner, POINT screen, bool hasCurrentMedia);

}  // namespace mediapeek
