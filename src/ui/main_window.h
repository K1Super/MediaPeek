#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "diagnostics/perf.h"
#include "render/d3d_context.h"
#include "render/ui_renderer.h"
#include "ui/media_session.h"
#include "ui/status_indicator.h"
#include "ui/view_state.h"
#include "ui/window_chrome.h"

namespace mediapeek {

class MainWindow {
public:
    MainWindow() = default;
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE instance, const std::wstring& initialPath);
    HWND hwnd() const { return hwnd_; }

    void PromptOpenFile(bool closeOnCancel);

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OpenPath(const std::wstring& path);
    void OnSessionEvent(MediaSession::Event event);

    bool HasMedia() const;
    void PerformChromeAction(ChromeButton button);

    float VideoBarHeight() const;

    void ZoomBy(float factor);
    void HandleWheel(short delta, LPARAM lParam);

    void Render();
    void RequestRender();
    void UpdateTitle();
    void SetStatus(std::wstring text, bool error);
    void RefitIfNeeded();

    void ToggleFullscreen();
    void EnterFullscreen();
    void ExitFullscreen();

    float DpiScale() const;
    float TopBarHeight() const;
    float ContentMargin() const;
    std::wstring MetaText() const;
    void HandleDeviceLost();

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    bool servicesReady_ = false;

    D3DContext renderer_;
    UiRenderer uiRenderer_;
    std::unique_ptr<MediaSession> mediaSession_;
    ViewState viewState_;

    Stopwatch lifecycleStopwatch_;
    bool firstPresentLogged_ = false;

    StatusIndicator status_;
    float dpiScale_ = 1.0f;

    bool fullscreen_ = false;
    bool dragging_ = false;
    POINT lastMouse_{};
    RECT savedWindowRect_{};
    LONG_PTR savedStyle_ = 0;

    WindowChrome chrome_;
    bool trackingMouseLeave_ = false;
    int wheelAccumulator_ = 0;
};

}  // namespace mediapeek
