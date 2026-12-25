#pragma once

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "foundation/diagnostics/perf.h"
#include "presentation/render/d3d_context.h"
#include "domain/video/edit/video_edit_state.h"
#include "playback/video/mpv_video_engine.h"
#include "domain/video/playback/playback_render_gate.h"
#include "domain/video/playback/video_request.h"
#include "domain/video/playback/video_seek_state.h"
#include "domain/video/playback/video_switch_gate.h"

namespace mediapeek {

struct VideoCanvasFrame;

struct PreloadEngineReady {
    uint64_t token = 0;
    int slot = -1;
    std::wstring path;
    VideoRequestId requestId = kInvalidVideoRequestId;
    std::unique_ptr<MpvVideoEngine> engine;
    std::wstring error;
};

// 视频引擎后台任务：只承载 mpv 核心初始化或核心拆除，不触碰 D3D 渲染上下文。
struct VideoEngineBackgroundJob {
    virtual ~VideoEngineBackgroundJob() = default;
    virtual void Run() = 0;
};

// 视频呈现层：管理 libmpv 实例、视频纹理与播放控制，不负责窗口创建与图片逻辑。
class VideoPresenter {
public:
    using StatusCallback = std::function<void(std::wstring, bool)>;
    using RenderCallback = std::function<void()>;
    using FrameCallback = std::function<void(int64_t delayUs)>;

    // 截取应用后的区间预览；坐标系为全片秒数。
    struct PlaybackRange {
        bool active = false;
        double in = 0.0;
        double out = 0.0;
    };

    VideoPresenter(HWND notifyWindow, D3DContext& renderer, StatusCallback statusCallback,
                   RenderCallback renderCallback);
    ~VideoPresenter();

    void SetFrameCallback(FrameCallback callback) { frameCallback_ = std::move(callback); }

    // 启动阶段预建 standby 核心，避免首次预载在播放中创建 render context 造成停顿。
    void PrepareStandbyEngine();
    // 双向预载：previous/next 为目标路径；空路径表示该方向没有可预载视频。
    void SetPreloadTargets(const std::wstring& previousPath, VideoRequestId previousRequestId,
                           const std::wstring& nextPath, VideoRequestId nextRequestId);
    void OnPreloadCoreReady(PreloadEngineReady* result);

    VideoPresenter(const VideoPresenter&) = delete;
    VideoPresenter& operator=(const VideoPresenter&) = delete;

    // 加载命令异步受理；运行期失败通过状态回调上报，不阻塞 UI 线程。
    bool Open(const std::wstring& path, VideoRequestId requestId);
    // 界面状态立即失效；播放核心在后台完成停止与句柄释放。
    void Stop();
    void ResetForDeviceLost();
    bool ReopenAfterDeviceLost(VideoRequestId requestId);

    struct PlaybackState {
        bool paused = true;
        double position = 0.0;
        double duration = 0.0;
        std::wstring positionText;
        std::wstring durationText;
    };

    bool Active() const { return active_; }
    bool Frozen() const { return frozen_; }
    // 请求目标已切换但新首帧尚未上屏；此时旧帧只作为占位，不提供旧播放进度。
    bool Switching() const;
    bool Paused() const;
    bool Seeking() const { return seeking_; }
    double Position() const;
    double Duration() const;
    std::wstring StatusText() const;
    PlaybackState GetPlaybackState() const;
    // 请求目标路径；加载期间可能尚未显示。
    const std::wstring& CurrentPath() const { return currentPath_; }
    // 当前实际绘制帧所属路径；加载期间保留上一段视频作为占位。
    const std::wstring& DisplayedPath() const { return switchGate_.displayed_path(); }
    VideoRequestId current_request_id() const { return switchGate_.current_request_id(); }

    // 探测结果注入；显示尺寸为 0 时表示未知，裁剪入口不可用。
    void SetSourceDisplaySize(int width, int height);
    // 已知的视频显示尺寸；任一维为 0 表示尚未探测。
    void SourceDisplaySize(int& width, int& height) const;
    // 视频画面在客户区中的实际显示矩形；bottomInset 为底部让出高度。
    D2D1_RECT_F ContentRect(float width, float height, float topBar,
                            float bottomInset) const;

    void PrepareFrame(uint32_t width, uint32_t height, uint32_t topBarHeight,
                      uint32_t bottomInset);
    // previewCrop 非空时只绘制裁剪子矩形并放大到内容区。
    // transitionFrame 非空时按进出编辑的画布过渡帧绘制，优先级高于其余模式。
    void Draw(D3DContext& renderer, float topBarHeight, float bottomInset,
              const VideoCropRect* previewCrop,
              const VideoCanvasFrame* transitionFrame = nullptr) const;
    void ReportSwap();

    void OnFrameMessage(VideoRequestId requestId);
    void OnEventMessage(const VideoEngineEvent& event);

    void SetPlaybackRange(const PlaybackRange& range);
    void ClearPlaybackRange();
    // 裁剪模式使用照片编辑同款白色画布：只绘制视频内容矩形，黑边让位给画布。
    void SetCropCanvas(bool whiteCanvas);
    void TogglePause();
    void SetPaused(bool paused);
    void SeekTo(double seconds);
    void SeekRelative(double seconds);
    void ChangeVolume(double delta);
    void ToggleMute();
    void SetVolume(double volume);
    double Volume() const { return cachedVolume_; }
    bool Muted() const { return cachedMuted_; }
    void SetMuted(bool muted);
    void ToggleRepeat();
    bool RepeatEnabled() const { return repeat_; }
    // 倍速为会话级偏好：切换视频与重建播放核心后保持，写入范围见 kVideoSpeedMin/Max。
    void SetSpeed(double speed);
    double Speed() const { return cachedSpeed_; }
    void BeginSeek(double ratio);
    void UpdateSeek(double ratio);
    void EndSeek(double ratio);
    void CancelSeek();

    using ReleaseCallback = std::function<void(bool)>;

    // 导出冻结：退役播放核心以释放源文件句柄，保留最后一帧纹理；核心销毁后回调。
    bool RequestFreezeForExport(ReleaseCallback done);
    // 删除等破坏性操作：在渲染线程摘除上下文，后台销毁整个引擎，句柄关闭后回调。
    // 同时驱逐预载池中持有同一路径的核心，确保删除前所有句柄已关闭。
    bool RetireCurrentEngine(ReleaseCallback done);
    void OnEngineRetired(uint64_t token);
    // 导出后异步恢复播放；文件重新加载完成后回调。
    bool RequestResumeAfterExport(bool reopenNewSource, double seconds, bool resumePlaying,
                                  ReleaseCallback done);
    // 控制器销毁前撤销回调，避免完成事件回调到已释放对象。
    void CancelPendingCallbacks();

private:
    // 方向性预载槽：previous 用于后退，next 用于前进，各自持有独立播放核心与首帧纹理。
    enum SlotIndex : size_t {
        kSlotPrevious = 0,
        kSlotNext = 1,
        kSlotCount = 2,
    };

    struct PreloadTarget {
        std::wstring path;
        VideoRequestId requestId = kInvalidVideoRequestId;
    };

    struct StandbySlot {
        std::unique_ptr<MpvVideoEngine> engine;
        std::unique_ptr<ImageBitmap> bitmap;
        std::wstring path;
        std::wstring loadingPath;
        VideoRequestId requestId = kInvalidVideoRequestId;
        uint64_t initToken = 0;
        bool loading = false;
        bool ready = false;
        bool frameRendered = false;
        bool initInFlight = false;
        // 首帧到达时窗口尺寸尚未就绪：保留挂起标记，等 PrepareFrame 补齐尺寸后补渲染。
        bool frameRetry = false;
    };

    // 切换后暂存的可复用核心与纹理；下一次预载直接从池中取用，不销毁重建。
    struct RecycledCore {
        std::unique_ptr<MpvVideoEngine> engine;
        std::unique_ptr<ImageBitmap> bitmap;
    };

    // 按画布帧绘制：先铺底色遮罩再绘制源区域，所有画面模式共用同一条绘制路径。
    void DrawCanvasFrame(D3DContext& renderer, const VideoCanvasFrame& frame, float topBarHeight,
                         float bitmapWidth, float bitmapHeight) const;
    bool EnsureEngine(std::wstring& error);
    // 播放核心创建或晋升后统一回放用户偏好，避免任一绑定路径遗漏设置。
    void ApplyPlaybackPreferences();
    void FinishResume(bool ok);
    void RefreshSourceDisplaySizeFromEngine();
    // 提交一次定位：登记乐观目标并等待引擎回读位置收敛。
    void SeekToTarget(double target);
    // 未决定位与引擎回读位置的收敛同步，处理收敛、取消与超时回滚。
    void SyncSeekPosition();
    // 有效位置：未决定位期间为乐观目标，否则为引擎已确认位置。
    double EffectivePosition() const;
    void SeekAt(double ratio);
    void RefreshPlaybackCache();
    void ApplyPreloadTargets();
    void StartSlotLoad(size_t index);
    void BeginSlotInit(size_t index);
    void ResetSlot(size_t index);
    void ResetPreloadState();
    void OnStandbyFrameMessage(size_t index);
    void PullPendingStandbyFrames();
    void OnStandbyEventMessage(size_t index, const VideoEngineEvent& event);
    bool TryPromotePreloaded(const std::wstring& path, VideoRequestId requestId);
    bool PromoteSlot(size_t index, const std::wstring& path, VideoRequestId requestId,
                     bool frameReady);
    void ParkEngine(std::unique_ptr<MpvVideoEngine> engine);
    void ParkBitmap(std::unique_ptr<ImageBitmap> bitmap);
    std::unique_ptr<MpvVideoEngine> TakeIdleEngine();
    std::unique_ptr<ImageBitmap> TakeIdleBitmap();
    void TrimIdleEngines(size_t keep);
    // 后台队列串行执行预载核心初始化与 mpv 核心拆除，避免线程数量随切换次数增长。
    void EnqueueBackgroundJob(std::unique_ptr<VideoEngineBackgroundJob> job);
    void StopBackgroundWorker();
    // 必须在渲染所有权线程调用：先摘除渲染上下文，再交给后台线程拆除 mpv 核心。
    // D3D 渲染上下文不能在其他线程释放，否则会与 UI 线程渲染竞争设备上下文。
    void RetireEngine(std::unique_ptr<MpvVideoEngine> engine);

    HWND notifyWindow_ = nullptr;
    // 创建与渲染所有权线程（UI 线程）；D3D 渲染上下文只在此时释放。
    DWORD uiThreadId_ = 0;
    D3DContext& renderer_;
    StatusCallback statusCallback_;
    RenderCallback renderCallback_;
    FrameCallback frameCallback_;

    std::unique_ptr<MpvVideoEngine> engine_;
    std::unique_ptr<ImageBitmap> bitmap_;
    std::unique_ptr<ImageBitmap> spareBitmap_;
    StandbySlot slots_[kSlotCount];
    RecycledCore recycled_[kSlotCount];
    PreloadTarget targets_[kSlotCount];
    std::wstring currentPath_;
    std::wstring failedPreloadPath_;
    uint64_t nextPreloadToken_ = 0;
    bool preloadInitInFlight_ = false;
    bool preloadDisabled_ = false;
    uint32_t lastFrameWidth_ = 0;
    uint32_t lastFrameHeight_ = 0;
    VideoSwitchGate switchGate_;
    PlaybackRenderGate playbackGate_;
    bool active_ = false;
    bool faulted_ = false;
    bool sourceSizeAuthoritative_ = false;
    bool seeking_ = false;
    bool cropCanvas_ = false;
    double seekPreviewRatio_ = 0.0;
    bool awaitingFirstFrame_ = false;
    bool frozen_ = false;
    bool bitmapErrorReported_ = false;
    bool firstFrameLogged_ = false;
    bool firstFramePresentedPending_ = false;
    int sourceDisplayWidth_ = 0;
    int sourceDisplayHeight_ = 0;
    PlaybackRange range_{};
    bool pendingResume_ = false;
    double pendingResumeSeconds_ = 0.0;
    bool pendingResumePlaying_ = false;
    // 播放状态缓存：绘制与拖动条渲染不再逐帧查询 mpv 属性。
    double cachedPosition_ = 0.0;
    double cachedDuration_ = 0.0;
    double cachedVolume_ = 100.0;
    bool cachedMuted_ = false;
    double cachedSpeed_ = 1.0;
    bool repeat_ = false;
    bool cachedPaused_ = true;
    bool pendingPauseIntentValid_ = false;
    bool pendingPauseIntent_ = false;
    // 暂停状态下定位也必须拉取目标帧，且只在新帧真正渲染后清除，不能停留在旧画面。
    bool forceFrameAfterSeek_ = false;
    bool seekFramePending_ = false;
    Stopwatch seekFrameStopwatch_;
    VideoSeekState seekState_;
    ReleaseCallback resumeCallback_;
    // 预载初始化与非渲染核心拆除共用的单后台队列；析构时先停止并等待队列结束。
    std::deque<std::unique_ptr<VideoEngineBackgroundJob>> backgroundJobs_;
    std::mutex backgroundMutex_;
    std::condition_variable_any backgroundCv_;
    std::jthread backgroundWorker_;
    bool backgroundStopping_ = false;
    uint64_t nextRetireToken_ = 0;
    std::unordered_map<uint64_t, ReleaseCallback> retireCallbacks_;
    std::unordered_map<uint64_t, int> retirePending_;
    Stopwatch openStopwatch_;
};

}  // namespace mediapeek
