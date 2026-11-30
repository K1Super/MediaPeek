#include "shell/media_context_menu.h"

namespace mediapeek {
namespace {

constexpr UINT kCommandOpenFile = 100;
constexpr UINT kCommandReveal = 101;
constexpr UINT kCommandDefaultApps = 102;
constexpr UINT kCommandDelete = 103;

}  // namespace

MediaContextCommand ShowMediaContextMenu(HWND owner, POINT screen, bool hasCurrentMedia) {
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return MediaContextCommand::None;
    }
    const UINT enabled = hasCurrentMedia ? MF_ENABLED : MF_GRAYED;
    AppendMenuW(menu, MF_STRING, kCommandOpenFile, L"打开文件…");
    AppendMenuW(menu, MF_STRING | enabled, kCommandReveal, L"在资源管理器中显示");
    AppendMenuW(menu, MF_STRING, kCommandDefaultApps, L"默认应用设置…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | enabled, kCommandDelete, L"删除当前文件");

    const int command =
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, owner,
                       nullptr);
    DestroyMenu(menu);

    switch (command) {
        case kCommandOpenFile:
            return MediaContextCommand::OpenFile;
        case kCommandReveal:
            return MediaContextCommand::RevealInExplorer;
        case kCommandDefaultApps:
            return MediaContextCommand::DefaultAppsSettings;
        case kCommandDelete:
            return MediaContextCommand::DeleteCurrent;
        default:
            return MediaContextCommand::None;
    }
}

}  // namespace mediapeek
