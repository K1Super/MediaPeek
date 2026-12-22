#pragma once

#include <windows.h>

#include <algorithm>

#include <d2d1helper.h>

namespace mediapeek {

enum class MediaContextCommand {
    None,
    CopyFile,
    CopyPath,
    OpenWithDefaultApp,
    RevealInExplorer,
    ShowProperties,
    OpenFile,
    OpenFolder,
    DeleteCurrent,
};

struct MediaContextMenuItem {
    MediaContextCommand command;
    const wchar_t* label;
    bool requiresMedia;
    bool separator;
    bool danger;
};

// 固定顺序表：绘制、命中与执行共用同一张表，避免顺序漂移。
inline constexpr int kMediaContextMenuItemCount = 10;
inline constexpr MediaContextMenuItem
    kMediaContextMenuItems[kMediaContextMenuItemCount] = {
        {MediaContextCommand::CopyFile, L"复制文件", true, false, false},
        {MediaContextCommand::CopyPath, L"复制文件路径", true, false, false},
        {MediaContextCommand::OpenWithDefaultApp, L"用系统默认应用打开", true, false, false},
        {MediaContextCommand::RevealInExplorer, L"在资源管理器中显示", true, false, false},
        {MediaContextCommand::ShowProperties, L"文件属性", true, false, false},
        {MediaContextCommand::None, nullptr, false, true, false},
        {MediaContextCommand::OpenFile, L"打开文件…", false, false, false},
        {MediaContextCommand::OpenFolder, L"打开文件夹…", false, false, false},
        {MediaContextCommand::None, nullptr, false, true, false},
        {MediaContextCommand::DeleteCurrent, L"删除", true, false, true},
};

inline bool MediaContextMenuItemVisible(const MediaContextMenuItem& item, bool hasMedia) {
    if (item.separator || item.command == MediaContextCommand::None) {
        return false;
    }
    return !item.requiresMedia || hasMedia;
}

struct MediaContextMenuLayout {
    D2D1_RECT_F panel{};
    // 按原始表下标索引；不可见项保持空矩形。
    D2D1_RECT_F items[kMediaContextMenuItemCount]{};
    // 实际参与布局的行下标，包含普通项与分隔线。
    int visibleIndices[kMediaContextMenuItemCount]{};
    int visibleCount = 0;
    bool visible = false;
};

// 自绘右键菜单布局：先按是否有当前媒体裁剪可见项，再向右下展开、越界翻转并夹在安全边距内。
inline MediaContextMenuLayout ComputeMediaContextMenuLayout(float anchorX, float anchorY,
                                                            float clientWidth,
                                                            float clientHeight, float dpiScale,
                                                            bool hasMedia) {
    constexpr float kMenuWidthDip = 200.0f;
    constexpr float kMenuPanelPaddingDip = 5.0f;
    constexpr float kMenuItemHeightDip = 32.0f;
    constexpr float kMenuSeparatorHeightDip = 9.0f;
    constexpr float kMenuScreenMarginDip = 8.0f;

    bool show[kMediaContextMenuItemCount]{};
    for (int index = 0; index < kMediaContextMenuItemCount; ++index) {
        if (!kMediaContextMenuItems[index].separator) {
            show[index] = MediaContextMenuItemVisible(kMediaContextMenuItems[index], hasMedia);
        }
    }
    // 分隔线只在前后都存在可见项时保留，避免菜单首尾或空组出现多余线条。
    for (int index = 0; index < kMediaContextMenuItemCount; ++index) {
        if (!kMediaContextMenuItems[index].separator) {
            continue;
        }
        bool before = false;
        bool after = false;
        for (int other = 0; other < index; ++other) {
            before = before || show[other];
        }
        for (int other = index + 1; other < kMediaContextMenuItemCount; ++other) {
            after = after || show[other];
        }
        show[index] = before && after;
    }

    const float scale = std::max(1.0f, dpiScale);
    MediaContextMenuLayout layout;
    float contentHeight = kMenuPanelPaddingDip * 2.0f * scale;
    for (int index = 0; index < kMediaContextMenuItemCount; ++index) {
        if (!show[index]) {
            continue;
        }
        layout.visibleIndices[layout.visibleCount++] = index;
        contentHeight +=
            (kMediaContextMenuItems[index].separator ? kMenuSeparatorHeightDip
                                                     : kMenuItemHeightDip) *
            scale;
    }
    if (layout.visibleCount == 0) {
        return layout;
    }

    const float width = kMenuWidthDip * scale;
    const float margin = kMenuScreenMarginDip * scale;
    float left = anchorX;
    if (left + width > clientWidth - margin) {
        left = anchorX - width;
    }
    left = std::clamp(left, margin, std::max(margin, clientWidth - width - margin));
    float top = anchorY;
    if (top + contentHeight > clientHeight - margin) {
        top = anchorY - contentHeight;
    }
    top = std::clamp(top, margin, std::max(margin, clientHeight - contentHeight - margin));
    layout.panel = D2D1::RectF(left, top, left + width, top + contentHeight);

    float cursor = top + kMenuPanelPaddingDip * scale;
    for (int slot = 0; slot < layout.visibleCount; ++slot) {
        const int index = layout.visibleIndices[slot];
        const float rowHeight =
            (kMediaContextMenuItems[index].separator ? kMenuSeparatorHeightDip
                                                     : kMenuItemHeightDip) *
            scale;
        layout.items[index] =
            D2D1::RectF(left + kMenuPanelPaddingDip * scale, cursor,
                        left + width - kMenuPanelPaddingDip * scale, cursor + rowHeight);
        cursor += rowHeight;
    }
    layout.visible = true;
    return layout;
}

// 返回可交互菜单项的原始表下标；分隔线、不可见项与面板内边距返回 -1。
inline int HitTestMediaContextMenu(const MediaContextMenuLayout& layout, float x, float y) {
    if (!layout.visible) {
        return -1;
    }
    for (int slot = 0; slot < layout.visibleCount; ++slot) {
        const int index = layout.visibleIndices[slot];
        if (kMediaContextMenuItems[index].separator) {
            continue;
        }
        const D2D1_RECT_F& row = layout.items[index];
        if (x >= row.left && x < row.right && y >= row.top && y < row.bottom) {
            return index;
        }
    }
    return -1;
}

}  // namespace mediapeek
