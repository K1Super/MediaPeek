#pragma once

namespace mediapeek {

// 像素坐标下的裁剪矩形。
struct CropRect {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

// 裁剪命中：四角、四边、内部移动。数值与界面句柄顺序一致。
enum class CropHit {
    None = -1,
    TopLeft = 0,
    Top = 1,
    TopRight = 2,
    Right = 3,
    BottomRight = 4,
    Bottom = 5,
    BottomLeft = 6,
    Left = 7,
    Move = 8,
};

// 裁剪比例预设：0 自由、1 原始、2 1:1、3 4:3、4 3:2、5 16:9。
float CropAspectPreset(int preset, float canvasWidth, float canvasHeight);

CropRect MakeFullCrop(float canvasWidth, float canvasHeight);
CropRect FitCropAspect(float canvasWidth, float canvasHeight, float aspect);
CropRect ClampCropToCanvas(const CropRect& rect, float canvasWidth, float canvasHeight,
                           float minSize);
CropRect MoveCrop(const CropRect& rect, float deltaX, float deltaY, float canvasWidth,
                  float canvasHeight);
// 画布尺寸变化时按比例换算裁剪框，使其在画面中的相对位置与大小保持不变。
CropRect ScaleCropRect(const CropRect& rect, float oldCanvasWidth, float oldCanvasHeight,
                       float newCanvasWidth, float newCanvasHeight);
CropRect ResizeCrop(const CropRect& rect, CropHit handle, float deltaX, float deltaY,
                    float aspect, float canvasWidth, float canvasHeight, float minSize);
CropHit HitTestCrop(const CropRect& rect, float x, float y, float tolerance);
bool CropIsFull(const CropRect& rect, float canvasWidth, float canvasHeight);

// 归一化裁剪矩形随 90° 旋转 / 镜像同步变换，保证裁剪内容跟随图像。
CropRect RotateCropClockwise(const CropRect& normalized);
CropRect RotateCropCounterClockwise(const CropRect& normalized);
CropRect FlipCropHorizontal(const CropRect& normalized);
CropRect FlipCropVertical(const CropRect& normalized);

// 像素坐标裁剪矩形随画布 90° 旋转 / 镜像同步变换；
// 传入的 canvasHeight/canvasWidth 是变换前的画布尺寸，旋转后调用方负责交换宽高。
CropRect RotateCropRectClockwise(const CropRect& rect, float canvasHeight);
CropRect RotateCropRectCounterClockwise(const CropRect& rect, float canvasWidth);
CropRect FlipCropRectHorizontal(const CropRect& rect, float canvasWidth);
CropRect FlipCropRectVertical(const CropRect& rect, float canvasHeight);

}  // namespace mediapeek
