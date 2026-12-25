#include "presentation/interaction/smooth_scroll.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

// 临界阻尼角频率：单行滚动约 170ms 落位，连续输入时速度平滑累积。
constexpr double kAngularFrequency = 40.0;
// 单步上限避免应用挂起后恢复时单帧跳过整段位移。
constexpr double kMaxStepSeconds = 0.1;
constexpr float kRestDistancePx = 0.25f;
constexpr float kRestSpeedPxPerSecond = 12.0f;

}  // namespace

void SmoothScroll::SetTarget(float target) {
    if (target == target_) {
        return;
    }
    target_ = target;
    if (moving_) {
        return;
    }
    if (std::abs(target_ - position_) <= kRestDistancePx) {
        position_ = target_;
        velocity_ = 0.0f;
        return;
    }
    moving_ = true;
}

void SmoothScroll::SnapTo(float position) {
    position_ = position;
    target_ = position;
    velocity_ = 0.0f;
    moving_ = false;
}

void SmoothScroll::Stop() {
    target_ = position_;
    velocity_ = 0.0f;
    moving_ = false;
}

void SmoothScroll::Reset() {
    SnapTo(0.0f);
}

bool SmoothScroll::Advance(double deltaSeconds) {
    if (!moving_) {
        return false;
    }
    if (deltaSeconds <= 0.0) {
        return true;
    }
    const double dt = std::min(deltaSeconds, kMaxStepSeconds);
    const double offset = static_cast<double>(position_) - static_cast<double>(target_);
    const double velocity = static_cast<double>(velocity_);
    // 临界阻尼解析解：任意帧间隔下与连续时间一致，连续输入只改变加速度不重置速度。
    const double decay = std::exp(-kAngularFrequency * dt);
    const double linear = velocity + kAngularFrequency * offset;
    const double nextOffset = (offset + linear * dt) * decay;
    const double nextVelocity = (velocity - kAngularFrequency * linear * dt) * decay;
    position_ = static_cast<float>(static_cast<double>(target_) + nextOffset);
    velocity_ = static_cast<float>(nextVelocity);
    if (std::abs(nextOffset) <= kRestDistancePx &&
        std::abs(nextVelocity) <= kRestSpeedPxPerSecond) {
        position_ = target_;
        velocity_ = 0.0f;
        moving_ = false;
    }
    return moving_;
}

}  // namespace mediapeek
