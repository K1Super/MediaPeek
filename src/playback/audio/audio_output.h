#pragma once

namespace mediapeek {

// 只读探测系统是否存在可用的音频输出设备；无法判定时返回 true，避免误报。
bool HasAudioOutputDevice();

}  // namespace mediapeek
