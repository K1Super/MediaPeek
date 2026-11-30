#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace mediapeek {

// 底部状态提示的文本、错误标记与自动清除定时器。
class StatusIndicator {
public:
    void Attach(HWND hwnd, UINT timerId, UINT durationMs, std::function<void()> onChanged);
    void Set(std::wstring text, bool error);
    void Clear();
    void OnTimer();

    const std::wstring& text() const { return text_; }
    bool error() const { return error_; }

private:
    HWND hwnd_ = nullptr;
    UINT timerId_ = 0;
    UINT durationMs_ = 0;
    std::wstring text_;
    bool error_ = false;
    std::function<void()> onChanged_;
};

}  // namespace mediapeek
