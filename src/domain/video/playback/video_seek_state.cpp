#include "domain/video/playback/video_seek_state.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

double SanitizePosition(double value) {
    return std::isfinite(value) && value > 0.0 ? value : 0.0;
}

}  // namespace

double ResolveRelativeSeekTarget(double currentPosition, double duration, double delta) {
    const double base = SanitizePosition(currentPosition);
    const double offset = std::isfinite(delta) ? delta : 0.0;
    double target = base + offset;
    if (std::isfinite(duration) && duration > 0.0) {
        target = std::clamp(target, 0.0, duration);
    } else {
        target = std::max(0.0, target);
    }
    return target;
}

void VideoSeekState::Begin(double target) {
    pending_ = true;
    target_ = SanitizePosition(target);
}

void VideoSeekState::Cancel() {
    pending_ = false;
    target_ = 0.0;
}

bool VideoSeekState::ObserveEnginePosition(double enginePosition) {
    if (!pending_ || !std::isfinite(enginePosition)) {
        return false;
    }
    if (std::abs(enginePosition - target_) > kVideoSeekSettleToleranceSeconds) {
        return false;
    }
    pending_ = false;
    return true;
}

double VideoSeekState::EffectivePosition(double confirmedPosition) const {
    if (pending_) {
        return target_;
    }
    return SanitizePosition(confirmedPosition);
}

}  // namespace mediapeek
