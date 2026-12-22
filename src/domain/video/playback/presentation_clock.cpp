#include "domain/video/playback/presentation_clock.h"

#include <algorithm>

#include "foundation/diagnostics/perf_log.h"

namespace mediapeek {
namespace {

constexpr int64_t kMaxDelayUs = 1'000'000;

}  // namespace

PresentationClock::PresentationClock(HWND notifyWindow, UINT presentMessage)
    : notifyWindow_(notifyWindow), presentMessage_(presentMessage) {}

PresentationClock::~PresentationClock() {
    Stop();
}

void PresentationClock::Start(HANDLE frameLatencyWaitable) {
    Stop();
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    requestEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    consumeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    timer_ = CreateWaitableTimerExW(nullptr, nullptr,
                                    CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                    TIMER_ALL_ACCESS);
    if (timer_ == nullptr) {
        timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }
    if (stopEvent_ == nullptr || requestEvent_ == nullptr || consumeEvent_ == nullptr ||
        timer_ == nullptr) {
        CloseHandles();
        return;
    }
    waitable_ = frameLatencyWaitable;
    messagePending_ = false;
    immediatePending_ = false;
    pendingDelayUs_ = 0;
    running_ = true;
    thread_ = std::jthread([this](std::stop_token stopToken) { Loop(stopToken); });
}

void PresentationClock::Stop() {
    if (stopEvent_ != nullptr) {
        SetEvent(stopEvent_);
    }
    thread_.request_stop();
    if (thread_.joinable()) {
        thread_.join();
    }
    running_ = false;
    CloseHandles();
}

void PresentationClock::CloseHandles() {
    if (timer_ != nullptr) {
        CloseHandle(timer_);
        timer_ = nullptr;
    }
    if (consumeEvent_ != nullptr) {
        CloseHandle(consumeEvent_);
        consumeEvent_ = nullptr;
    }
    if (requestEvent_ != nullptr) {
        CloseHandle(requestEvent_);
        requestEvent_ = nullptr;
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    waitable_ = nullptr;
}

void PresentationClock::RequestPresent(int64_t delayUs, Priority priority) {
    if (!running_.load(std::memory_order_relaxed) || requestEvent_ == nullptr) {
        return;
    }
    const int64_t clamped = std::clamp<int64_t>(delayUs, 0, kMaxDelayUs);
    PerfRecordSample("present_request_delay_ms", static_cast<double>(clamped) / 1000.0);
    if (priority == Priority::Immediate) {
        // 紧急请求与 paced 请求合并时保持紧急，避免被帧节拍重新拖慢。
        immediatePending_.store(true, std::memory_order_release);
    }
    pendingDelayUs_.store(clamped, std::memory_order_release);
    SetEvent(requestEvent_);
}

void PresentationClock::ConsumePresentMessage() {
    messagePending_ = false;
    if (consumeEvent_ != nullptr) {
        SetEvent(consumeEvent_);
    }
}

void PresentationClock::Loop(std::stop_token stopToken) {
    for (;;) {
        if (stopToken.stop_requested()) {
            break;
        }
        HANDLE requests[] = {stopEvent_, requestEvent_};
        const DWORD requested = WaitForMultipleObjects(2, requests, FALSE, INFINITE);
        if (requested == WAIT_OBJECT_0 || stopToken.stop_requested()) {
            break;
        }
        if (requested != WAIT_OBJECT_0 + 1) {
            continue;
        }

        int64_t delayUs = pendingDelayUs_.exchange(0, std::memory_order_acq_rel);
        bool immediate = immediatePending_.exchange(false, std::memory_order_acq_rel);
        bool stopLoop = false;

        // 等待目标时刻；等待期间到达的新请求实时合并，
        // 紧急请求可立即接管，避免 UI 动画帧被视频节拍拖慢。
        while (delayUs > 0 && !immediate) {
            if (timer_ == nullptr) {
                break;
            }
            LARGE_INTEGER due{};
            due.QuadPart = -delayUs * 10;  // 相对时间，100ns 单位
            if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE) == FALSE) {
                break;
            }
            HANDLE delayWaits[] = {stopEvent_, timer_, requestEvent_};
            const DWORD delayResult =
                WaitForMultipleObjects(3, delayWaits, FALSE, INFINITE);
            if (delayResult == WAIT_OBJECT_0 || stopToken.stop_requested()) {
                stopLoop = true;
                break;
            }
            if (delayResult == WAIT_OBJECT_0 + 1) {
                break;
            }
            if (delayResult == WAIT_OBJECT_0 + 2) {
                delayUs = pendingDelayUs_.exchange(0, std::memory_order_acq_rel);
                if (immediatePending_.exchange(false, std::memory_order_acq_rel)) {
                    immediate = true;
                    delayUs = 0;
                }
                continue;
            }
            break;
        }
        if (stopLoop || stopToken.stop_requested()) {
            break;
        }

        if (!immediate && waitable_ != nullptr) {
            // 视频帧等待交换链节拍；紧急 UI 请求可抢占该等待，避免按钮反馈再等一帧。
            for (;;) {
                HANDLE ready[] = {stopEvent_, waitable_, requestEvent_};
                const DWORD waitResult = WaitForMultipleObjects(3, ready, FALSE, INFINITE);
                if (waitResult == WAIT_OBJECT_0 || stopToken.stop_requested()) {
                    stopLoop = true;
                    break;
                }
                if (waitResult == WAIT_OBJECT_0 + 1) {
                    break;
                }
                if (waitResult == WAIT_OBJECT_0 + 2) {
                    // 新请求与当前节拍合并；只有紧急请求提前结束等待。
                    pendingDelayUs_.exchange(0, std::memory_order_acq_rel);
                    if (immediatePending_.exchange(false, std::memory_order_acq_rel)) {
                        immediate = true;
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        if (stopLoop || stopToken.stop_requested()) {
            break;
        }

        if (!messagePending_.exchange(true, std::memory_order_acq_rel)) {
            if (PostMessageW(notifyWindow_, presentMessage_, 0, 0) == FALSE) {
                messagePending_ = false;
                break;
            }
        }

        HANDLE consumed[] = {stopEvent_, consumeEvent_};
        const DWORD consumeResult = WaitForMultipleObjects(2, consumed, FALSE, 1000);
        if (consumeResult == WAIT_OBJECT_0 || stopToken.stop_requested()) {
            break;
        }
        if (consumeResult == WAIT_OBJECT_0 + 1) {
            ResetEvent(consumeEvent_);
        }
    }
    running_ = false;
}

}  // namespace mediapeek
