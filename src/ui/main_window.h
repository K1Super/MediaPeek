#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "diagnostics/perf.h"
#include "render/d3d_context.h"
#include "render/ui_renderer.h"
#include "ui/edit_controller.h"
#include "ui/image_viewport_input.h"
#include "ui/media_session.h"
#include "ui/status_indicator.h"
#include "ui/media_counter.h"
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

    void PromptOpenFile();

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OpenPath(const std::wstring& path);
    void OnSessionEvent(MediaSession::Event event);
    bool InitializeEditController();
    void ShutdownEditController();

    void PerformChromeAction(ChromeButton button);

    float VideoBarHeight() const;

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
    float ViewportTop() const;
    float ViewportBottomInset() const;
    std::wstring IndexText() const;
    void HandleDeviceLost();
    void FailAndCloseRenderer(const wchar_t* text);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    bool servicesReady_ = false;

    D3DContext renderer_;
    UiRenderer uiRenderer_;
    std::unique_ptr<MediaSession> mediaSession_;
    std::unique_ptr<EditController> editController_;
    std::unique_ptr<ImageViewportInput> imageInput_;
    ViewState viewState_;

    Stopwatch lifecycleStopwatch_;
    bool firstPresentLogged_ = false;

    StatusIndicator status_;
    MediaCounter counter_;
    float dpiScale_ = 1.0f;

    bool fullscreen_ = false;
    RECT savedWindowRect_{};
    LONG_PTR savedStyle_ = 0;

    WindowChrome chrome_;
    bool trackingMouseLeave_ = false;
};

}  // namespace mediapeek
