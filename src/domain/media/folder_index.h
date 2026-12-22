#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "domain/media/media_list.h"

namespace mediapeek {

class FolderIndex {
public:
    struct ScanResult {
        uint64_t generation = 0;
        std::wstring directory;
        std::wstring targetPath;
        std::wstring error;
        std::vector<MediaItem> items;
    };

    FolderIndex(HWND notifyWindow, UINT readyMessage);
    ~FolderIndex();

    FolderIndex(const FolderIndex&) = delete;
    FolderIndex& operator=(const FolderIndex&) = delete;

    void Open(const std::wstring& filePath);
    // 清空索引并使在途扫描失效：结果因 generation 不匹配被丢弃。
    void Reset();
    // 有界等待扫描线程退出；超时则置 abandoned 并 detach。
    // 返回 false 时调用方必须 release 所有权，不能析构本对象。
    bool Shutdown();
    bool abandoned() const { return abandoned_.load(); }
    // 返回 true 表示结果属于最新请求并已应用；过期结果会被丢弃。
    bool ApplyScanResult(std::unique_ptr<ScanResult> result);

    const MediaItem* CurrentItem() const { return list_.CurrentItem(); }
    bool TargetFound() const { return list_.TargetFound(); }
    bool ContainsPath(const std::wstring& path) const { return list_.ContainsPath(path); }
    bool IsLoading() const { return list_.IsLoading(); }
    size_t CurrentIndex() const { return list_.CurrentIndex(); }
    size_t VisibleOrdinal() const { return list_.VisibleOrdinal(); }
    size_t VisibleCount() const { return list_.VisibleCount(); }
    size_t TotalCount() const { return list_.TotalCount(); }

    std::optional<std::wstring> Next() { return list_.Next(); }
    std::optional<std::wstring> Previous() { return list_.Previous(); }
    std::optional<std::wstring> PeekNext() const { return list_.PeekNext(); }
    std::optional<std::wstring> PeekPrevious() const { return list_.PeekPrevious(); }
    std::optional<PendingDeleteInfo> MarkCurrentPendingDelete() {
        return list_.MarkCurrentPendingDelete();
    }
    void CommitDelete(uint64_t token) { list_.CommitDelete(token); }
    size_t RollbackDelete(uint64_t token) { return list_.RollbackDelete(token); }
    std::optional<std::wstring> GetPathByToken(uint64_t token) const {
        return list_.GetPathByToken(token);
    }

private:
    struct ScanRequest {
        uint64_t generation = 0;
        std::wstring directory;
        std::wstring targetPath;
    };

    void WorkerLoop(std::stop_token stopToken);

    std::atomic<HWND> notifyWindow_{nullptr};
    UINT readyMessage_ = 0;
    std::jthread worker_;
    std::mutex mutex_;
    std::condition_variable_any condition_;
    std::optional<ScanRequest> pending_;
    std::atomic<uint64_t> latestGeneration_{0};
    std::mutex exitMutex_;
    std::condition_variable exitCondition_;
    bool exited_ = false;
    std::atomic<bool> abandoned_{false};

    MediaList list_;
};

}  // namespace mediapeek
