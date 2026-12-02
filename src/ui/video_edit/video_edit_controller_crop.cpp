#include "ui/video_edit/video_edit_controller.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {

VideoEditController::CropTarget VideoEditController::HitTestCrop(float x, float y) const {
    const D2D1_RECT_F video = VideoContentRect();
    const auto inside = [](const D2D1_RECT_F& rect, float px, float py) {
        return px >= rect.left && px < rect.right && py >= rect.top && py < rect.bottom;
    };
    if (!inside(video, x, y) || video.right <= video.left || video.bottom <= video.top) {
        return CropTarget::None;
    }
    const float left = video.left + cropRect_.left * (video.right - video.left);
    const float right = video.left + cropRect_.right * (video.right - video.left);
    const float top = video.top + cropRect_.top * (video.bottom - video.top);
    const float bottom = video.top + cropRect_.bottom * (video.bottom - video.top);
    const float threshold = 10.0f * std::max(1.0f, dpiScale_);
    const bool nearLeft = std::abs(x - left) <= threshold;
    const bool nearRight = std::abs(x - right) <= threshold;
    const bool nearTop = std::abs(y - top) <= threshold;
    const bool nearBottom = std::abs(y - bottom) <= threshold;
    const bool insideX = x >= left - threshold && x <= right + threshold;
    const bool insideY = y >= top - threshold && y <= bottom + threshold;
    if (nearLeft && nearTop) {
        return CropTarget::TopLeft;
    }
    if (nearRight && nearTop) {
        return CropTarget::TopRight;
    }
    if (nearLeft && nearBottom) {
        return CropTarget::BottomLeft;
    }
    if (nearRight && nearBottom) {
        return CropTarget::BottomRight;
    }
    if (nearLeft && insideY) {
        return CropTarget::Left;
    }
    if (nearRight && insideY) {
        return CropTarget::Right;
    }
    if (nearTop && insideX) {
        return CropTarget::Top;
    }
    if (nearBottom && insideX) {
        return CropTarget::Bottom;
    }
    if (x >= left && x < right && y >= top && y < bottom) {
        return CropTarget::Move;
    }
    return CropTarget::None;
}

void VideoEditController::ClampCropRect() {
    if (probe_.displayWidth <= 0 || probe_.displayHeight <= 0) {
        cropRect_ = VideoCropRect{};
        return;
    }
    const float minWidth = std::min(1.0f, 16.0f / static_cast<float>(probe_.displayWidth));
    const float minHeight = std::min(1.0f, 16.0f / static_cast<float>(probe_.displayHeight));
    cropRect_.left = std::clamp(cropRect_.left, 0.0f, 1.0f - minWidth);
    cropRect_.top = std::clamp(cropRect_.top, 0.0f, 1.0f - minHeight);
    cropRect_.right = std::clamp(cropRect_.right, cropRect_.left + minWidth, 1.0f);
    cropRect_.bottom = std::clamp(cropRect_.bottom, cropRect_.top + minHeight, 1.0f);
}

void VideoEditController::UpdateCropDrag(float x, float y) {
    const D2D1_RECT_F video = VideoContentRect();
    if (video.right <= video.left || video.bottom <= video.top ||
        cropTarget_ == CropTarget::None) {
        return;
    }
    const float normX =
        std::clamp((x - video.left) / (video.right - video.left), 0.0f, 1.0f);
    const float normY =
        std::clamp((y - video.top) / (video.bottom - video.top), 0.0f, 1.0f);
    const float deltaX =
        normX - ((cropDragLast_.x - video.left) / (video.right - video.left));
    const float deltaY =
        normY - ((cropDragLast_.y - video.top) / (video.bottom - video.top));
    cropDragLast_ = D2D1::Point2F(x, y);
    if (cropTarget_ == CropTarget::Move) {
        const float width = cropRect_.right - cropRect_.left;
        const float height = cropRect_.bottom - cropRect_.top;
        cropRect_.left = std::clamp(cropRect_.left + deltaX, 0.0f, 1.0f - width);
        cropRect_.top = std::clamp(cropRect_.top + deltaY, 0.0f, 1.0f - height);
        cropRect_.right = cropRect_.left + width;
        cropRect_.bottom = cropRect_.top + height;
        return;
    }
    if (cropTarget_ == CropTarget::Left || cropTarget_ == CropTarget::TopLeft ||
        cropTarget_ == CropTarget::BottomLeft) {
        cropRect_.left = normX;
    }
    if (cropTarget_ == CropTarget::Right || cropTarget_ == CropTarget::TopRight ||
        cropTarget_ == CropTarget::BottomRight) {
        cropRect_.right = normX;
    }
    if (cropTarget_ == CropTarget::Top || cropTarget_ == CropTarget::TopLeft ||
        cropTarget_ == CropTarget::TopRight) {
        cropRect_.top = normY;
    }
    if (cropTarget_ == CropTarget::Bottom || cropTarget_ == CropTarget::BottomLeft ||
        cropTarget_ == CropTarget::BottomRight) {
        cropRect_.bottom = normY;
    }
    ClampCropRect();

    if (cropPreset_ <= 0 || probe_.displayWidth <= 0 || probe_.displayHeight <= 0) {
        return;
    }
    const float videoAspect = static_cast<float>(probe_.displayWidth) /
                              static_cast<float>(probe_.displayHeight);
    float targetAspect = videoAspect;
    switch (cropPreset_) {
        case 2:
            targetAspect = 1.0f;
            break;
        case 3:
            targetAspect = 4.0f / 3.0f;
            break;
        case 4:
            targetAspect = 3.0f / 2.0f;
            break;
        case 5:
            targetAspect = 16.0f / 9.0f;
            break;
        default:
            break;
    }
    const float normRatio = targetAspect / videoAspect;
    float width = cropRect_.right - cropRect_.left;
    float height = width / normRatio;
    const float centerX = (cropRect_.left + cropRect_.right) * 0.5f;
    const float centerY = (cropRect_.top + cropRect_.bottom) * 0.5f;
    if (height > 1.0f) {
        height = 1.0f;
        width = height * normRatio;
    }
    float left = centerX - width * 0.5f;
    float top = centerY - height * 0.5f;
    if (cropTarget_ == CropTarget::Top || cropTarget_ == CropTarget::TopLeft ||
        cropTarget_ == CropTarget::TopRight) {
        top = cropRect_.bottom - height;
    }
    if (cropTarget_ == CropTarget::Left || cropTarget_ == CropTarget::TopLeft ||
        cropTarget_ == CropTarget::BottomLeft) {
        left = cropRect_.right - width;
    }
    left = std::clamp(left, 0.0f, 1.0f - width);
    top = std::clamp(top, 0.0f, 1.0f - height);
    cropRect_ = VideoCropRect{left, top, left + width, top + height};
}

PixelCrop VideoEditController::CurrentPixelCrop() const {
    return SnapCropToEvenPixels(cropRect_, probe_.displayWidth, probe_.displayHeight);
}

}  // namespace mediapeek
