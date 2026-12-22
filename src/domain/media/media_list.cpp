#include "domain/media/media_list.h"

#include <algorithm>
#include <cwchar>

namespace mediapeek {
namespace {

bool SamePath(const std::wstring& left, const std::wstring& right) {
    return _wcsicmp(left.c_str(), right.c_str()) == 0;
}

}  // namespace

void MediaList::Reset() {
    current_ = 0;
    targetFound_ = false;
    loading_ = true;
    // 保留 items_ 与 pendingDeletes_：旧条目在 loading 期间不可访问，
    // 删除请求也可能在重扫期间完成，token 仍需可提交或回滚。
}

void MediaList::Clear() {
    items_.clear();
    current_ = 0;
    targetFound_ = false;
    loading_ = true;
    pendingDeletes_.clear();
    deletedPaths_.clear();
}

void MediaList::ApplyItems(std::vector<MediaItem> items, const std::wstring& targetPath) {
    items_ = std::move(items);
    loading_ = false;

    for (MediaItem& item : items_) {
        bool pending = false;
        for (const auto& [token, path] : pendingDeletes_) {
            if (SamePath(item.path, path)) {
                item.state = MediaItemState::PendingDelete;
                pending = true;
                break;
            }
        }
        if (pending) {
            continue;
        }
        for (const std::wstring& deletedPath : deletedPaths_) {
            if (SamePath(item.path, deletedPath)) {
                item.state = MediaItemState::Deleted;
                break;
            }
        }
    }
    deletedPaths_.clear();

    targetFound_ = false;
    current_ = 0;
    for (size_t index = 0; index < items_.size(); ++index) {
        if (SamePath(items_[index].path, targetPath)) {
            current_ = index;
            targetFound_ = true;
            break;
        }
    }
}

const MediaItem* MediaList::CurrentItem() const {
    if (loading_ || current_ >= items_.size() ||
        items_[current_].state != MediaItemState::Visible) {
        return nullptr;
    }
    return &items_[current_];
}

bool MediaList::ContainsPath(const std::wstring& path) const {
    if (loading_) {
        return false;
    }
    return std::any_of(items_.begin(), items_.end(),
                       [&path](const MediaItem& item) { return SamePath(item.path, path); });
}

size_t MediaList::VisibleOrdinal() const {
    if (loading_ || current_ >= items_.size() ||
        items_[current_].state != MediaItemState::Visible) {
        return 0;
    }
    size_t ordinal = 0;
    for (size_t index = 0; index <= current_; ++index) {
        if (items_[index].state == MediaItemState::Visible) {
            ++ordinal;
        }
    }
    return ordinal;
}

size_t MediaList::VisibleCount() const {
    if (loading_) {
        return 0;
    }
    return static_cast<size_t>(
        std::count_if(items_.begin(), items_.end(), [](const MediaItem& item) {
            return item.state == MediaItemState::Visible;
        }));
}

size_t MediaList::TotalCount() const {
    return loading_ ? 0 : items_.size();
}

std::optional<std::wstring> MediaList::Next() {
    if (loading_ || items_.empty() || current_ >= items_.size()) {
        return std::nullopt;
    }
    const size_t index = FindNextVisible(current_ + 1);
    if (index >= items_.size()) {
        return std::nullopt;
    }
    current_ = index;
    targetFound_ = true;
    return items_[index].path;
}

std::optional<std::wstring> MediaList::Previous() {
    if (loading_ || items_.empty()) {
        return std::nullopt;
    }
    const size_t index = FindPreviousVisible(current_);
    if (index >= items_.size()) {
        return std::nullopt;
    }
    current_ = index;
    targetFound_ = true;
    return items_[index].path;
}

std::optional<std::wstring> MediaList::PeekNext() const {
    if (loading_ || items_.empty() || current_ >= items_.size()) {
        return std::nullopt;
    }
    const size_t index = FindNextVisible(current_ + 1);
    if (index >= items_.size()) {
        return std::nullopt;
    }
    return items_[index].path;
}

std::optional<std::wstring> MediaList::PeekPrevious() const {
    if (loading_ || items_.empty()) {
        return std::nullopt;
    }
    const size_t index = FindPreviousVisible(current_);
    if (index >= items_.size()) {
        return std::nullopt;
    }
    return items_[index].path;
}

std::optional<PendingDeleteInfo> MediaList::MarkCurrentPendingDelete() {
    const MediaItem* current = CurrentItem();
    if (current == nullptr) {
        return std::nullopt;
    }
    const size_t index = current_;
    const std::wstring path = items_[index].path;
    const uint64_t token = nextDeleteToken_++;
    items_[index].state = MediaItemState::PendingDelete;
    pendingDeletes_[token] = path;
    SetCurrentToVisibleOrEnd(index + 1);
    return PendingDeleteInfo{token, path, CurrentItem() != nullptr};
}

void MediaList::CommitDelete(uint64_t token) {
    const auto found = pendingDeletes_.find(token);
    if (found == pendingDeletes_.end()) {
        return;
    }
    const std::wstring deletedPath = found->second;
    for (MediaItem& item : items_) {
        if (SamePath(item.path, deletedPath)) {
            item.state = MediaItemState::Deleted;
            break;
        }
    }
    const bool alreadyTracked =
        std::any_of(deletedPaths_.begin(), deletedPaths_.end(),
                    [&deletedPath](const std::wstring& path) { return SamePath(path, deletedPath); });
    if (!alreadyTracked) {
        deletedPaths_.push_back(deletedPath);
    }
    pendingDeletes_.erase(found);
}

size_t MediaList::RollbackDelete(uint64_t token) {
    const auto found = pendingDeletes_.find(token);
    if (found == pendingDeletes_.end()) {
        return items_.size();
    }
    const std::wstring path = found->second;
    pendingDeletes_.erase(found);
    deletedPaths_.erase(
        std::remove_if(deletedPaths_.begin(), deletedPaths_.end(),
                       [&path](const std::wstring& deletedPath) {
                           return SamePath(deletedPath, path);
                       }),
        deletedPaths_.end());
    size_t restoredIndex = items_.size();
    for (size_t index = 0; index < items_.size(); ++index) {
        if (SamePath(items_[index].path, path)) {
            items_[index].state = MediaItemState::Visible;
            restoredIndex = index;
            break;
        }
    }
    if (current_ >= items_.size() && restoredIndex < items_.size()) {
        current_ = restoredIndex;
    }
    return restoredIndex;
}

std::optional<std::wstring> MediaList::GetPathByToken(uint64_t token) const {
    const auto found = pendingDeletes_.find(token);
    if (found == pendingDeletes_.end()) {
        return std::nullopt;
    }
    return found->second;
}

size_t MediaList::FindNextVisible(size_t start) const {
    for (size_t index = start; index < items_.size(); ++index) {
        if (items_[index].state == MediaItemState::Visible) {
            return index;
        }
    }
    return items_.size();
}

size_t MediaList::FindPreviousVisible(size_t start) const {
    size_t index = std::min(start, items_.size());
    while (index > 0) {
        --index;
        if (items_[index].state == MediaItemState::Visible) {
            return index;
        }
    }
    return items_.size();
}

void MediaList::SetCurrentToVisibleOrEnd(size_t start) {
    const size_t index = FindNextVisible(start);
    current_ = index < items_.size() ? index : items_.size();
}

}  // namespace mediapeek
