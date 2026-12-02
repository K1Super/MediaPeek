#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "diagnostics/perf.h"
#include "diagnostics/ui_stall_monitor.h"
#include "render/d3d_context.h"
#include "render/ui_renderer.h"
#include "ui/context_menu.h"
#include "ui/edit_controller.h"
#include "ui/hover_hint.h"
#include "ui/image_viewport_input.h"
#include "ui/media_session.h"
#include "ui/modal_dialog.h"
#include "ui/navigation_coalescer.h"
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
    // 创建与显示分离：关联注册等启动期工作在窗口可见前完成，副实例转发通道已先行启动。
    void Show();
    HWND hwnd() const { return hwnd_; }

    void PromptOpenFile();

private:
    static constexpr UINT_PTR kVideoBarIdleTimerId = 6;
    static constexpr UINT kVideoBarIdleMs = 3000;
    static constexpr float kVideoBarAnimDurationMs = 200.0f;
    // 滚轮输入停顿后一次落位，避免每一格都启动一次视频切换。
    static constexpr UINT_PTR kVideoNavigationTimerId = 7;
    static constexpr UINT kVideoNavigationSettleMs = 90;
    // 图形设备在短时间内反复重置说明环境已无法稳定渲染，继续重试只会停留在无界面状态。
    static constexpr int kDeviceLossLimit = 5;
    static constexpr ULONGLONG kDeviceLossWindowMs = 15000;
    // 同一文件连续触发设备丢失时停止重新加载该文件，保留界面并提示，避免无界面循环。
    static constexpr int kSameMediaLossLimit = 3;

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OpenPath(const std::wstring& path);
    void HandleVideoWheelNavigation(short delta);
    void ApplyPendingVideoNavigation();
    void OnSessionEvent(MediaSession::Event event);
    bool InitializeEditController();
    void ShutdownEditController();
    bool InitializeVideoEditController();
    void ShutdownVideoEditController();

    void PerformChromeAction(ChromeButton button);

    float VideoBarHeight() const;
    float VideoBarSlidePixels() const;
    // 控制栏只有在已展开且实际可见时才允许命中，避免不可见控件仍响应点击。
    bool VideoBarInteractive() const;
    VideoBarLayout VideoBarLayoutNow(uint32_t clientWidth, uint32_t clientHeight) const;
    // 控制条指针交互统一入口：按下与双击都只执行一次控件动作，
    // 并持有鼠标捕获保证释放事件必达、按压态必清理。
    void ActivateVideoBarControl(VideoPresenter* video, VideoBarHit hit,
                                 const VideoBarLayout& layout, int x, int y);
    void CloseVideoPopups();

    // 自绘右键菜单：打开、关闭、输入路由与命令执行。
    void OpenContextMenu(POINT screen);
    void CloseContextMenu();
    bool HandleContextMenuMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void MoveContextMenuHover(int direction);
    void ExecuteContextMenuCommand(MediaContextCommand command);
    MediaContextMenuLayout ContextMenuLayoutNow() const;
    bool ContextMenuHasMedia() const;
    // 编辑、保存、导出或静默重载期间禁止打开菜单，避免破坏进行中的会话。
    bool ContextMenuBlocked() const;

    // 文件属性面板：居中只读卡片，与右键菜单互斥。
    void ShowCurrentProperties();
    void ClosePropertyPanel();
    bool HandlePropertyPanelMessage(UINT message, WPARAM wParam, LPARAM lParam);

    // 应用级模态卡片：接管输入、压暗内容并在结果产生后回调调用方。
    bool ShowModalDialog(DialogRequest request, std::function<void(int)> onResult);
    void DispatchModalResult();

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
    std::wstring initialPath_;

    D3DContext renderer_;
    UiRenderer uiRenderer_;
    std::unique_ptr<MediaSession> mediaSession_;
    std::unique_ptr<PresentationClock> presentationClock_;
    std::unique_ptr<EditController> editController_;
    std::unique_ptr<VideoEditController> videoEditController_;
    std::unique_ptr<ModalDialog> modalDialog_;
    bool modalDialogReady_ = false;
    std::function<void(int)> modalResultHandler_;
    std::unique_ptr<ImageViewportInput> imageInput_;
    ViewState viewState_;
    NavigationCoalescer videoNavigation_;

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
    // 本帧标题栏是否完成绘制；未绘制时禁用标题栏按钮命中，保证可见性与可交互性一致。
    bool chromePainted_ = false;
    // 设备恢复期间禁止重入：错误对话框会派发消息，可能再次触发绘制或恢复。
    bool handlingDeviceLoss_ = false;
    int deviceLossCount_ = 0;
    ULONGLONG deviceLossWindowStartMs_ = 0;
    std::wstring lastLostMediaPath_;
    int sameMediaLossCount_ = 0;

    // 视频浏览控制栏的悬停、按压、音量弹层与倍速弹层状态。
    VideoBarHit videoHover_ = VideoBarHit::None;
    VideoBarHit videoPressed_ = VideoBarHit::None;
    bool volumePopup_ = false;
    bool volumeDragging_ = false;
    bool speedPopup_ = false;
    int speedHover_ = -1;
    HoverHintGate videoHint_;
    bool videoBarShown_ = false;
    bool videoBarAnimating_ = false;
    float videoBarOpacity_ = 0.0f;
    float videoBarAnimFrom_ = 0.0f;
    float videoBarAnimTo_ = 0.0f;
    ULONGLONG videoBarAnimStartMs_ = 0;
    bool contextMenuOpen_ = false;
    D2D1_POINT_2F contextMenuAnchor_{};
    int contextMenuHover_ = -1;
    int contextMenuPressed_ = -1;
    bool propertyPanelOpen_ = false;
    std::vector<PropertyPanelRow> propertyPanelRows_;
    bool pausePresentPending_ = false;
    Stopwatch pausePresentStopwatch_;
    bool seekPresentPending_ = false;
    Stopwatch seekPresentStopwatch_;
};

}  // namespace mediapeek
