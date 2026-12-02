#pragma once

namespace mediapeek {

// 播放意图与帧拉取解耦：暂停点击立即冻结当前纹理，不等待 mpv 命令完成。
// 切换/恢复时仍允许首帧拉取，确保目标视频的暂停首帧可见。
class PlaybackRenderGate {
public:
    void SetIntentPaused(bool paused) { paused_ = paused; }
    bool intent_paused() const { return paused_; }
    bool ShouldPullFrames(bool awaitingFirstFrame) const {
        return !paused_ || awaitingFirstFrame;
    }
    void Reset() { paused_ = false; }

private:
    bool paused_ = false;
};

}  // namespace mediapeek
