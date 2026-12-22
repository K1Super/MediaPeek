#pragma once

#include <windows.h>

#include "presentation/design/ui_theme.h"

namespace mediapeek {

struct ChromeWindowOptions {
    HINSTANCE instance = nullptr;
    const wchar_t* className = nullptr;
    WNDPROC windowProc = nullptr;
    const wchar_t* title = nullptr;
    int width = 0;
    int height = 0;
    void* context = nullptr;
};

// 创建无系统标题栏但保留 DWM 阴影、圆角与缩放行为的顶层窗口。
HWND CreateChromeWindow(const ChromeWindowOptions& options);

// 自绘窗口边框的命中测试、拖动/缩放命中与标题栏按钮状态。
class WindowChrome {
public:
    static bool HandleNcCalcSize(HWND hwnd, WPARAM wParam, LPARAM lParam);

    void SetDpiScale(float dpiScale) { dpiScale_ = dpiScale; }
    void SetActive(bool active) { active_ = active; }
    bool active() const { return active_; }
    // 「正在播放」芯片仅在 Photo/Video 模式且窗口非全屏时参与命中。
    void SetNowPlaying(bool visible, bool compact) {
        nowPlayingVisible_ = visible;
        nowPlayingCompact_ = compact;
    }
    static void SetRoundedCorners(HWND hwnd, bool rounded);
    static void EnterFullscreen(HWND hwnd, RECT& savedRect, LONG_PTR& savedStyle,
                                bool& fullscreen);
    static void ExitFullscreen(HWND hwnd, const RECT& savedRect, LONG_PTR savedStyle,
                               bool& fullscreen);

    LRESULT HitTest(HWND hwnd, POINT client, bool fullscreen) const;
    ChromeButton ButtonAt(HWND hwnd, POINT client, bool fullscreen) const;

    // 返回 true 表示消息属于自绘标题栏并已被消费。
    bool OnLButtonDown(HWND hwnd, POINT client, bool fullscreen);
    bool OnLButtonUp(HWND hwnd, POINT client, bool fullscreen, ChromeButton& action);
    bool UpdateHover(HWND hwnd, POINT client, bool fullscreen);
    bool OnMouseLeave();
    void CancelPressed() { pressed_ = ChromeButton::None; }
    void ResetHover() { hovered_ = ChromeButton::None; }
    bool UpdateCursor(HWND hwnd, POINT client, bool fullscreen) const;

    ChromeButton hovered() const { return hovered_; }
    ChromeButton pressed() const { return pressed_; }

private:
    float TitleBarHeight(bool fullscreen) const;

    ChromeButton hovered_ = ChromeButton::None;
    ChromeButton pressed_ = ChromeButton::None;
    bool active_ = true;
    bool nowPlayingVisible_ = false;
    bool nowPlayingCompact_ = false;
    float dpiScale_ = 1.0f;
};

}  // namespace mediapeek
