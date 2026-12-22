#pragma once

#include <cstdint>

#include <d2d1.h>
#include <d2d1helper.h>

namespace mediapeek {

// 非破坏性编辑状态：仅描述变换参数，不持有像素。
struct EditState {
    int rotationQuarterTurns = 0;  // 顺时针 90° 的倍数，0..3
    bool flipHorizontal = false;
    bool flipVertical = false;
    double angleDegrees = 0.0;     // -45..45，额外任意角度
    // 裁剪矩形，归一化到 D4 + 任意角度后的完整画面。
    float cropLeft = 0.0f;
    float cropTop = 0.0f;
    float cropRight = 1.0f;
    float cropBottom = 1.0f;
};

void NormalizeEditState(EditState& state);
bool EditStateIsIdentity(const EditState& state, uint32_t sourceWidth, uint32_t sourceHeight);
bool EditStateEquals(const EditState& left, const EditState& right);
bool EditStateHasCrop(const EditState& state);

struct EditGeometry {
    uint32_t sourceWidth = 0;
    uint32_t sourceHeight = 0;
    // D4 + 任意角度后的完整画面（裁剪前）。
    uint32_t canvasWidth = 0;
    uint32_t canvasHeight = 0;
    // 用户裁剪矩形（像素，位于完整画面内）。
    uint32_t cropX = 0;
    uint32_t cropY = 0;
    uint32_t cropWidth = 0;
    uint32_t cropHeight = 0;
    uint32_t outputWidth = 0;
    uint32_t outputHeight = 0;
    double angleDegrees = 0.0;
    int rotationQuarterTurns = 0;
    bool flipHorizontal = false;
    bool flipVertical = false;
    D2D1_MATRIX_3X2_F textureToOutput = D2D1::Matrix3x2F::Identity();
};

// logicalWidth/Height 是源文件 EXIF 转正后的真实尺寸；
// textureWidth/Height 是当前预览纹理尺寸（可能被 8192 限制缩放）。
EditGeometry ComputeEditGeometry(const EditState& state, uint32_t logicalWidth,
                                 uint32_t logicalHeight, uint32_t textureWidth,
                                 uint32_t textureHeight);

}  // namespace mediapeek
