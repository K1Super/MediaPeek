#include "ui/widgets/media_counter.h"

#include <algorithm>
#include <utility>

#include "presentation/design/components/interaction_policy.h"

namespace mediapeek {
namespace {

constexpr UINT kHoldMs = interaction::kCounterHoldMs;
constexpr UINT kFadeMs = interaction::kCounterFadeOutMs;
constexpr UINT kFrameMs = 16;

float Smoothstep(float value) {
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

void MediaCounter::Attach(HWND hwnd, UINT timerId, std::function<void()> onChanged) {
    hwnd_ = hwnd;
    timerId_ = timerId;
    onChanged_ = std::move(onChanged);
}

void MediaCounter::SetText(std::wstring text) {
    if (text == text_) {
        return;
    }
    text_ = std::move(text);
    if (text_.empty()) {
        phase_ = Phase::Hidden;
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, timerId_);
        }
        return;
    }
    phase_ = Phase::Hold;
    phaseStart_ = GetTickCount64();
    Schedule(kHoldMs);
}

void MediaCounter::SetTextSilently(std::wstring text) {
    if (text == text_ && phase_ == Phase::Hidden) {
        return;
    }
    text_ = std::move(text);
    phase_ = Phase::Hidden;
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, timerId_);
    }
}

void MediaCounter::OnTimer() {
    if (phase_ == Phase::Hidden) {
        return;
    }
    const ULONGLONG elapsed = GetTickCount64() - phaseStart_;
    if (phase_ == Phase::Hold) {
        phase_ = Phase::Fade;
        phaseStart_ = GetTickCount64();
        Schedule(kFrameMs);
    } else if (elapsed >= kFadeMs) {
        phase_ = Phase::Hidden;
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, timerId_);
        }
    } else {
        Schedule(kFrameMs);
    }
    if (onChanged_) {
        onChanged_();
    }
}

float MediaCounter::opacity() const {
    if (phase_ == Phase::Hidden || text_.empty()) {
        return 0.0f;
    }
    if (phase_ == Phase::Hold) {
        return 1.0f;
    }
    const ULONGLONG elapsed = GetTickCount64() - phaseStart_;
    return 1.0f - Smoothstep(static_cast<float>(elapsed) / static_cast<float>(kFadeMs));
}

void MediaCounter::Schedule(UINT delayMs) {
    if (hwnd_ != nullptr) {
        SetTimer(hwnd_, timerId_, delayMs, nullptr);
    }
}

}  // namespace mediapeek
