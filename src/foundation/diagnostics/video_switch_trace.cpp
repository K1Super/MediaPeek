#include "foundation/diagnostics/video_switch_trace.h"

#include <windows.h>

#include <atomic>

#include "foundation/diagnostics/perf_log.h"

namespace mediapeek {
namespace {

std::atomic<uint64_t> g_sequence{0};
std::atomic<uint64_t> g_frequency{0};
std::atomic<uint64_t> g_inputTicks{0};

uint64_t NowTicks() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return static_cast<uint64_t>(value.QuadPart);
}

void EnsureFrequency() {
    if (g_frequency.load(std::memory_order_relaxed) != 0) {
        return;
    }
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    if (frequency.QuadPart > 0) {
        g_frequency.store(static_cast<uint64_t>(frequency.QuadPart),
                          std::memory_order_relaxed);
    }
}

}  // namespace

uint64_t VideoSwitchTrace::BeginNavigation() {
    if (!PerfLogEnabled()) {
        return 0;
    }
    EnsureFrequency();
    const uint64_t sequence = g_sequence.fetch_add(1, std::memory_order_relaxed) + 1;
    g_inputTicks.store(NowTicks(), std::memory_order_relaxed);
    PerfLogTagged("input", sequence, 0.0);
    return sequence;
}

uint64_t VideoSwitchTrace::Current() {
    return g_sequence.load(std::memory_order_relaxed);
}

void VideoSwitchTrace::Mark(const char* stage) {
    if (!PerfLogEnabled() || stage == nullptr) {
        return;
    }
    const uint64_t frequency = g_frequency.load(std::memory_order_relaxed);
    const uint64_t start = g_inputTicks.load(std::memory_order_relaxed);
    if (frequency == 0 || start == 0) {
        return;
    }
    const uint64_t now = NowTicks();
    const double elapsedMs =
        static_cast<double>(now - start) * 1000.0 / static_cast<double>(frequency);
    PerfLogTagged(stage, g_sequence.load(std::memory_order_relaxed), elapsedMs);
}

}  // namespace mediapeek
