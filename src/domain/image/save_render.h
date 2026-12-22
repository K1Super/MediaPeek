#pragma once

#include <string>

#include <d2d1.h>

#include "domain/image/wic_transform.h"

namespace mediapeek {

// 用独立硬件 D3D11（失败退 WARP）+ D2D DeviceContext 完成任意角度旋转、
// 自动裁剪与可选缩放。输入/输出均为直通 RGBA。
bool RenderWithMatrix(const RgbaBitmap& source, const D2D1_MATRIX_3X2_F& textureToOutput,
                      uint32_t outputWidth, uint32_t outputHeight, bool opaqueBackground,
                      RgbaBitmap& output, std::wstring& error);

}  // namespace mediapeek
