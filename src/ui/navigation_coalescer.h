#pragma once

namespace mediapeek {

// 视频滚轮导航合并：把连续滚轮增量累积为待执行步数，
// 在输入停顿后一次性跳到最终目标，避免每一格都启动一次视频切换。
class NavigationCoalescer {
public:
    // 正数表示下一项，负数表示上一项；返回本次增量产生的完整步数。
    int AddWheelDelta(int delta);
    // 取出并清空待执行步数；滚轮半格余量保留给下一次输入。
    int TakePendingSteps();
    bool has_pending() const { return pendingSteps_ != 0; }
    void Clear();

private:
    int wheelAccumulator_ = 0;
    int pendingSteps_ = 0;
};

}  // namespace mediapeek
