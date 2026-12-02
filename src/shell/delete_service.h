#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mediapeek {

enum class DeleteMode {
    Auto,
    Recycle,
    Permanent,
};

struct FileIdentity {
    uint32_t volumeSerial = 0;
    uint64_t fileIndex = 0;
    uint64_t size = 0;
    FILETIME lastWrite{};
    bool valid = false;
};

struct DeleteResult {
    uint64_t token = 0;
    std::wstring path;
    DeleteMode mode = DeleteMode::Recycle;
    HRESULT hr = S_OK;
    bool aborted = false;
    bool needsPermanentConfirm = false;
    bool identityChanged = false;
};

// 所有删除都在独立 STA 线程执行，UI 线程只负责乐观隐藏与结果回填。
// STA 线程拥有消息队列并在任务之间泵消息，满足 IFileOperation 的公寓要求。
class DeleteService {
public:
    DeleteService(HWND notifyWindow, UINT resultMessage);
    ~DeleteService();

    DeleteService(const DeleteService&) = delete;
    DeleteService& operator=(const DeleteService&) = delete;

    // 只有本地固定卷才默认走回收站；网络盘与可移动盘由 UI 明确询问后再永久删除。
    static bool CanRecycle(const std::wstring& path);

    void Delete(uint64_t token, std::wstring path, DeleteMode mode);
    // 有界等待 worker 退出；shell 卡死时置 abandoned，调用方应 release 所有权。
    void Shutdown();
    bool abandoned() const { return abandoned_.load(); }

private:
    struct Request {
        uint64_t token = 0;
        std::wstring path;
        DeleteMode mode = DeleteMode::Recycle;
        FileIdentity identity;
    };

    static LRESULT CALLBACK WorkerWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    void WorkerLoop(std::stop_token stopToken);
    void DrainTasks();
    void PerformDelete(const Request& request);

    std::atomic<HWND> notifyWindow_{nullptr};
    UINT resultMessage_ = 0;
    std::jthread worker_;
    std::atomic<HWND> workerWindow_{nullptr};
    HANDLE stopEvent_ = nullptr;
    HANDLE workerExitedEvent_ = nullptr;
    std::mutex mutex_;
    std::vector<Request> queue_;
    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> abandoned_{false};
};

}  // namespace mediapeek
