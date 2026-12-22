#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "domain/audio/audio_track.h"

namespace mediapeek {

// 标签读取结果：ok 表示容器结构有效，不代表所有字段都存在。
// error 仅用于调试与埋点，不直接展示给用户。
struct TagReadResult {
    bool ok = false;
    AudioTags tags;
    AudioCodecInfo codec;
    double durationSeconds = 0.0;
    std::vector<uint8_t> coverBytes;
    std::wstring error;
};

// 按扩展名分派的标签读取入口；只读取必要区段，任何越界声明都按失败处理。
TagReadResult ReadAudioTags(const std::wstring& path);

}  // namespace mediapeek
