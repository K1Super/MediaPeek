#pragma once

#include <cstdint>

#include <d2d1.h>
#include <d2d1helper.h>

namespace mediapeek {

// 视图状态只负责像素坐标到窗口坐标的变换，不持有任何图像资源。
// 所有方法都在 UI 线程调用。
class ViewState {
public:
    void SetImage(uint32_t width, uint32_t height);
    // 只更新内容逻辑尺寸，保留当前缩放/平移；fit 模式重新适配。
    void SetContentSize(uint32_t width, uint32_t height);
    void ResetRotation();
    void SetViewport(float width, float height, float topBarHeight, float margin);

    void FitToViewport();
    void SetActualSize();
    void ZoomAt(float screenX, float screenY, float factor);
    void PanBy(float dx, float dy);
    void RotateClockwise();

    bool HasImage() const { return imageWidth_ > 0 && imageHeight_ > 0; }
    bool IsFitMode() const { return fitMode_; }
    float Zoom() const { return zoom_; }
    uint32_t RotationDegrees() const { return rotationQuarterTurns_ * 90u; }

    float OrientedWidth() const;
    float OrientedHeight() const;
    D2D1::Matrix3x2F Transform() const;
    // 内容坐标（图像逻辑像素）与窗口坐标互转，用于裁剪手柄等叠加交互。
    D2D1_POINT_2F ContentToScreen(float x, float y) const;
    D2D1_POINT_2F ScreenToContent(float x, float y) const;

private:
    float CenterX() const { return viewportWidth_ * 0.5f; }
    float CenterY() const { return topBarHeight_ + (viewportHeight_ - topBarHeight_) * 0.5f; }
    void ClampPan();
    void InverseTransformPoint(float screenX, float screenY, float& imageX, float& imageY) const;

    uint32_t imageWidth_ = 0;
    uint32_t imageHeight_ = 0;
    float viewportWidth_ = 0.0f;
    float viewportHeight_ = 0.0f;
    float topBarHeight_ = 0.0f;
    float margin_ = 0.0f;
    float zoom_ = 1.0f;
    float panX_ = 0.0f;
    float panY_ = 0.0f;
    uint32_t rotationQuarterTurns_ = 0;
    bool fitMode_ = true;
};

}  // namespace mediapeek
