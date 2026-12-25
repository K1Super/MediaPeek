#include "ui/widgets/status_indicator.h"

#include <algorithm>
#include <utility>

#include "presentation/design/components/interaction_policy.h"

namespace mediapeek {
namespace {

constexpr UINT kFrameMs = 16;
constexpr ULONGLONG kFadeInMs = interaction::kToastFadeInMs;
constexpr ULONGLONG kFadeOutMs = interaction::kToastFadeOutMs;

float Smoothstep(float value) {
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

void StatusIndicator::Attach(HWND hwnd, UINT timerId, UINT durationMs,
                             std::function<void()> onChanged) {
    hwnd_ = hwnd;
    timerId_ = timerId;
    durationMs_ = durationMs;
    onChanged_ = std::move(onChanged);
}

void StatusIndicator::Set(std::wstring text, bool error) {
    if (text.empty()) {
        Clear();
        return;
    }
    // 连续提示时直接续显，避免从全亮回落到透明造成闪烁。
    const bool wasVisible = !text_.empty() && phase_ != Phase::Hidden;
    text_ = std::move(text);
    error_ = error;
    phaseStart_ = GetTickCount64();
    if (wasVisible) {
        phase_ = Phase::Hold;
        Schedule(durationMs_);
    } else {
        phase_ = Phase::FadeIn;
        Schedule(kFrameMs);
    }
    if (onChanged_) {
        onChanged_();
    }
}

void StatusIndicator::Clear() {
    text_.clear();
    error_ = false;
    phase_ = Phase::Hidden;
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, timerId_);
    }
    if (onChanged_) {
        onChanged_();
    }
}

void StatusIndicator::OnTimer() {
    if (text_.empty()) {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG elapsed = now - phaseStart_;
    switch (phase_) {
        case Phase::FadeIn:
            if (elapsed >= kFadeInMs) {
                phase_ = Phase::Hold;
                phaseStart_ = now;
                Schedule(durationMs_);
            } else {
                Schedule(kFrameMs);
            }
            break;
        case Phase::Hold:
            phase_ = Phase::FadeOut;
            phaseStart_ = now;
            Schedule(kFrameMs);
            break;
        case Phase::FadeOut:
            if (elapsed >= kFadeOutMs) {
                text_.clear();
                error_ = false;
                phase_ = Phase::Hidden;
                if (hwnd_ != nullptr) {
                    KillTimer(hwnd_, timerId_);
                }
            } else {
                Schedule(kFrameMs);
            }
            break;
        case Phase::Hidden:
            break;
    }
    if (onChanged_) {
        onChanged_();
    }
}

float StatusIndicator::opacity() const {
    if (text_.empty() || phase_ == Phase::Hidden) {
        return 0.0f;
    }
    const ULONGLONG elapsed = GetTickCount64() - phaseStart_;
    switch (phase_) {
        case Phase::FadeIn:
            return Smoothstep(static_cast<float>(elapsed) / static_cast<float>(kFadeInMs));
        case Phase::FadeOut:
            return 1.0f -
                   Smoothstep(static_cast<float>(elapsed) / static_cast<float>(kFadeOutMs));
        default:
            return 1.0f;
    }
}

void StatusIndicator::Schedule(UINT delayMs) {
    if (hwnd_ != nullptr) {
        SetTimer(hwnd_, timerId_, delayMs, nullptr);
    }
}

}  // namespace mediapeek
