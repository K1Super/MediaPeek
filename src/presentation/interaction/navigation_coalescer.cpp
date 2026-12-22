#include "presentation/interaction/navigation_coalescer.h"

namespace mediapeek {
namespace {

constexpr int kWheelDelta = 120;

}  // namespace

int NavigationCoalescer::AddWheelDelta(int delta) {
    if (delta == 0) {
        return 0;
    }
    // 方向反转时丢弃反向余量，避免半格累计跨方向误触发。
    if ((delta > 0 && wheelAccumulator_ < 0) ||
        (delta < 0 && wheelAccumulator_ > 0)) {
        wheelAccumulator_ = 0;
    }
    wheelAccumulator_ += delta;

    int steps = 0;
    while (wheelAccumulator_ >= kWheelDelta) {
        wheelAccumulator_ -= kWheelDelta;
        --steps;
    }
    while (wheelAccumulator_ <= -kWheelDelta) {
        wheelAccumulator_ += kWheelDelta;
        ++steps;
    }
    pendingSteps_ += steps;
    return steps;
}

int NavigationCoalescer::TakePendingSteps() {
    const int steps = pendingSteps_;
    pendingSteps_ = 0;
    return steps;
}

void NavigationCoalescer::Clear() {
    wheelAccumulator_ = 0;
    pendingSteps_ = 0;
}

}  // namespace mediapeek
