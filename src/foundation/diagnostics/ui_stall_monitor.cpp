#include "foundation/diagnostics/ui_stall_monitor.h"

#include <algorithm>
#include <chrono>

#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/perf_log.h"

namespace mediapeek {
namespace {

constexpr double kStallThresholdMs = 50.0;
constexpr auto kPingInterval = std::chrono::milliseconds(16);

uint64_t NowTicks() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return static_cast<uint64_t>(value.QuadPart);
}

}  // namespace

UiStallMonitor::~UiStallMonitor() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

bool UiStallMonitor::Attach(HWND hwnd) {
    if (!PerfLogEnabled() || hwnd == nullptr) {
        return false;
    }
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    if (frequency.QuadPart <= 0) {
        return false;
    }
    hwnd_ = hwnd;
    frequency_ = static_cast<uint64_t>(frequency.QuadPart);
    thread_ = std::jthread(
        [this](std::stop_token stopToken) { PingLoop(stopToken); });
    return true;
}

void UiStallMonitor::OnPing() {
    const uint64_t frequency = frequency_.load(std::memory_order_relaxed);
    if (frequency == 0 || !inFlight_.exchange(false)) {
        return;
    }
    const uint64_t posted = postedTicks_.load(std::memory_order_relaxed);
    const uint64_t now = NowTicks();
    const double elapsedMs =
        static_cast<double>(now - posted) * 1000.0 / static_cast<double>(frequency);
    if (elapsedMs > kStallThresholdMs) {
        PerfLogEvent("ui_stall_ms", std::max(0.0, elapsedMs));
    }
}

void UiStallMonitor::PingLoop(std::stop_token stopToken) {
    while (!stopToken.stop_requested()) {
        std::this_thread::sleep_for(kPingInterval);
        if (inFlight_.load(std::memory_order_relaxed)) {
            continue;
        }
        postedTicks_.store(NowTicks(), std::memory_order_relaxed);
        inFlight_.store(true, std::memory_order_relaxed);
        if (!PostMessageW(hwnd_, WM_APP_PERF_PING, 0, 0)) {
            inFlight_.store(false, std::memory_order_relaxed);
        }
    }
}

}  // namespace mediapeek
