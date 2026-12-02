#pragma once

#include <cstdint>

#include "ui/video_layout.h"

namespace mediapeek {

// 视频控制条上的命中目标，坐标均为客户区像素。
VideoBarHit HitTestVideoBar(int x, int y, uint32_t clientWidth, uint32_t clientHeight,
                            float dpiScale, bool volumePopup = false,
                            float slideOffset = 0.0f);

// 判断点是否落在控制条上方的画面区域。
bool IsOverVideoContent(int y, uint32_t clientHeight, float dpiScale);

}  // namespace mediapeek
