#pragma once

#include <cstdint>

#include "presentation/design/video_layout.h"

namespace mediapeek {

// 视频控制条上的命中目标，坐标均为客户区像素。
// speedPopup 为 true 时倍速弹层参与命中，弹层优先于控制条本体。
VideoBarHit HitTestVideoBar(int x, int y, uint32_t clientWidth, uint32_t clientHeight,
                            float dpiScale, bool volumePopup = false,
                            float slideOffset = 0.0f, bool speedPopup = false);

// 倍速弹层内的预设行命中；返回预设下标，未命中返回 -1。
int HitTestVideoSpeedOption(const VideoBarLayout& layout, int x, int y);

// 判断点是否落在控制条上方的画面区域。
bool IsOverVideoContent(int y, uint32_t clientHeight, float dpiScale);

}  // namespace mediapeek
