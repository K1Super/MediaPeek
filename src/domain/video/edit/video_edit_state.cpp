#include "domain/video/edit/video_edit_state.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mediapeek {
namespace {

constexpr int kMinimumExportSide = 16;
constexpr double kTimeEpsilon = 1e-3;

int SnapDownEven(int value) {
    return value >= 0 ? (value & ~1) : 0;
}

// 偶数对齐后仍需保证起点与尺寸都落在可用偶数网格内，避免编码器拒绝奇数尺寸。
PixelCrop MakeEvenCrop(int x, int y, int width, int height, int displayWidth,
                       int displayHeight) {
    PixelCrop result;
    const int maxWidth = SnapDownEven(displayWidth);
    const int maxHeight = SnapDownEven(displayHeight);
    if (maxWidth < 2 || maxHeight < 2) {
        return result;
    }
    const int minimumWidth = std::min(kMinimumExportSide, maxWidth);
    const int minimumHeight = std::min(kMinimumExportSide, maxHeight);

    x = std::clamp(SnapDownEven(x), 0, maxWidth - minimumWidth);
    y = std::clamp(SnapDownEven(y), 0, maxHeight - minimumHeight);
    width = std::clamp(SnapDownEven(width), minimumWidth, maxWidth - x);
    height = std::clamp(SnapDownEven(height), minimumHeight, maxHeight - y);

    // 起点可能因尺寸收缩而越过右边界，此时把起点回退到仍能容纳最小尺寸的位置。
    if (x + width > maxWidth) {
        x = SnapDownEven(maxWidth - width);
    }
    if (y + height > maxHeight) {
        y = SnapDownEven(maxHeight - height);
    }
    result.x = x;
    result.y = y;
    result.width = width;
    result.height = height;
    return result;
}

}  // namespace

PixelCrop SnapCropToEvenPixels(const VideoCropRect& crop, int displayWidth,
                               int displayHeight) {
    if (displayWidth < 2 || displayHeight < 2) {
        return {};
    }
    const float left = std::clamp(crop.left, 0.0f, 1.0f);
    const float top = std::clamp(crop.top, 0.0f, 1.0f);
    const float right = std::clamp(crop.right, 0.0f, 1.0f);
    const float bottom = std::clamp(crop.bottom, 0.0f, 1.0f);
    if (right <= left || bottom <= top) {
        return {};
    }

    // 先用四舍五入贴近用户框选边界，再落到偶数网格；误差不超过一个像素。
    const int x = static_cast<int>(std::lround(left * static_cast<float>(displayWidth)));
    const int y = static_cast<int>(std::lround(top * static_cast<float>(displayHeight)));
    const int width =
        static_cast<int>(std::lround((right - left) * static_cast<float>(displayWidth)));
    const int height =
        static_cast<int>(std::lround((bottom - top) * static_cast<float>(displayHeight)));
    return MakeEvenCrop(x, y, width, height, displayWidth, displayHeight);
}

bool ValidateTrimRange(double trimIn, double trimOut, double duration, double frameRate,
                       std::wstring& error) {
    if (!(duration > 0.0)) {
        error = L"视频时长无效";
        return false;
    }
    if (!std::isfinite(trimIn) || !std::isfinite(trimOut)) {
        error = L"截取时间无效";
        return false;
    }
    if (trimIn < -kTimeEpsilon) {
        error = L"入点不能小于零";
        return false;
    }
    if (trimOut > duration + kTimeEpsilon) {
        error = L"出点超出视频时长";
        return false;
    }
    if (trimOut <= trimIn + kTimeEpsilon) {
        error = L"出点必须大于入点";
        return false;
    }
    const double frameDuration = frameRate > 0.0 ? 1.0 / frameRate : 0.0;
    const double minimumDuration = std::max(0.1, frameDuration);
    if (trimOut - trimIn < minimumDuration - kTimeEpsilon) {
        error = L"截取时长过短";
        return false;
    }
    return true;
}

VideoEditGeometry ComputeVideoEditGeometry(const VideoEditState& state, int displayWidth,
                                           int displayHeight, double duration,
                                           double frameRate) {
    VideoEditGeometry geometry;
    if (displayWidth < 2 || displayHeight < 2 || !(duration > 0.0)) {
        return geometry;
    }
    if (state.hasTrim) {
        std::wstring error;
        if (!ValidateTrimRange(state.trimIn, state.trimOut, duration, frameRate, error)) {
            return geometry;
        }
    }
    const VideoCropRect effective = state.hasCrop
                                        ? state.crop
                                        : VideoCropRect{0.0f, 0.0f, 1.0f, 1.0f};
    geometry.crop = SnapCropToEvenPixels(effective, displayWidth, displayHeight);
    if (geometry.crop.width <= 0 || geometry.crop.height <= 0) {
        return {};
    }
    geometry.displayWidth = displayWidth;
    geometry.displayHeight = displayHeight;
    geometry.outputWidth = geometry.crop.width;
    geometry.outputHeight = geometry.crop.height;
    geometry.outputDuration =
        state.hasTrim ? state.trimOut - state.trimIn : duration;
    return geometry;
}

bool VideoEditStateIsIdentity(const VideoEditState& state, double duration) {
    if (state.hasCrop) {
        return false;
    }
    if (!state.hasTrim) {
        return true;
    }
    return state.trimIn <= kTimeEpsilon && state.trimOut >= duration - kTimeEpsilon;
}

}  // namespace mediapeek
