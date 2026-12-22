#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace mediapeek {

// 顶部居中 Toast 的文本、错误标记与淡入淡出时间线。
class StatusIndicator {
public:
    void Attach(HWND hwnd, UINT timerId, UINT durationMs, std::function<void()> onChanged);
    void Set(std::wstring text, bool error);
    void Clear();
    void OnTimer();

    const std::wstring& text() const { return text_; }
    bool error() const { return error_; }
    float opacity() const;

private:
    enum class Phase { Hidden, FadeIn, Hold, FadeOut };

    void Schedule(UINT delayMs);

    HWND hwnd_ = nullptr;
    UINT timerId_ = 0;
    UINT durationMs_ = 0;
    std::wstring text_;
    bool error_ = false;
    Phase phase_ = Phase::Hidden;
    ULONGLONG phaseStart_ = 0;
    std::function<void()> onChanged_;
};

}  // namespace mediapeek
