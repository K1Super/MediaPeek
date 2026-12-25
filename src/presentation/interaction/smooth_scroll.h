#pragma once

namespace mediapeek {

// 时间驱动的临界阻尼滚动跟随模型：目标变化不重置位置与速度，
// 连续滚轮输入与帧率波动下保持运动连续、无过冲且与帧率无关。
class SmoothScroll {
public:
    // 设置目标位置（像素）；目标不变时保持现有运动状态。
    void SetTarget(float target);
    // 立即落位到指定位置并停止运动，用于面板打开、切换队列等非连续场景。
    void SnapTo(float position);
    // 停在当前位置并清除速度，目标同步为当前位置。
    void Stop();
    // 按真实经过时间推进；返回 true 表示仍在运动。
    bool Advance(double deltaSeconds);
    float position() const { return position_; }
    float target() const { return target_; }
    bool moving() const { return moving_; }
    void Reset();

private:
    float position_ = 0.0f;
    float velocity_ = 0.0f;
    float target_ = 0.0f;
    bool moving_ = false;
};

}  // namespace mediapeek
