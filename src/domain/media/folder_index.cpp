#include "domain/media/folder_index.h"

#include <shlwapi.h>

#include <algorithm>
#include <chrono>
#include <utility>

#include "foundation/platform/path_utils.h"
#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

constexpr auto kShutdownJoinTimeout = std::chrono::milliseconds(250);

std::wstring JoinPath(const std::wstring& directory, const wchar_t* name) {
    std::wstring result = directory;
    if (!result.empty() && result.back() != L'\\' && result.back() != L'/') {
        result.push_back(L'\\');
    }
    result.append(name);
    return result;
}

}  // namespace

FolderIndex::FolderIndex(HWND notifyWindow, UINT readyMessage)
    : notifyWindow_(notifyWindow), readyMessage_(readyMessage) {
    worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
}

FolderIndex::~FolderIndex() {
    Shutdown();
}

bool FolderIndex::Shutdown() {
    if (abandoned_.load()) {
        return false;
    }
    notifyWindow_.store(nullptr);
    condition_.notify_all();
    worker_.request_stop();
    if (!worker_.joinable()) {
        return true;
    }
    bool exited = false;
    {
        std::unique_lock lock(exitMutex_);
        exited = exitCondition_.wait_for(lock, kShutdownJoinTimeout,
                                         [this] { return exited_; });
    }
    if (exited) {
        worker_.join();
        return true;
    }
    // 网络枚举不可取消：为避免窗口线程长时间阻塞，放弃所有权并泄漏对象。
    abandoned_ = true;
    worker_.detach();
    return false;
}

void FolderIndex::Open(const std::wstring& filePath) {
    list_.Reset();
    ScanRequest request;
    request.generation = ++latestGeneration_;
    request.directory = GetParentDirectory(filePath);
    request.targetPath = filePath;
    {
        std::lock_guard lock(mutex_);
        pending_ = std::move(request);
    }
    condition_.notify_one();
}

void FolderIndex::Reset() {
    ++latestGeneration_;
    {
        std::lock_guard lock(mutex_);
        pending_.reset();
    }
    list_.Clear();
    condition_.notify_all();
}

void FolderIndex::WorkerLoop(std::stop_token stopToken) {
    const auto markExited = [this] {
        {
            std::lock_guard lock(exitMutex_);
            exited_ = true;
        }
        exitCondition_.notify_all();
    };
    for (;;) {
        ScanRequest request;
        {
            std::unique_lock lock(mutex_);
            condition_.wait(lock, stopToken, [this] { return pending_.has_value(); });
            if (stopToken.stop_requested()) {
                break;
            }
            request = std::move(*pending_);
            pending_.reset();
        }

        auto result = std::make_unique<ScanResult>();
        result->generation = request.generation;
        result->directory = request.directory;
        result->targetPath = request.targetPath;

        std::wstring pattern = request.directory;
        if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') {
            pattern.push_back(L'\\');
        }
        pattern.push_back(L'*');

        WIN32_FIND_DATAW data{};
        std::wstring scanError;
        HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                        FindExSearchNameMatch, nullptr,
                                        FIND_FIRST_EX_LARGE_FETCH);
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_NO_MORE_FILES) {
                scanError = L"无法读取目录内容（" + FormatWin32Error(error) + L"）";
            }
        } else {
            for (;;) {
                if (stopToken.stop_requested()) {
                    break;
                }
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                    (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == 0) {
                    const MediaKind kind = ClassifyMediaExtension(data.cFileName);
                    // 图片/视频浏览序列不包含音频：音频由独立音频会话管理，
                    // 混入会让“下一张”穿过歌曲并污染计数器与预载。
                    if (kind == MediaKind::Image || kind == MediaKind::Video) {
                        MediaItem item;
                        item.path = JoinPath(request.directory, data.cFileName);
                        item.name = data.cFileName;
                        item.kind = kind;
                        result->items.push_back(std::move(item));
                    }
                }
                if (!FindNextFileW(handle, &data)) {
                    const DWORD error = GetLastError();
                    if (error != ERROR_NO_MORE_FILES) {
                        scanError = L"目录读取未完成（" + FormatWin32Error(error) + L"）";
                    }
                    break;
                }
            }
            FindClose(handle);
        }
        if (stopToken.stop_requested()) {
            break;
        }
        result->error = std::move(scanError);

        std::sort(result->items.begin(), result->items.end(),
                  [](const MediaItem& left, const MediaItem& right) {
                      return StrCmpLogicalW(left.name.c_str(), right.name.c_str()) < 0;
                  });

        if (request.generation != latestGeneration_) {
            continue;
        }
        const HWND notifyWindow = notifyWindow_.load();
        if (notifyWindow == nullptr) {
            continue;
        }
        if (PostMessageW(notifyWindow, readyMessage_, 0,
                         reinterpret_cast<LPARAM>(result.get()))) {
            result.release();
        }
    }
    markExited();
}

bool FolderIndex::ApplyScanResult(std::unique_ptr<ScanResult> result) {
    if (!result || result->generation != latestGeneration_) {
        return false;
    }
    list_.ApplyItems(std::move(result->items), result->targetPath);
    return true;
}

}  // namespace mediapeek
