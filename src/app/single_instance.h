#pragma once

#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace mediapeek {

// 单实例入口：命名互斥量决定主实例，命名管道把后续打开请求转交给主实例。
// 管道只允许当前用户与 SYSTEM，拒绝远程客户端；服务端使用 overlapped I/O，
// 退出时通过停止事件与 CancelIoEx 终止挂起等待，避免关窗后进程驻留。
class SingleInstance {
public:
    SingleInstance() = default;
    ~SingleInstance();

    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    // 返回 true 表示当前进程是主实例；false 表示已有实例存在。
    bool Initialize();
    bool StartServer(HWND notifyWindow);
    bool SendOpenRequest(const std::wstring& path) const;

private:
    void ServerLoop(HWND notifyWindow, std::stop_token stopToken);
    static std::wstring PipeName();

    HANDLE mutex_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    std::atomic<bool> primary_{false};
    std::atomic<bool> stopping_{false};
    std::jthread server_;

    std::mutex pipeMutex_;
    HANDLE activePipe_ = nullptr;
};

}  // namespace mediapeek
