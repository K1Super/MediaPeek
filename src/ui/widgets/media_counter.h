#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace mediapeek {

// 媒体索引提示：切换后短暂显示，超时自动淡出。
class MediaCounter {
public:
    void Attach(HWND hwnd, UINT timerId, std::function<void()> onChanged);
    void SetText(std::wstring text);
    // 静默同步文本：不触发显示，若正在显示则立即收起。
    void SetTextSilently(std::wstring text);
    void OnTimer();

    const std::wstring& text() const { return text_; }
    float opacity() const;

private:
    enum class Phase { Hidden, Hold, Fade };

    void Schedule(UINT delayMs);

    HWND hwnd_ = nullptr;
    UINT timerId_ = 0;
    std::wstring text_;
    Phase phase_ = Phase::Hidden;
    ULONGLONG phaseStart_ = 0;
    std::function<void()> onChanged_;
};

}  // namespace mediapeek
