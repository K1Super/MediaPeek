#pragma once

#include <algorithm>
#include <cstdint>

namespace mediapeek {

// 视频控制条使用 DIP 布局，渲染与命中测试共用同一组常量。
constexpr float kVideoBarHeightDip = 64.0f;
constexpr float kVideoPlayLeftDip = 16.0f;
constexpr float kVideoPlayRightDip = 56.0f;
constexpr float kVideoTimeLeftDip = 68.0f;
constexpr float kVideoTimeRightDip = 220.0f;
constexpr float kVideoSeekLeftDip = 236.0f;
constexpr float kVideoSeekRightPaddingDip = 24.0f;

inline double ComputeVideoSeekRatio(float clientX, uint32_t clientWidth, float dpiScale) {
    const float left = kVideoSeekLeftDip * dpiScale;
    const float right = static_cast<float>(clientWidth) - kVideoSeekRightPaddingDip * dpiScale;
    if (right <= left) {
        return 0.0;
    }
    return std::clamp(static_cast<double>(clientX - left) /
                          static_cast<double>(right - left),
                      0.0, 1.0);
}

}  // namespace mediapeek
