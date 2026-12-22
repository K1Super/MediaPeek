#include "ui/shell/window_chrome.h"

#include <dwmapi.h>

#include <algorithm>

#include "presentation/design/resource_ids.h"

namespace mediapeek {
namespace {

constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmCornerRound = 2;
constexpr DWORD kDwmColorNone = 0xFFFFFFFE;

bool InRect(const RECT& rect, POINT point) {
    return point.x >= rect.left && point.y >= rect.top && point.x < rect.right &&
           point.y < rect.bottom;
}

}  // namespace

HWND CreateChromeWindow(const ChromeWindowOptions& options) {
    if (options.instance == nullptr || options.className == nullptr ||
        options.windowProc == nullptr) {
        return nullptr;
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    windowClass.lpfnWndProc = options.windowProc;
    windowClass.hInstance = options.instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = static_cast<HICON>(LoadImageW(
        options.instance, MAKEINTRESOURCEW(IDI_MEDIAPEEK_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    if (windowClass.hIcon == nullptr) {
        windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    windowClass.hIconSm = static_cast<HICON>(LoadImageW(
        options.instance, MAKEINTRESOURCEW(IDI_MEDIAPEEK_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    windowClass.lpszClassName = options.className;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return nullptr;
    }

    const DWORD windowStyle =
        WS_POPUP | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, options.className,
                                options.title != nullptr ? options.title : L"", windowStyle,
                                CW_USEDEFAULT, CW_USEDEFAULT, options.width, options.height,
                                nullptr, nullptr, options.instance, options.context);
    if (hwnd == nullptr) {
        return nullptr;
    }
    // 创建时的非客户区由系统按默认帧计算，强制重算一次以让自绘客户区覆盖整个窗口。
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    const DWORD cornerPreference = kDwmCornerRound;
    DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &cornerPreference,
                          sizeof(cornerPreference));
    const DWORD borderColor = kDwmColorNone;
    DwmSetWindowAttribute(hwnd, kDwmBorderColor, &borderColor, sizeof(borderColor));

    RECT windowRect{};
    GetWindowRect(hwnd, &windowRect);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &monitorInfo)) {
        const int width = windowRect.right - windowRect.left;
        const int height = windowRect.bottom - windowRect.top;
        const int x = monitorInfo.rcWork.left +
                      ((monitorInfo.rcWork.right - monitorInfo.rcWork.left) - width) / 2;
        const int y = monitorInfo.rcWork.top +
                      ((monitorInfo.rcWork.bottom - monitorInfo.rcWork.top) - height) / 2;
        SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    return hwnd;
}

void WindowChrome::SetRoundedCorners(HWND hwnd, bool rounded) {
    const DWORD preference = rounded ? kDwmCornerRound : 1;
    DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &preference, sizeof(preference));
}

void WindowChrome::EnterFullscreen(HWND hwnd, RECT& savedRect, LONG_PTR& savedStyle,
                                   bool& fullscreen) {
    savedStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
    GetWindowRect(hwnd, &savedRect);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitorInfo)) {
        return;
    }
    SetWindowLongPtrW(hwnd, GWL_STYLE,
                      savedStyle & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                                     WS_MAXIMIZEBOX | WS_SYSMENU));
    SetRoundedCorners(hwnd, false);
    SetWindowPos(hwnd, HWND_TOP, monitorInfo.rcMonitor.left, monitorInfo.rcMonitor.top,
                 monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left,
                 monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top,
                 SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    fullscreen = true;
}

void WindowChrome::ExitFullscreen(HWND hwnd, const RECT& savedRect, LONG_PTR savedStyle,
                                  bool& fullscreen) {
    SetWindowLongPtrW(hwnd, GWL_STYLE, savedStyle);
    SetRoundedCorners(hwnd, true);
    SetWindowPos(hwnd, nullptr, savedRect.left, savedRect.top, savedRect.right - savedRect.left,
                 savedRect.bottom - savedRect.top,
                 SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE);
    fullscreen = false;
}

bool WindowChrome::HandleNcCalcSize(HWND hwnd, WPARAM wParam, LPARAM lParam) {
    if (wParam != TRUE) {
        return false;
    }
    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
    if (IsZoomed(hwnd) && params != nullptr) {
        // 最大化时让客户区精确贴合工作区，避免按帧宽推算产生 1px 缝隙。
        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitorInfo)) {
            params->rgrc[0] = monitorInfo.rcWork;
        }
    }
    return true;
}

float WindowChrome::TitleBarHeight(bool fullscreen) const {
    return fullscreen ? 0.0f : kTitleBarHeightDip * std::max(1.0f, dpiScale_);
}

ChromeButton WindowChrome::ButtonAt(HWND hwnd, POINT client, bool fullscreen) const {
    if (fullscreen || hwnd == nullptr) {
        return ChromeButton::None;
    }
    RECT rect{};
    GetClientRect(hwnd, &rect);
    if (!InRect(rect, client)) {
        return ChromeButton::None;
    }
    const float width = static_cast<float>(rect.right - rect.left);
    const float scale = std::max(1.0f, dpiScale_);
    const float chipWidth =
        nowPlayingVisible_
            ? (nowPlayingCompact_ ? kNowPlayingChipCompactWidthDip : kNowPlayingChipWidthDip) *
                  scale
            : 0.0f;
    const ChromeLayout layout =
        ComputeChromeLayout(width, static_cast<float>(rect.bottom - rect.top), dpiScale_,
                            chipWidth);
    D2D1_RECT_F chip{};
    const D2D1_RECT_F* chipPointer = nullptr;
    if (nowPlayingVisible_) {
        chip = ComputeNowPlayingChipRect(width, dpiScale_, nowPlayingCompact_);
        chipPointer = &chip;
    }
    return HitTestChromeButton(layout, static_cast<float>(client.x),
                               static_cast<float>(client.y), chipPointer);
}

LRESULT WindowChrome::HitTest(HWND hwnd, POINT client, bool fullscreen) const {
    if (hwnd == nullptr) {
        return HTCLIENT;
    }
    RECT rect{};
    GetClientRect(hwnd, &rect);
    if (!InRect(rect, client)) {
        return HTNOWHERE;
    }
    if (fullscreen) {
        return HTCLIENT;
    }
    if (!IsZoomed(hwnd)) {
        const float border = kResizeBorderDip * std::max(1.0f, dpiScale_);
        const bool left = static_cast<float>(client.x) < border;
        const bool right = static_cast<float>(client.x) >= static_cast<float>(rect.right) - border;
        const bool top = static_cast<float>(client.y) < border;
        const bool bottom =
            static_cast<float>(client.y) >= static_cast<float>(rect.bottom) - border;
        if (top && left) {
            return HTTOPLEFT;
        }
        if (top && right) {
            return HTTOPRIGHT;
        }
        if (bottom && left) {
            return HTBOTTOMLEFT;
        }
        if (bottom && right) {
            return HTBOTTOMRIGHT;
        }
        if (left) {
            return HTLEFT;
        }
        if (right) {
            return HTRIGHT;
        }
        if (top) {
            return HTTOP;
        }
        if (bottom) {
            return HTBOTTOM;
        }
    }
    if (static_cast<float>(client.y) < TitleBarHeight(false) &&
        ButtonAt(hwnd, client, false) == ChromeButton::None) {
        return HTCAPTION;
    }
    return HTCLIENT;
}

bool WindowChrome::OnLButtonDown(HWND hwnd, POINT client, bool fullscreen) {
    if (fullscreen || static_cast<float>(client.y) >= TitleBarHeight(fullscreen)) {
        return false;
    }
    const ChromeButton button = ButtonAt(hwnd, client, fullscreen);
    if (button != ChromeButton::None) {
        pressed_ = button;
        SetCapture(hwnd);
    }
    return true;
}

bool WindowChrome::OnLButtonUp(HWND hwnd, POINT client, bool fullscreen,
                               ChromeButton& action) {
    action = ChromeButton::None;
    if (pressed_ == ChromeButton::None) {
        return false;
    }
    const ChromeButton button = pressed_;
    pressed_ = ChromeButton::None;
    ReleaseCapture();
    const ChromeButton hit = ButtonAt(hwnd, client, fullscreen);
    if (hit == button) {
        action = button;
    }
    return true;
}

bool WindowChrome::UpdateHover(HWND hwnd, POINT client, bool fullscreen) {
    const ChromeButton hovered = ButtonAt(hwnd, client, fullscreen);
    if (hovered == hovered_) {
        return false;
    }
    hovered_ = hovered;
    return true;
}

bool WindowChrome::OnMouseLeave() {
    if (hovered_ == ChromeButton::None) {
        return false;
    }
    hovered_ = ChromeButton::None;
    return true;
}

bool WindowChrome::UpdateCursor(HWND hwnd, POINT client, bool fullscreen) const {
    if (ButtonAt(hwnd, client, fullscreen) == ChromeButton::None) {
        return false;
    }
    SetCursor(LoadCursorW(nullptr, IDC_HAND));
    return true;
}

}  // namespace mediapeek
