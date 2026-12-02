#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "diagnostics/perf.h"
#include "diagnostics/ui_stall_monitor.h"
#include "render/d3d_context.h"
#include "render/ui_renderer.h"
#include "ui/edit_controller.h"
#include "ui/hover_hint.h"
#include "ui/image_viewport_input.h"
#include "ui/media_session.h"
#include "ui/status_indicator.h"
#include "ui/media_counter.h"
#include "ui/video_edit/video_edit_controller.h"
#include "ui/video_layout.h"
#include "ui/view_state.h"
#include "ui/window_chrome.h"
#include "video/playback/presentation_clock.h"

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
    static constexpr UINT_PTR kVideoBarIdleTimerId = 6;
    static constexpr UINT kVideoBarIdleMs = 3000;
    static constexpr float kVideoBarAnimDurationMs = 200.0f;

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OpenPath(const std::wstring& path);
    void OnSessionEvent(MediaSession::Event event);
    bool InitializeEditController();
    void ShutdownEditController();
    bool InitializeVideoEditController();
    void ShutdownVideoEditController();

    void PerformChromeAction(ChromeButton button);

    float VideoBarHeight() const;
    float VideoBarSlidePixels() const;
    VideoBarLayout VideoBarLayoutNow(uint32_t clientWidth, uint32_t clientHeight) const;
    // 控制条指针交互统一入口：按下与双击都只执行一次控件动作，
    // 并持有鼠标捕获保证释放事件必达、按压态必清理。
    void ActivateVideoBarControl(VideoPresenter* video, VideoBarHit hit,
                                 const VideoBarLayout& layout, int x, int y);
    void CloseVideoVolumePopup();

    // 视频底栏空闲自动收起：空闲计时、滑动淡入淡出与命中开关。
    void NoteVideoActivity();
    void ShowVideoBar();
    void HideVideoBar();
    void StartVideoBarAnimation(float target);
    void UpdateVideoBarAnimation();
    void RequestVideoBarAnimationFrame();
    void ScheduleVideoBarIdle();
    void OnVideoBarIdle();

    void Render();
    void RequestRender();
    void PresentVideoFrame();
    void EnsurePresentationClock();
    void ToggleVideoPause(VideoPresenter* video);
    void SeekVideoRelative(VideoPresenter* video, double seconds);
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
    std::unique_ptr<PresentationClock> presentationClock_;
    std::unique_ptr<EditController> editController_;
    std::unique_ptr<VideoEditController> videoEditController_;
    std::unique_ptr<ImageViewportInput> imageInput_;
    ViewState viewState_;

    Stopwatch lifecycleStopwatch_;
    bool firstPresentLogged_ = false;
    UiStallMonitor stallMonitor_;

    StatusIndicator status_;
    MediaCounter counter_;
    float dpiScale_ = 1.0f;

    bool fullscreen_ = false;
    RECT savedWindowRect_{};
    LONG_PTR savedStyle_ = 0;

    WindowChrome chrome_;
    bool trackingMouseLeave_ = false;

    // 视频浏览控制栏的悬停、按压与音量弹层状态。
    VideoBarHit videoHover_ = VideoBarHit::None;
    VideoBarHit videoPressed_ = VideoBarHit::None;
    bool volumePopup_ = false;
    bool volumeDragging_ = false;
    HoverHintGate videoHint_;
    bool videoBarShown_ = false;
    bool videoBarAnimating_ = false;
    float videoBarOpacity_ = 0.0f;
    float videoBarAnimFrom_ = 0.0f;
    float videoBarAnimTo_ = 0.0f;
    ULONGLONG videoBarAnimStartMs_ = 0;
    bool pausePresentPending_ = false;
    Stopwatch pausePresentStopwatch_;
    bool seekPresentPending_ = false;
    Stopwatch seekPresentStopwatch_;
};

}  // namespace mediapeek
