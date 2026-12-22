#pragma once

namespace mediapeek {

// 引擎回读位置与未决目标视为同一位置的最大误差；精确 seeking 下首帧位置与该值内即认为收敛。
inline constexpr double kVideoSeekSettleToleranceSeconds = 0.5;
// 用户发起的定位统一使用精确绝对定位：强制关键帧定位在长 GOP 视频上会回退到前一个关键帧，
// 表现为快进/快退无效或反向跳动。
inline constexpr const char* kVideoSeekCommandFlags = "absolute+exact";

// 解析相对定位目标：以当前有效位置为基准，并按已知时长限制范围。
// duration 非正或非有限表示时长未知，此时只保证结果不小于 0。
double ResolveRelativeSeekTarget(double currentPosition, double duration, double delta);

// 视频定位位置模型：未决定位期间使用乐观目标作为展示与连续定位基准，
// 直到引擎回读位置收敛或被显式取消，避免陈旧回读覆盖用户目标。
class VideoSeekState {
public:
    void Begin(double target);
    void Cancel();
    // 引擎回读位置的收敛判定；返回 true 表示未决定位已收敛关闭。
    bool ObserveEnginePosition(double enginePosition);
    bool pending() const { return pending_; }
    double target() const { return target_; }
    // 有效位置：未决期间为乐观目标，否则为已确认位置。
    double EffectivePosition(double confirmedPosition) const;

private:
    bool pending_ = false;
    double target_ = 0.0;
};

}  // namespace mediapeek
