#pragma once

#include <cstdint>
#include <string_view>

namespace mediapeek {

// 命令等待上限：加载/停止 2000ms；seek 需要等待解码器让出当前帧，放宽到 5000ms；
// 其余属性设置与播放控制 500ms。seek 超时不视为核心故障。
inline uint64_t VideoCommandTimeoutMs(std::string_view command) {
    if (command == "loadfile" || command == "stop") {
        return 2000;
    }
    if (command == "seek") {
        return 5000;
    }
    return 500;
}

// 只有加载与停止超时代表播放核心不可用；seek/属性设置超时不得终止播放。
inline bool VideoCommandTimeoutIsFatal(std::string_view command) {
    return command == "loadfile" || command == "stop";
}

}  // namespace mediapeek
