#include "ui/status_indicator.h"

#include <utility>

namespace mediapeek {

void StatusIndicator::Attach(HWND hwnd, UINT timerId, UINT durationMs,
                             std::function<void()> onChanged) {
    hwnd_ = hwnd;
    timerId_ = timerId;
    durationMs_ = durationMs;
    onChanged_ = std::move(onChanged);
}

void StatusIndicator::Set(std::wstring text, bool error) {
    text_ = std::move(text);
    error_ = error;
    if (hwnd_ != nullptr) {
        if (text_.empty()) {
            KillTimer(hwnd_, timerId_);
        } else {
            SetTimer(hwnd_, timerId_, durationMs_, nullptr);
        }
    }
    if (onChanged_) {
        onChanged_();
    }
}

void StatusIndicator::Clear() {
    text_.clear();
    error_ = false;
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, timerId_);
    }
    if (onChanged_) {
        onChanged_();
    }
}

void StatusIndicator::OnTimer() {
    Clear();
}

}  // namespace mediapeek
