#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "domain/media/media_item.h"

namespace mediapeek {

struct PendingDeleteInfo {
    uint64_t token = 0;
    std::wstring path;
    bool hasNext = false;
};

// 目录快照与删除状态机。不依赖窗口、线程或 Shell，便于单元测试。
// 所有方法都在 UI 线程调用；Reset 后必须等待 ApplyItems 才能继续导航与删除。
class MediaList {
public:
    void Reset();
    // 清空全部条目与删除事务：用于内容整体清空（音频模式接管窗口），
    // 迟到的删除结果不再能回滚或恢复旧内容。
    void Clear();
    bool IsLoading() const { return loading_; }
    void ApplyItems(std::vector<MediaItem> items, const std::wstring& targetPath);

    const MediaItem* CurrentItem() const;
    // 扫描结果中是否找到了打开时指定的目标文件；未找到时索引定位到最近可见项，
    // 但界面不应把该位置显示成目标文件的序号。
    bool TargetFound() const { return targetFound_; }
    bool ContainsPath(const std::wstring& path) const;
    size_t CurrentIndex() const { return current_; }
    // 当前项在可见项中的序号（从 1 开始）；当前项不可见时返回 0。
    size_t VisibleOrdinal() const;
    size_t VisibleCount() const;
    size_t TotalCount() const;

    std::optional<std::wstring> Next();
    std::optional<std::wstring> Previous();
    // 只读取相邻可见项，不移动当前位置，用于预载。
    std::optional<std::wstring> PeekNext() const;
    std::optional<std::wstring> PeekPrevious() const;
    std::optional<PendingDeleteInfo> MarkCurrentPendingDelete();
    void CommitDelete(uint64_t token);
    size_t RollbackDelete(uint64_t token);
    std::optional<std::wstring> GetPathByToken(uint64_t token) const;

private:
    size_t FindNextVisible(size_t start) const;
    size_t FindPreviousVisible(size_t start) const;
    void SetCurrentToVisibleOrEnd(size_t start);

    std::vector<MediaItem> items_;
    size_t current_ = 0;
    uint64_t nextDeleteToken_ = 1;
    std::unordered_map<uint64_t, std::wstring> pendingDeletes_;
    std::vector<std::wstring> deletedPaths_;
    bool targetFound_ = false;
    bool loading_ = true;
};

}  // namespace mediapeek
