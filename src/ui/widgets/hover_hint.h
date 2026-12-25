#pragma once

#include <windows.h>

#include <functional>
#include <utility>

#include "presentation/design/components/interaction_policy.h"

namespace mediapeek {

// 悬浮提示统一延迟：同一目标连续悬浮满该时长后才显示（策略常量见 interaction_policy.h）。

// 全部控制器共享主窗口，定时器 ID 必须在整个窗口范围内唯一。
constexpr UINT_PTR kVideoHintTimerId = 3;      // 视频播放底栏
constexpr UINT_PTR kEditHintTimerId = 4;       // 照片编辑
constexpr UINT_PTR kVideoEditHintTimerId = 5;  // 视频编辑
constexpr UINT_PTR kAudioHintTimerId = 9;      // 音频界面

// 悬浮提示门：目标键变化即重新计时，延迟到达后触发一次重绘。
class HoverHintGate {
public:
    ~HoverHintGate() {
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, timerId_);
        }
    }

    void Attach(HWND hwnd, UINT_PTR timerId, std::function<void()> onReveal) {
        hwnd_ = hwnd;
        timerId_ = timerId;
        onReveal_ = std::move(onReveal);
    }

    // target < 0 表示当前没有提示目标。
    void SetTarget(int target) {
        if (target == target_) {
            return;
        }
        target_ = target;
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, timerId_);
        }
        if (target_ < 0) {
            return;
        }
        since_ = GetTickCount64();
        if (hwnd_ != nullptr) {
            SetTimer(hwnd_, timerId_, interaction::kHoverHintDelayMs, nullptr);
        }
    }

    bool Visible() const {
        return target_ >= 0 && since_ != 0 &&
               GetTickCount64() - since_ >= interaction::kHoverHintDelayMs;
    }

    bool OnTimer(UINT_PTR timerId) {
        if (timerId != timerId_) {
            return false;
        }
        KillTimer(hwnd_, timerId_);
        if (target_ < 0) {
            return true;
        }
        const ULONGLONG elapsed = GetTickCount64() - since_;
        if (elapsed >= interaction::kHoverHintDelayMs) {
            if (onReveal_) {
                onReveal_();
            }
        } else if (hwnd_ != nullptr) {
            SetTimer(hwnd_, timerId_,
                     static_cast<UINT>(interaction::kHoverHintDelayMs - elapsed), nullptr);
        }
        return true;
    }

    void Reset() {
        SetTarget(-1);
        since_ = 0;
    }

private:
    HWND hwnd_ = nullptr;
    UINT_PTR timerId_ = 0;
    int target_ = -1;
    ULONGLONG since_ = 0;
    std::function<void()> onReveal_;
};

}  // namespace mediapeek
