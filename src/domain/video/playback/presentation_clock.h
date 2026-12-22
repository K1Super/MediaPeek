#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace mediapeek {

// 呈现时钟：只负责按目标时刻与交换链可等待对象投递呈现消息，不触碰 D3D/D2D。
// 消息线程处理完一帧后必须调用 ConsumePresentMessage，避免重复投递。
class PresentationClock {
public:
    // 视频帧按交换链节拍投递；显式 UI 状态（暂停、悬停、按压）立即投递，
    // 不等待 swapchain waitable，避免按钮反馈被帧节拍拖慢。
    enum class Priority {
        Paced,
        Immediate,
    };

    PresentationClock(HWND notifyWindow, UINT presentMessage);
    ~PresentationClock();

    PresentationClock(const PresentationClock&) = delete;
    PresentationClock& operator=(const PresentationClock&) = delete;

    // waitable 是借用句柄，由 D3DContext 拥有；调用方必须先停止时钟再重建交换链。
    void Start(HANDLE frameLatencyWaitable);
    void Stop();
    bool running() const { return running_.load(std::memory_order_relaxed); }

    // delayUs 为相对 mpv 目标时刻的微秒数；<=0 表示交换链就绪后立即呈现。
    void RequestPresent(int64_t delayUs, Priority priority = Priority::Paced);
    void ConsumePresentMessage();

private:
    void Loop(std::stop_token stopToken);
    void CloseHandles();

    HWND notifyWindow_ = nullptr;
    UINT presentMessage_ = 0;
    std::jthread thread_;
    HANDLE stopEvent_ = nullptr;
    HANDLE requestEvent_ = nullptr;
    HANDLE consumeEvent_ = nullptr;
    HANDLE timer_ = nullptr;
    HANDLE waitable_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> messagePending_{false};
    std::atomic<bool> immediatePending_{false};
    std::atomic<int64_t> pendingDelayUs_{0};
};

}  // namespace mediapeek
