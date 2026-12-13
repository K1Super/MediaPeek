#pragma once

#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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
    // 管道服务必须在窗口重初始化之前启动；notifyWindow 可稍后通过 SetNotifyWindow 补齐。
    bool StartServer(HWND notifyWindow);
    // 设置请求投递窗口；窗口创建前到达的路径会先缓存，设置后按顺序补投。
    void SetNotifyWindow(HWND notifyWindow);
    bool SendOpenRequest(const std::wstring& path) const;

private:
    void ServerLoop(std::stop_token stopToken);
    void DeliverOpenRequest(std::wstring path);
    static std::wstring PipeName();

    HANDLE mutex_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    std::atomic<bool> primary_{false};
    std::atomic<bool> stopping_{false};
    std::jthread server_;

    std::mutex pipeMutex_;
    HANDLE activePipe_ = nullptr;

    std::mutex pendingMutex_;
    HWND notifyWindow_ = nullptr;
    std::vector<std::wstring> pendingPaths_;
};

}  // namespace mediapeek
