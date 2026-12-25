#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "foundation/diagnostics/perf.h"
#include "foundation/diagnostics/ui_stall_monitor.h"
#include "foundation/platform/media_keys.h"
#include "domain/audio/audio_scan.h"
#include "domain/audio/audio_session.h"
#include "playback/audio/cover_cache.h"
#include "presentation/render/d3d_context.h"
#include "presentation/render/ui_background.h"
#include "presentation/render/ui_renderer.h"
#include "ui/audio/audio_controller.h"
#include "ui/audio/audio_renderer.h"
#include "presentation/design/components/interaction_policy.h"
#include "presentation/design/context_menu.h"
#include "ui/image_edit/edit_controller.h"
#include "ui/widgets/hover_hint.h"
#include "ui/image_edit/image_viewport_input.h"
#include "ui/session/media_session.h"
#include "ui/widgets/modal_dialog.h"
#include "presentation/interaction/navigation_coalescer.h"
#include "ui/widgets/status_indicator.h"
#include "ui/widgets/media_counter.h"
#include "ui/video_edit/video_edit_controller.h"
#include "presentation/design/video_layout.h"
#include "presentation/interaction/view_state.h"
#include "ui/shell/window_chrome.h"
#include "domain/video/playback/presentation_clock.h"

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
    // 内容模式单一真源：渲染与输入分支一律以它为准，不再用媒体路径推断。
    enum class ContentMode {
        Photo,
        Video,
        Audio,
    };

    static constexpr UINT_PTR kVideoBarIdleTimerId = 6;
    static constexpr float kVideoBarAnimDurationMs =
        static_cast<float>(interaction::kVideoBarAnimMs);
    // 滚轮输入停顿后一次落位，避免每一格都启动一次视频切换。
    static constexpr UINT_PTR kVideoNavigationTimerId = 7;
    // 音频进度刷新：仅 Audio 模式且正在播放时运行，100ms 全帧重绘。
    static constexpr UINT_PTR kAudioProgressTimerId = 8;
    static constexpr UINT kAudioProgressMs = 100;
    // 图形设备在短时间内反复重置说明环境已无法稳定渲染，继续重试只会停留在无界面状态。
    static constexpr int kDeviceLossLimit = 5;
    static constexpr ULONGLONG kDeviceLossWindowMs = 15000;
    // 同一文件连续触发设备丢失时停止重新加载该文件，保留界面并提示，避免无界面循环。
    static constexpr int kSameMediaLossLimit = 3;

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OpenPath(const std::wstring& path);
    // 音频打开：先执行编辑离开守卫，再清空图片/视频内容并切换到 Audio 模式。
    void EnterAudioPath(const std::wstring& path);
    void EnterAudioFolder(const std::wstring& folder);
    void OpenAudioFolder();
    void OnAudioSessionEvent(AudioSession::Event event);
    void OnAudioCoverReady(std::unique_ptr<CoverResult> result);
    void UpdateAudioProgressTimer();
    void ShowAudioDeleteConfirm();
    std::wstring AudioIndexText() const;
    std::wstring AudioTitleText() const;
    // 音频组合根钩子：集中初始化/收尾，避免 MainWindow 主文件继续膨胀。
    void InitializeAudio();
    void ShutdownAudio();
    void RefreshDefaultPlayerStatus(bool allowToast, bool force = false);
    void OpenDefaultPlayerGuide();
    void UpdateSystemMediaControls();
    void ApplyMediaKeyCommand(int command);
    bool HandleAudioMediaMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandleAudioServiceMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandleAudioTimer(UINT_PTR timerId);
    // 右键菜单的焦点媒体路径：Audio 模式取当前曲目，其余取 MediaSession。
    std::wstring FocusedMediaPath() const;
    bool AudioModeActive() const { return contentMode_ == ContentMode::Audio; }
    void HandleVideoWheelNavigation(short delta);
    void ApplyPendingVideoNavigation();
    void OnSessionEvent(MediaSession::Event event);
    bool InitializeEditController();
    void ShutdownEditController();
    bool InitializeVideoEditController();
    void ShutdownVideoEditController();

    void PerformChromeAction(ChromeButton button);
    // 标题栏三键输入优先于所有覆盖层与控制器，保证窗口控制始终可用。
    bool HandleCaptionButtonMessage(UINT message, WPARAM wParam, LPARAM lParam);
    // 当前是否存在由主窗口驱动的界面过渡动画（不含视频播放本身）。
    bool UiAnimationActive() const;

    float VideoBarHeight() const;
    float VideoBarSlidePixels() const;
    // 控制栏只有在已展开且实际可见时才允许命中，避免不可见控件仍响应点击。
    bool VideoBarInteractive() const;
    // 音量弹层可见状态包含展开与收起过渡帧；命中仍以 volumePopup_ 为准。
    bool VideoVolumePopupVisible() const {
        return volumePopup_ || volumePopupAnimating_ || volumePopupAnim_ > 0.001f;
    }
    VideoBarLayout VideoBarLayoutNow(uint32_t clientWidth, uint32_t clientHeight) const;
    // 控制条指针交互统一入口：按下与双击都只执行一次控件动作，
    // 并持有鼠标捕获保证释放事件必达、按压态必清理。
    void ActivateVideoBarControl(VideoPresenter* video, VideoBarHit hit,
                                 const VideoBarLayout& layout, int x, int y);
    void ExecuteVideoBarAction(VideoPresenter* video, VideoBarHit hit,
                               const VideoBarLayout& layout, int x, int y);
    void CloseVideoPopups();
    // 交互治理：编辑过渡锁、瞬时层互斥与失焦/最小化统一清理入口。
    bool EditTransitionLocked() const;
    void CloseTransientLayers();
    void ClearInteractionState();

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
    void StartVideoRepeatAnimation();
    void UpdateVideoRepeatAnimation();
    void SetVideoVolumePopup(bool open);
    void StartVideoVolumePopupAnimation(bool open);
    void UpdateVideoVolumePopupAnimation();
    void RequestAnimationFrame();
    void ScheduleVideoBarIdle();
    void OnVideoBarIdle();

    void Render();
    BackgroundMode CurrentBackgroundMode() const;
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
    UiBackground uiBackground_;
    std::unique_ptr<MediaSession> mediaSession_;
    // 音频域与图片/视频域并列：会话、扫描、封面、删除服务与界面控制器各自独立。
    ContentMode contentMode_ = ContentMode::Photo;
    std::unique_ptr<AudioSession> audioSession_;
    std::unique_ptr<AudioScan> audioScan_;
    std::unique_ptr<CoverCache> audioCoverCache_;
    std::unique_ptr<DeleteService> audioDeleteService_;
    std::unique_ptr<AudioController> audioController_;
    std::unique_ptr<SystemMediaControls> systemMediaControls_;
    ULONGLONG lastSystemMediaUpdateMs_ = 0;
    std::unique_ptr<AudioRenderer> audioRenderer_;
    std::unique_ptr<ImageBitmap> audioCoverBitmap_;
    std::vector<uint8_t> audioCoverBytes_;
    uint64_t audioCoverBytesSerial_ = 0;
    bool audioProgressTimerRunning_ = false;
    // 播放模式切换只改变播放顺序，序号提示需静默对齐基线而不弹出。
    AudioPlayMode lastAudioPlayMode_ = AudioPlayMode::Loop;
    bool audioPlayModeCounterSeeded_ = false;
    bool audioPlayModeCounterPending_ = false;
    bool defaultPlayerChecked_ = false;
    bool defaultPlayerOurs_ = false;
    ULONGLONG defaultPlayerLastCheckMs_ = 0;
    std::unique_ptr<PresentationClock> presentationClock_;
    // 视频呈现被遮挡后停止时钟；避免动画帧链每帧重建时钟线程。
    bool presentationOccluded_ = false;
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
    // 标题栏按钮双击的第二击只吞掉尾随抬起，不重复触发动作。
    bool captionDoubleClickSwallowUp_ = false;
    // 刚完成一次标题栏按钮点击：随后的双击消息即使坐标已随窗口几何变化也必须吞掉。
    bool captionClickGuard_ = false;
    // 设备恢复期间禁止重入：错误对话框会派发消息，可能再次触发绘制或恢复。
    bool handlingDeviceLoss_ = false;
    int deviceLossCount_ = 0;
    ULONGLONG deviceLossWindowStartMs_ = 0;
    std::wstring lastLostMediaPath_;
    int sameMediaLossCount_ = 0;

    // 视频浏览控制栏的悬停、按压、音量弹层与倍速弹层状态。
    VideoBarHit videoHover_ = VideoBarHit::None;
    VideoBarHit videoPressed_ = VideoBarHit::None;
    double videoDragStartVolume_ = 100.0;
    bool suppressVideoDblClk_ = false;
    bool volumePopup_ = false;
    bool volumeDragging_ = false;
    bool volumePopupAnimating_ = false;
    float volumePopupAnim_ = 0.0f;
    float volumePopupAnimFrom_ = 0.0f;
    float volumePopupAnimTo_ = 0.0f;
    ULONGLONG volumePopupAnimStartMs_ = 0;
    bool speedPopup_ = false;
    int speedHover_ = -1;
    HoverHintGate videoHint_;
    bool videoBarShown_ = false;
    // 控制栏因编辑或导出让位而收起后，回到浏览态时自动滑入恢复。
    bool videoBarSuppressed_ = false;
    bool videoBarAnimating_ = false;
    float videoBarOpacity_ = 0.0f;
    float videoBarAnimFrom_ = 0.0f;
    float videoBarAnimTo_ = 0.0f;
    ULONGLONG videoBarAnimStartMs_ = 0;
    bool videoRepeatAnimating_ = false;
    ULONGLONG videoRepeatAnimStartMs_ = 0;
    float videoRepeatAnim_ = 1.0f;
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
