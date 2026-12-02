#pragma once

#include <cstdint>

namespace mediapeek {

// 关联一次切换的输入、标题更新、加载与首帧呈现阶段。
// 仅由窗口消息线程调用；日志未启用时所有接口为空操作。
class VideoSwitchTrace {
public:
    static uint64_t BeginNavigation();
    static uint64_t Current();
    static void Mark(const char* stage);
};

}  // namespace mediapeek
