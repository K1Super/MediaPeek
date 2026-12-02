#pragma once

#include <string>

namespace mediapeek {

// 像素坐标系下的裁剪矩形；宽高必须为偶数，供 H.264 4:2:0 编码使用。
struct PixelCrop {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// 归一化裁剪矩形，坐标系为用户看到的显示方向（容器旋转之后）。
struct VideoCropRect {
    float left = 0.0f;
    float top = 0.0f;
    float right = 1.0f;
    float bottom = 1.0f;
};

// 视频编辑状态只描述裁剪与截取参数，不持有媒体资源，可安全跨线程复制。
struct VideoEditState {
    VideoCropRect crop;
    bool hasCrop = false;
    bool hasTrim = false;
    double trimIn = 0.0;   // 秒，含入点
    double trimOut = 0.0;  // 秒，不含出点
};

struct VideoEditGeometry {
    int displayWidth = 0;
    int displayHeight = 0;
    PixelCrop crop{};
    int outputWidth = 0;
    int outputHeight = 0;
    double outputDuration = 0.0;
};

// 将归一化裁剪矩形换算为偶数对齐的像素矩形。
// 返回空结果表示输入无效或显示尺寸不足两个像素。
PixelCrop SnapCropToEvenPixels(const VideoCropRect& crop, int displayWidth,
                               int displayHeight);

// 计算导出尺寸与时长；截取范围非法时返回全零结果。
VideoEditGeometry ComputeVideoEditGeometry(const VideoEditState& state, int displayWidth,
                                           int displayHeight, double duration,
                                           double frameRate);

// 无裁剪且无截取，或截取范围覆盖全片时视为空编辑。
bool VideoEditStateIsIdentity(const VideoEditState& state, double duration);

// 校验截取范围；最短时长取 0.1 秒与单帧时长中的较大者。
bool ValidateTrimRange(double trimIn, double trimOut, double duration, double frameRate,
                       std::wstring& error);

}  // namespace mediapeek
