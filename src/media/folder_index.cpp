#include "media/folder_index.h"

#include <shlwapi.h>

#include <algorithm>
#include <utility>

#include "platform/path_utils.h"
#include "platform/win32_error.h"

namespace mediapeek {
namespace {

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
    worker_.request_stop();
    condition_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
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

void FolderIndex::WorkerLoop(std::stop_token stopToken) {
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
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                    (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == 0) {
                    const MediaKind kind = ClassifyMediaExtension(data.cFileName);
                    if (kind != MediaKind::Unknown) {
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
        result->error = std::move(scanError);

        std::sort(result->items.begin(), result->items.end(),
                  [](const MediaItem& left, const MediaItem& right) {
                      return StrCmpLogicalW(left.name.c_str(), right.name.c_str()) < 0;
                  });

        if (request.generation != latestGeneration_) {
            continue;
        }
        if (PostMessageW(notifyWindow_, readyMessage_, 0,
                         reinterpret_cast<LPARAM>(result.get()))) {
            result.release();
        }
    }
}

bool FolderIndex::ApplyScanResult(std::unique_ptr<ScanResult> result) {
    if (!result || result->generation != latestGeneration_) {
        return false;
    }
    list_.ApplyItems(std::move(result->items), result->targetPath);
    return true;
}

}  // namespace mediapeek
