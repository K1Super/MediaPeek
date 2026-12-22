#pragma once

#include <windows.h>

#include <d3d11.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "foundation/mpv/mpv_api.h"
#include "domain/video/playback/video_request.h"

namespace mediapeek {

// 自定义事件：mpv 的 END_FILE 只携带原因，加载失败与命令超时需要显式事件通知界面。
constexpr int kVideoLoadErrorEvent = 1000;
constexpr int kVideoCommandTimeoutEvent = 1001;

// 倍速下发区间：覆盖慢放与快速浏览，超出范围按边界值下发，避免非预期速率。
constexpr double kVideoSpeedMin = 0.25;
constexpr double kVideoSpeedMax = 4.0;

// 一个可复用的 libmpv 实例：通过 D3D11 render API 把视频画到调用方提供的纹理，
// 与图片、UI 共用同一个 D3D11 设备，不使用子窗口或 airspace 叠加。
class MpvVideoEngine {
public:
    MpvVideoEngine(HWND notifyWindow, UINT frameMessage, UINT eventMessage);
    ~MpvVideoEngine();

    MpvVideoEngine(const MpvVideoEngine&) = delete;
    MpvVideoEngine& operator=(const MpvVideoEngine&) = delete;

    bool Initialize(ID3D11Device* device, std::wstring& error);
    // 预载引擎拆分初始化：核心可在后台线程创建，渲染上下文必须回到渲染线程创建。
    bool InitializeCore(std::wstring& error);
    bool AttachRenderContext(ID3D11Device* device, std::wstring& error);
    // 异步受理加载命令；运行期加载失败仍由 END_FILE 事件回投。
    bool Open(const std::wstring& path, VideoRequestId requestId, std::wstring& error,
              bool startPaused = false);
    // 预载核心晋升为当前请求后，更新帧、加载与事件回投的请求标识。
    // 在途的旧标识通知会被门禁丢弃，这里把挂起帧转投到新标识；
    // 同时同步 startup/ended 事件归属，避免播放结束被当作迟到事件丢弃。
    void RetagRequest(VideoRequestId requestId);
    // 异步停止；界面状态立即失效，播放核心在后台完成卸载。
    void Stop();
    // 在渲染所有权线程上摘除渲染上下文；之后对象可移交后台线程销毁。
    void DetachRenderContext();
    bool IsFaulted() const { return faulted_.load(); }
    // 释放屏障超时后由 UI 侧标记故障；下一次打开会走后台拆除重建。
    void MarkFaulted();
    // 由容器 coded size 与 rotate 推导显示尺寸；未知时返回 false。
    bool GetDisplaySize(int& width, int& height) const;

    void RenderFrame(ID3D11Texture2D* texture, bool force);
    void ReportSwap();
    void ConsumeFrameNotification();
    bool IsActive() const { return active_; }
    // 新文件是否已进入 START_FILE；未启动前禁止触碰渲染上下文。
    bool FileStarted() const { return fileStarted_.load(std::memory_order_relaxed); }
    bool IsEofReached() const;
    bool HasRenderedFrame() const { return renderedFrame_; }
    bool ConsumeLoadError(std::wstring& error);

    void SetPaused(bool paused);
    void SeekRelative(double seconds);
    void SeekAbsolute(double seconds, bool exact);
    void ChangeVolume(double delta);
    void ToggleMute();
    void SetVolume(double volume);
    double Volume() const;
    bool Muted() const;
    void SetMuted(bool muted);
    void SetSpeed(double speed);
    double Speed() const;

    double PositionSeconds() const;
    double DurationSeconds() const;
    std::wstring StatusText() const;
    static std::wstring FormatSecondsText(double seconds);
    static std::wstring FormatTimeText(double position, double duration);
    const std::wstring& LastError() const { return lastError_; }

private:
    static void RenderUpdateCallback(void* context);
    void EventLoop(std::stop_token stopToken);
    void PostEvent(int eventId, VideoRequestId requestId, uint64_t releaseToken = 0,
                   int errorCode = 0) const;
    // 控制命令直接下发，不进入等待队列；只有 seek 保留单飞合并。
    void SendCommand(std::vector<std::string> args);
    void SendLoadCommands(const std::string& path, VideoRequestId requestId, bool startPaused);
    void DispatchSeekLocked();
    void ClearSeekStateLocked();
    void HandleCommandReply(uint64_t replyUserdata, int errorCode);
    void HandlePropertyChange(const mpv_event_property& property);
    void CheckCommandTimeout();

    HWND notifyWindow_ = nullptr;
    UINT frameMessage_ = 0;
    UINT eventMessage_ = 0;

    MpvApi api_;
    mpv_handle* mpv_ = nullptr;
    mpv_render_context* renderContext_ = nullptr;
    // 渲染上下文创建线程；D3D 渲染接口只允许在该线程使用与释放。
    DWORD renderThreadId_ = 0;
    std::jthread eventThread_;

    std::atomic<bool> framePending_{false};
    std::atomic<bool> active_{false};
    std::atomic<bool> ended_{false};
    std::atomic<bool> eofNotified_{false};
    std::atomic<bool> eofReached_{false};
    // 新文件开始加载前不接受渲染帧，避免把上一段视频的迟到帧误判为当前首帧。
    std::atomic<bool> fileStarted_{false};
    std::atomic<bool> renderedFrame_{false};
    std::atomic<int64_t> currentEntryId_{-1};
    std::atomic<bool> loadFailed_{false};
    std::atomic<int> loadErrorCode_{0};
    std::atomic<bool> faulted_{false};
    std::atomic<VideoRequestId> requestId_{kInvalidVideoRequestId};

    // 属性观察缓存：事件线程写入，UI 线程只读，避免同步 get_property 阻塞。
    std::atomic<double> position_{0.0};
    std::atomic<double> duration_{0.0};
    std::atomic<double> volume_{100.0};
    std::atomic<bool> muted_{false};
    std::atomic<double> speed_{1.0};
    std::atomic<int> videoWidth_{0};
    std::atomic<int> videoHeight_{0};
    std::atomic<int> videoRotation_{0};

    std::atomic<uint64_t> nextCommandId_{1};
    // seek 单飞：在途期间只保留最新目标，完成后只补发最后一帧请求。
    std::mutex seekMutex_;
    bool seekInFlight_ = false;
    bool seekPending_ = false;
    uint64_t seekCommandId_ = 0;
    uint64_t seekDeadlineMs_ = 0;
    double pendingSeekTarget_ = 0.0;
    bool pendingSeekExact_ = false;
    // 加载看门狗：只有加载超时视为核心故障；seek 超时只丢弃当前命令。
    std::atomic<uint64_t> loadDeadlineMs_{0};
    std::atomic<VideoRequestId> loadWatchdogRequestId_{kInvalidVideoRequestId};

    // 加载状态机：同一时刻最多只发起一个加载，START_FILE 归属唯一，避免快速切换误配事件。
    std::mutex loadMutex_;
    std::string desiredPath_;
    std::string issuedPath_;
    std::string startedPath_;
    VideoRequestId desiredRequestId_ = kInvalidVideoRequestId;
    VideoRequestId issuedRequestId_ = kInvalidVideoRequestId;
    VideoRequestId startedRequestId_ = kInvalidVideoRequestId;
    bool desiredStartPaused_ = false;
    bool issuedStartPaused_ = false;
    bool loadAwaitingStart_ = false;
    bool loadCancelled_ = false;
    std::wstring lastError_;
};

}  // namespace mediapeek
