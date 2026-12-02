#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace mediapeek {

// 用独立线程投递消息并测量 UI 线程处理延迟，避免 SetTimer 在后台被系统合并。
// 仅在性能日志启用时启动；OnPing 必须在窗口消息线程调用。
class UiStallMonitor {
public:
    UiStallMonitor() = default;
    ~UiStallMonitor();

    UiStallMonitor(const UiStallMonitor&) = delete;
    UiStallMonitor& operator=(const UiStallMonitor&) = delete;

    bool Attach(HWND hwnd);
    void OnPing();

private:
    void PingLoop(std::stop_token stopToken);

    HWND hwnd_ = nullptr;
    std::jthread thread_;
    std::atomic<uint64_t> frequency_{0};
    std::atomic<uint64_t> postedTicks_{0};
    std::atomic<bool> inFlight_{false};
};

}  // namespace mediapeek
