#pragma once

#include <cstdint>

namespace mediapeek {

// 视频导航请求标识由 MediaSession 唯一生成，播放器、探针与预取只消费不生成。
// 进程内单调递增，不复用；旧请求的帧、事件与探针结果必须被丢弃。
using VideoRequestId = uint64_t;

constexpr VideoRequestId kInvalidVideoRequestId = 0;

// 引擎线程回投给 UI 的事件；堆分配后由消息接收方释放。
struct VideoEngineEvent {
    VideoRequestId requestId = kInvalidVideoRequestId;
    int eventId = 0;
    int errorCode = 0;
    // 仅释放完成事件使用；与 VideoPresenter 的释放令牌对应。
    uint64_t releaseToken = 0;
};

}  // namespace mediapeek
