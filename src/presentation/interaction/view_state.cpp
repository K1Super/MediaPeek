#include "presentation/interaction/view_state.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

constexpr float kMinZoom = 0.02f;
constexpr float kMaxZoom = 32.0f;

}  // namespace

void ViewState::SetImage(uint32_t width, uint32_t height) {
    imageWidth_ = width;
    imageHeight_ = height;
    zoom_ = 1.0f;
    panX_ = 0.0f;
    panY_ = 0.0f;
    rotationQuarterTurns_ = 0;
    fitMode_ = true;
    if (viewportWidth_ > 0.0f && viewportHeight_ > 0.0f) {
        FitToViewport();
    }
}

void ViewState::SetContentSize(uint32_t width, uint32_t height) {
    imageWidth_ = width;
    imageHeight_ = height;
    if (fitMode_) {
        FitToViewport();
    } else {
        ClampPan();
    }
}

void ViewState::ResetRotation() {
    if (rotationQuarterTurns_ == 0) {
        return;
    }
    rotationQuarterTurns_ = 0;
    if (fitMode_) {
        FitToViewport();
    } else {
        ClampPan();
    }
}

void ViewState::SetViewport(float width, float height, float topBarHeight, float margin) {
    viewportWidth_ = width;
    viewportHeight_ = height;
    topBarHeight_ = topBarHeight;
    margin_ = margin;
    if (!HasImage()) {
        return;
    }
    if (fitMode_) {
        FitToViewport();
    } else {
        ClampPan();
    }
}

void ViewState::FitToViewport() {
    if (!HasImage() || viewportWidth_ <= 0.0f || viewportHeight_ <= 0.0f) {
        return;
    }
    const float availableWidth = std::max(1.0f, viewportWidth_ - margin_ * 2.0f);
    const float availableHeight =
        std::max(1.0f, viewportHeight_ - topBarHeight_ - margin_ * 2.0f);
    const float fit = std::min(availableWidth / OrientedWidth(), availableHeight / OrientedHeight());
    zoom_ = std::clamp(fit, kMinZoom, 8.0f);
    panX_ = 0.0f;
    panY_ = 0.0f;
    fitMode_ = true;
}

void ViewState::SetActualSize() {
    if (!HasImage()) {
        return;
    }
    zoom_ = 1.0f;
    panX_ = 0.0f;
    panY_ = 0.0f;
    fitMode_ = false;
    ClampPan();
}

void ViewState::ZoomAt(float screenX, float screenY, float factor) {
    if (!HasImage() || factor <= 0.0f) {
        return;
    }
    float imageX = 0.0f;
    float imageY = 0.0f;
    InverseTransformPoint(screenX, screenY, imageX, imageY);

    const float newZoom = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
    if (std::abs(newZoom - zoom_) < 0.0001f) {
        return;
    }
    zoom_ = newZoom;
    fitMode_ = false;

    const uint32_t quarterTurns = rotationQuarterTurns_ % 4;
    const float c = (quarterTurns == 0) ? 1.0f : (quarterTurns == 1) ? 0.0f
                  : (quarterTurns == 2) ? -1.0f : 0.0f;
    const float s = (quarterTurns == 0) ? 0.0f : (quarterTurns == 1) ? 1.0f
                  : (quarterTurns == 2) ? 0.0f : -1.0f;
    const float dx = imageX - imageWidth_ * 0.5f;
    const float dy = imageY - imageHeight_ * 0.5f;
    const float rotatedX = zoom_ * (dx * c - dy * s);
    const float rotatedY = zoom_ * (dx * s + dy * c);
    panX_ = screenX - CenterX() - rotatedX;
    panY_ = screenY - CenterY() - rotatedY;
    ClampPan();
}

void ViewState::PanBy(float dx, float dy) {
    if (!HasImage()) {
        return;
    }
    if (fitMode_) {
        const float displayWidth = OrientedWidth() * zoom_;
        const float displayHeight = OrientedHeight() * zoom_;
        const float availableWidth = viewportWidth_ - margin_ * 2.0f;
        const float availableHeight = viewportHeight_ - topBarHeight_ - margin_ * 2.0f;
        if (displayWidth <= availableWidth && displayHeight <= availableHeight) {
            return;
        }
        fitMode_ = false;
    }
    panX_ += dx;
    panY_ += dy;
    ClampPan();
}

void ViewState::RotateClockwise() {
    if (!HasImage()) {
        return;
    }
    rotationQuarterTurns_ = (rotationQuarterTurns_ + 1) % 4;
    if (fitMode_) {
        FitToViewport();
    } else {
        ClampPan();
    }
}

float ViewState::OrientedWidth() const {
    const uint32_t quarterTurns = rotationQuarterTurns_ % 4;
    return static_cast<float>((quarterTurns == 1 || quarterTurns == 3) ? imageHeight_ : imageWidth_);
}

float ViewState::OrientedHeight() const {
    const uint32_t quarterTurns = rotationQuarterTurns_ % 4;
    return static_cast<float>((quarterTurns == 1 || quarterTurns == 3) ? imageWidth_ : imageHeight_);
}

D2D1::Matrix3x2F ViewState::Transform() const {
    const uint32_t quarterTurns = rotationQuarterTurns_ % 4;
    const float c = (quarterTurns == 0) ? 1.0f : (quarterTurns == 1) ? 0.0f
                  : (quarterTurns == 2) ? -1.0f : 0.0f;
    const float s = (quarterTurns == 0) ? 0.0f : (quarterTurns == 1) ? 1.0f
                  : (quarterTurns == 2) ? 0.0f : -1.0f;
    const float halfWidth = static_cast<float>(imageWidth_) * 0.5f;
    const float halfHeight = static_cast<float>(imageHeight_) * 0.5f;
    const float m11 = zoom_ * c;
    const float m12 = zoom_ * s;
    const float m21 = -zoom_ * s;
    const float m22 = zoom_ * c;
    const float m31 = CenterX() + panX_ - m11 * halfWidth - m21 * halfHeight;
    const float m32 = CenterY() + panY_ - m12 * halfWidth - m22 * halfHeight;
    return D2D1::Matrix3x2F(m11, m12, m21, m22, m31, m32);
}

D2D1_POINT_2F ViewState::ContentToScreen(float x, float y) const {
    const D2D1::Matrix3x2F matrix = Transform();
    return D2D1::Point2F(x * matrix._11 + y * matrix._21 + matrix._31,
                         x * matrix._12 + y * matrix._22 + matrix._32);
}

D2D1_POINT_2F ViewState::ScreenToContent(float x, float y) const {
    float contentX = 0.0f;
    float contentY = 0.0f;
    InverseTransformPoint(x, y, contentX, contentY);
    return D2D1::Point2F(contentX, contentY);
}

void ViewState::ClampPan() {
    if (!HasImage() || viewportWidth_ <= 0.0f || viewportHeight_ <= 0.0f) {
        return;
    }
    const float displayWidth = OrientedWidth() * zoom_;
    const float displayHeight = OrientedHeight() * zoom_;
    const float availableWidth = std::max(1.0f, viewportWidth_ - margin_ * 2.0f);
    const float availableHeight =
        std::max(1.0f, viewportHeight_ - topBarHeight_ - margin_ * 2.0f);
    const float maxPanX = std::max(0.0f, (displayWidth - availableWidth) * 0.5f);
    const float maxPanY = std::max(0.0f, (displayHeight - availableHeight) * 0.5f);
    panX_ = std::clamp(panX_, -maxPanX, maxPanX);
    panY_ = std::clamp(panY_, -maxPanY, maxPanY);
}

void ViewState::InverseTransformPoint(float screenX, float screenY, float& imageX,
                                      float& imageY) const {
    const D2D1::Matrix3x2F matrix = Transform();
    const float determinant = matrix._11 * matrix._22 - matrix._12 * matrix._21;
    if (std::abs(determinant) < 1e-8f) {
        imageX = static_cast<float>(imageWidth_) * 0.5f;
        imageY = static_cast<float>(imageHeight_) * 0.5f;
        return;
    }
    const float dx = screenX - matrix._31;
    const float dy = screenY - matrix._32;
    imageX = (dx * matrix._22 - dy * matrix._21) / determinant;
    imageY = (dy * matrix._11 - dx * matrix._12) / determinant;
}

}  // namespace mediapeek
