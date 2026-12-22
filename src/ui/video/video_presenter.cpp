#include "ui/video/video_presenter.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/diagnostics/video_switch_trace.h"
#include "presentation/design/video_edit_layout.h"

namespace mediapeek {

namespace {

// 未决定位超时上限：超过后放弃乐观目标并回滚到引擎回读位置。
constexpr double kVideoSeekSettleTimeoutMs = 2000.0;

// 纯拆除任务：引擎的渲染上下文已在 UI 线程摘除，这里只做 mpv 核心销毁。
class RetireEngineJob final : public VideoEngineBackgroundJob {
public:
    RetireEngineJob(HWND window, std::unique_ptr<MpvVideoEngine> engine, uint64_t notifyToken)
        : window_(window), engine_(std::move(engine)), notifyToken_(notifyToken) {}

    void Run() override {
        engine_.reset();
        if (notifyToken_ != 0) {
            PostMessageW(window_, WM_APP_VIDEO_ENGINE_RETIRED,
                         static_cast<WPARAM>(notifyToken_), 0);
        }
    }

private:
    HWND window_ = nullptr;
    std::unique_ptr<MpvVideoEngine> engine_;
    uint64_t notifyToken_ = 0;
};

// 预载核心初始化：只创建 mpv 核心，渲染上下文由 UI 线程在结果回投后创建。
class PreloadInitJob final : public VideoEngineBackgroundJob {
public:
    PreloadInitJob(HWND window, uint64_t token, int slot, std::wstring path,
                   VideoRequestId requestId, std::unique_ptr<MpvVideoEngine> engine)
        : window_(window),
          token_(token),
          slot_(slot),
          path_(std::move(path)),
          requestId_(requestId),
          engine_(std::move(engine)) {}

    void Run() override {
        std::wstring error;
        const bool ok = engine_->InitializeCore(error);
        auto* result = new PreloadEngineReady();
        result->token = token_;
        result->slot = slot_;
        result->path = path_;
        result->requestId = requestId_;
        result->error = ok ? std::wstring() : error;
        if (ok) {
            result->engine = std::move(engine_);
        }
        if (PostMessageW(window_, WM_APP_VIDEO_PRELOAD_READY, 0,
                         reinterpret_cast<LPARAM>(result)) == FALSE) {
            delete result;
        }
    }

private:
    HWND window_ = nullptr;
    uint64_t token_ = 0;
    int slot_ = -1;
    std::wstring path_;
    VideoRequestId requestId_ = kInvalidVideoRequestId;
    std::unique_ptr<MpvVideoEngine> engine_;
};

}  // namespace

VideoPresenter::VideoPresenter(HWND notifyWindow, D3DContext& renderer,
                               StatusCallback statusCallback, RenderCallback renderCallback)
    : notifyWindow_(notifyWindow),
      renderer_(renderer),
      statusCallback_(std::move(statusCallback)),
      renderCallback_(std::move(renderCallback)) {
    uiThreadId_ = GetCurrentThreadId();
    backgroundWorker_ = std::jthread([this](std::stop_token stopToken) {
        for (;;) {
            std::unique_ptr<VideoEngineBackgroundJob> job;
            {
                std::unique_lock lock(backgroundMutex_);
                backgroundCv_.wait(lock, stopToken, [this] {
                    return backgroundStopping_ || !backgroundJobs_.empty();
                });
                if (backgroundJobs_.empty()) {
                    return;
                }
                job = std::move(backgroundJobs_.front());
                backgroundJobs_.pop_front();
            }
            job->Run();
        }
    });
}

VideoPresenter::~VideoPresenter() {
    ++nextPreloadToken_;
    // 先停止后台队列并等待执行中的任务结束，再于本线程（渲染所有权线程）释放剩余引擎。
    StopBackgroundWorker();
    if (engine_) {
        engine_->Stop();
    }
    for (StandbySlot& slot : slots_) {
        if (slot.engine) {
            slot.engine->Stop();
        }
    }
}

void VideoPresenter::EnqueueBackgroundJob(std::unique_ptr<VideoEngineBackgroundJob> job) {
    if (!job) {
        return;
    }
    bool rejected = false;
    {
        std::lock_guard lock(backgroundMutex_);
        if (backgroundStopping_) {
            rejected = true;
        } else {
            backgroundJobs_.push_back(std::move(job));
        }
    }
    if (rejected) {
        // 停止阶段不再受理新任务；引擎在入队前已摘除渲染上下文，可安全销毁。
        job.reset();
        return;
    }
    backgroundCv_.notify_one();
}

void VideoPresenter::StopBackgroundWorker() {
    std::deque<std::unique_ptr<VideoEngineBackgroundJob>> pending;
    {
        std::lock_guard lock(backgroundMutex_);
        backgroundStopping_ = true;
        pending.swap(backgroundJobs_);
    }
    backgroundCv_.notify_all();
    if (backgroundWorker_.joinable()) {
        backgroundWorker_.join();
    }
    // 队列中剩余任务捕获的引擎均无有效渲染上下文，可在当前线程安全销毁。
    pending.clear();
}

void VideoPresenter::RetireEngine(std::unique_ptr<MpvVideoEngine> engine) {
    if (!engine) {
        return;
    }
    assert(uiThreadId_ == 0 || GetCurrentThreadId() == uiThreadId_);
    // 渲染上下文只能在创建它的渲染所有权线程同步释放；先让核心停止播放，
    // 再把已摘除上下文的核心交给后台销毁，降低窗口线程等待核心卸载的概率。
    Stopwatch freeStopwatch;
    engine->Stop();
    engine->DetachRenderContext();
    PerfLogEvent("video_render_context_free_ms", freeStopwatch.ElapsedMs());
    EnqueueBackgroundJob(
        std::make_unique<RetireEngineJob>(notifyWindow_, std::move(engine), 0));
}

bool VideoPresenter::EnsureEngine(std::wstring& error) {
    if (engine_ && engine_->IsFaulted()) {
        // 故障核心已停止接受命令；渲染上下文在本线程摘除，拆除交给后台队列。
        RetireEngine(std::move(engine_));
    }
    if (engine_) {
        return true;
    }
    Stopwatch initStopwatch;
    auto engine = std::make_unique<MpvVideoEngine>(notifyWindow_, WM_APP_VIDEO_FRAME,
                                                   WM_APP_VIDEO_EVENT);
    if (!engine->Initialize(renderer_.device(), error)) {
        return false;
    }
    engine_ = std::move(engine);
    // 引擎重建（如设备丢失）后恢复用户的音量、静音与倍速设置。
    ApplyPlaybackPreferences();
    PerfLogEvent("video_engine_init", initStopwatch.ElapsedMs());
    return true;
}

void VideoPresenter::ApplyPlaybackPreferences() {
    if (!engine_) {
        return;
    }
    engine_->SetVolume(cachedVolume_);
    engine_->SetMuted(cachedMuted_);
    engine_->SetSpeed(cachedSpeed_);
}

bool VideoPresenter::Open(const std::wstring& path, VideoRequestId requestId) {
    if (!frozen_ && TryPromotePreloaded(path, requestId)) {
        if (renderCallback_) {
            renderCallback_();
        }
        return true;
    }
    openStopwatch_.Restart();
    VideoSwitchTrace::Mark("open_issued");
    firstFrameLogged_ = false;
    firstFramePresentedPending_ = false;
    bitmapErrorReported_ = false;
    frozen_ = false;
    cropCanvas_ = false;
    range_ = {};
    pendingResume_ = false;
    cachedPosition_ = 0.0;
    cachedDuration_ = 0.0;
    cachedPaused_ = false;
    playbackGate_.Reset();
    pendingPauseIntentValid_ = false;
    forceFrameAfterSeek_ = false;
    seekFramePending_ = false;
    seekState_.Cancel();
    faulted_ = false;

    // 切换视频时保留上一帧作为占位，等新视频首帧就绪后再交换，避免白屏或黑屏闪烁。
    const bool keepFrame = active_ && bitmap_ != nullptr;
    awaitingFirstFrame_ = keepFrame;
    seeking_ = false;
    if (!keepFrame) {
        bitmap_.reset();
        spareBitmap_.reset();
    }
    currentPath_ = path;
    switchGate_.BeginRequest(requestId, path);
    if (!keepFrame) {
        switchGate_.ClearDisplayed();
    }
    sourceSizeAuthoritative_ = false;
    active_ = true;

    std::wstring error;
    if (!EnsureEngine(error) || !engine_->Open(path, requestId, error)) {
        active_ = false;
        awaitingFirstFrame_ = false;
        firstFramePresentedPending_ = false;
        bitmap_.reset();
        spareBitmap_.reset();
        switchGate_.ClearDisplayed();
        if (statusCallback_) {
            statusCallback_(error.empty() ? L"视频加载失败" : error, true);
        }
        if (renderCallback_) {
            renderCallback_();
        }
        return false;
    }
    if (renderCallback_) {
        renderCallback_();
    }
    return true;
}

void VideoPresenter::PrepareStandbyEngine() {
    if (preloadDisabled_ || preloadInitInFlight_) {
        return;
    }
    for (const RecycledCore& core : recycled_) {
        if (core.engine) {
            return;
        }
    }
    for (const StandbySlot& slot : slots_) {
        if (slot.engine) {
            return;
        }
    }
    if (engine_) {
        return;
    }
    Stopwatch stopwatch;
    auto engine = std::make_unique<MpvVideoEngine>(notifyWindow_, WM_APP_VIDEO_FRAME,
                                                   WM_APP_VIDEO_EVENT);
    std::wstring error;
    if (!engine->Initialize(renderer_.device(), error)) {
        preloadDisabled_ = true;
        PerfLogEvent("standby_engine_init_failed", stopwatch.ElapsedMs());
        return;
    }
    ParkEngine(std::move(engine));
    PerfLogEvent("standby_engine_init", stopwatch.ElapsedMs());
}

void VideoPresenter::SetPreloadTargets(const std::wstring& previousPath,
                                       VideoRequestId previousRequestId,
                                       const std::wstring& nextPath,
                                       VideoRequestId nextRequestId) {
    const auto makeTarget = [](const std::wstring& path, VideoRequestId requestId) {
        PreloadTarget target;
        if (!path.empty() && requestId != kInvalidVideoRequestId) {
            target.path = path;
            target.requestId = requestId;
        }
        return target;
    };
    const PreloadTarget previous = makeTarget(previousPath, previousRequestId);
    const PreloadTarget next = makeTarget(nextPath, nextRequestId);
    // 目标未变化时不重复进入槽位治理，避免目录事件或导航刷新放大预载抖动。
    if (previous.path == targets_[kSlotPrevious].path &&
        previous.requestId == targets_[kSlotPrevious].requestId &&
        next.path == targets_[kSlotNext].path &&
        next.requestId == targets_[kSlotNext].requestId) {
        return;
    }
    targets_[kSlotPrevious] = previous;
    targets_[kSlotNext] = next;
    ApplyPreloadTargets();
}

void VideoPresenter::ApplyPreloadTargets() {
    // 切换尚未落定首帧时先记录目标，等 switchGate 解除后再一次性启动相邻预载，
    // 避免加载重配期间在 UI 线程反复创建/回收预载核心。
    if (preloadDisabled_ || frozen_ || !active_ || switchGate_.Switching()) {
        return;
    }
    for (size_t index = 0; index < kSlotCount; ++index) {
        StandbySlot& slot = slots_[index];
        const PreloadTarget target = targets_[index];
        if (target.path.empty() || target.path == currentPath_ ||
            target.path == failedPreloadPath_) {
            ResetSlot(index);
            continue;
        }
        if (slot.ready && slot.path == target.path) {
            if (slot.requestId != target.requestId) {
                slot.requestId = target.requestId;
                if (slot.engine) {
                    slot.engine->RetagRequest(target.requestId);
                }
            }
            continue;
        }
        if (slot.loading && slot.loadingPath == target.path) {
            if (slot.requestId != target.requestId) {
                slot.requestId = target.requestId;
                if (slot.engine) {
                    slot.engine->RetagRequest(target.requestId);
                }
            }
            continue;
        }
        if (slot.engine) {
            StartSlotLoad(index);
            continue;
        }
        auto engine = TakeIdleEngine();
        if (!engine) {
            BeginSlotInit(index);
            continue;
        }
        slot.engine = std::move(engine);
        if (!slot.bitmap) {
            slot.bitmap = TakeIdleBitmap();
        }
        StartSlotLoad(index);
    }
}

void VideoPresenter::StartSlotLoad(size_t index) {
    StandbySlot& slot = slots_[index];
    const PreloadTarget target = targets_[index];
    if (!slot.engine || target.path.empty()) {
        return;
    }
    // 复用核心时先停止上一段内容；stop 与 loadfile 按提交顺序由 mpv 执行。
    slot.engine->Stop();
    slot.path.clear();
    slot.loadingPath = target.path;
    slot.requestId = target.requestId;
    slot.ready = false;
    slot.frameRendered = false;
    slot.loading = true;
    std::wstring error;
    if (!slot.engine->Open(target.path, target.requestId, error, true)) {
        failedPreloadPath_ = target.path;
        ResetSlot(index);
    }
}

void VideoPresenter::BeginSlotInit(size_t index) {
    if (preloadInitInFlight_) {
        return;
    }
    const PreloadTarget target = targets_[index];
    if (target.path.empty()) {
        return;
    }
    StandbySlot& slot = slots_[index];
    preloadInitInFlight_ = true;
    slot.initInFlight = true;
    slot.loading = true;
    slot.loadingPath = target.path;
    slot.requestId = target.requestId;
    slot.ready = false;
    slot.frameRendered = false;
    const uint64_t token = ++nextPreloadToken_;
    slot.initToken = token;
    PerfLogEvent("preload_init_start", 1.0);
    auto engine = std::make_unique<MpvVideoEngine>(notifyWindow_, WM_APP_VIDEO_FRAME,
                                                   WM_APP_VIDEO_EVENT);
    EnqueueBackgroundJob(std::make_unique<PreloadInitJob>(
        notifyWindow_, token, static_cast<int>(index), target.path, target.requestId,
        std::move(engine)));
}

void VideoPresenter::ResetSlot(size_t index) {
    StandbySlot& slot = slots_[index];
    if (slot.engine) {
        slot.engine->Stop();
        ParkEngine(std::move(slot.engine));
    }
    ParkBitmap(std::move(slot.bitmap));
    slot = StandbySlot{};
}

void VideoPresenter::ResetPreloadState() {
    for (size_t index = 0; index < kSlotCount; ++index) {
        ResetSlot(index);
        targets_[index] = PreloadTarget{};
    }
    ++nextPreloadToken_;
    preloadInitInFlight_ = false;
}

void VideoPresenter::OnPreloadCoreReady(PreloadEngineReady* result) {
    std::unique_ptr<PreloadEngineReady> holder(result);
    if (!holder) {
        return;
    }
    preloadInitInFlight_ = false;
    const int index = holder->slot;
    const bool valid = index >= 0 && static_cast<size_t>(index) < kSlotCount &&
                       slots_[index].initInFlight && slots_[index].initToken == holder->token;
    if (!valid) {
        if (holder->engine) {
            RetireEngine(std::move(holder->engine));
        }
        ApplyPreloadTargets();
        return;
    }
    StandbySlot& slot = slots_[index];
    slot.initInFlight = false;
    if (!holder->engine || !holder->error.empty()) {
        preloadDisabled_ = true;
        failedPreloadPath_ = holder->path;
        ResetSlot(static_cast<size_t>(index));
        PerfLogEvent("preload_init_failed", 1.0);
        return;
    }
    std::wstring error;
    if (!holder->engine->AttachRenderContext(renderer_.device(), error)) {
        preloadDisabled_ = true;
        RetireEngine(std::move(holder->engine));
        ResetSlot(static_cast<size_t>(index));
        return;
    }
    slot.engine = std::move(holder->engine);
    slot.bitmap = TakeIdleBitmap();
    // 初始化期间标记的 loading 只代表“等待核心”，核心就绪后必须真正下发加载。
    slot.loading = false;
    slot.loadingPath.clear();
    slot.requestId = kInvalidVideoRequestId;
    slot.ready = false;
    slot.frameRendered = false;
    ApplyPreloadTargets();
    PerfLogEvent("preload_core_ready", 1.0);
}

void VideoPresenter::ParkEngine(std::unique_ptr<MpvVideoEngine> engine) {
    if (!engine) {
        return;
    }
    if (engine->IsFaulted()) {
        // 故障核心不再复用，否则后续每次装载都会失败。
        RetireEngine(std::move(engine));
        return;
    }
    for (RecycledCore& core : recycled_) {
        if (!core.engine) {
            core.engine = std::move(engine);
            return;
        }
    }
    RetireEngine(std::move(engine));
}

void VideoPresenter::ParkBitmap(std::unique_ptr<ImageBitmap> bitmap) {
    if (!bitmap) {
        return;
    }
    for (RecycledCore& core : recycled_) {
        if (!core.bitmap) {
            core.bitmap = std::move(bitmap);
            return;
        }
    }
    bitmap.reset();
}

std::unique_ptr<MpvVideoEngine> VideoPresenter::TakeIdleEngine() {
    for (RecycledCore& core : recycled_) {
        if (core.engine) {
            return std::move(core.engine);
        }
    }
    return nullptr;
}

std::unique_ptr<ImageBitmap> VideoPresenter::TakeIdleBitmap() {
    for (RecycledCore& core : recycled_) {
        if (core.bitmap) {
            return std::move(core.bitmap);
        }
    }
    return nullptr;
}

void VideoPresenter::TrimIdleEngines(size_t keep) {
    size_t kept = 0;
    for (RecycledCore& core : recycled_) {
        if (!core.engine) {
            continue;
        }
        if (kept < keep) {
            ++kept;
            continue;
        }
        auto engine = std::move(core.engine);
        RetireEngine(std::move(engine));
    }
}

void VideoPresenter::OnStandbyFrameMessage(size_t index) {
    StandbySlot& slot = slots_[index];
    if (!slot.engine) {
        return;
    }
    if (!slot.loading || slot.ready) {
        slot.engine->ConsumeFrameNotification();
        return;
    }
    if (lastFrameWidth_ == 0 || lastFrameHeight_ == 0) {
        // 尺寸由活动视频的首个 PrepareFrame 提供；此时不消费通知，补渲染时再取帧。
        slot.frameRetry = true;
        return;
    }
    // 输入与可见首帧永远优先于后台预载的首帧渲染；有输入排队或目标仍在切换时延后。
    if (Switching() || (GetQueueStatus(QS_INPUT) & QS_INPUT) != 0) {
        slot.frameRetry = true;
        return;
    }
    slot.engine->ConsumeFrameNotification();
    if (!slot.bitmap || slot.bitmap->width != lastFrameWidth_ ||
        slot.bitmap->height != lastFrameHeight_) {
        std::wstring error;
        slot.bitmap = renderer_.CreateRenderTargetBitmap(lastFrameWidth_, lastFrameHeight_,
                                                         error);
        if (!slot.bitmap) {
            failedPreloadPath_ = slot.loadingPath;
            ResetSlot(index);
            return;
        }
    }
    if (slot.engine->RenderFrame(slot.bitmap->texture.Get(), !slot.frameRendered)) {
        slot.frameRendered = true;
        slot.ready = true;
        slot.loading = false;
        slot.path = slot.loadingPath;
        slot.loadingPath.clear();
        PerfLogEvent("preload_frame_ready", 1.0);
    }
}

void VideoPresenter::PullPendingStandbyFrames() {
    if (frozen_ || preloadDisabled_) {
        return;
    }
    for (size_t index = 0; index < kSlotCount; ++index) {
        StandbySlot& slot = slots_[index];
        if (!slot.frameRetry || !slot.engine) {
            continue;
        }
        slot.frameRetry = false;
        OnStandbyFrameMessage(index);
    }
}

void VideoPresenter::OnStandbyEventMessage(size_t index, const VideoEngineEvent& event) {
    StandbySlot& slot = slots_[index];
    if (event.requestId != slot.requestId) {
        return;
    }
    if (event.eventId == kVideoLoadErrorEvent || event.eventId == kVideoCommandTimeoutEvent) {
        PerfLogEvent("preload_load_error", 1.0);
        failedPreloadPath_ = slot.loadingPath.empty() ? slot.path : slot.loadingPath;
        ResetSlot(index);
    }
}

bool VideoPresenter::TryPromotePreloaded(const std::wstring& path, VideoRequestId requestId) {
    if (frozen_) {
        return false;
    }
    int readyIndex = -1;
    int loadingIndex = -1;
    for (size_t index = 0; index < kSlotCount; ++index) {
        const StandbySlot& slot = slots_[index];
        if (!slot.engine || slot.engine->IsFaulted()) {
            continue;
        }
        if (slot.ready && slot.path == path && slot.bitmap) {
            readyIndex = static_cast<int>(index);
            break;
        }
        if (slot.loading && slot.loadingPath == path) {
            loadingIndex = static_cast<int>(index);
        }
    }
    if (readyIndex >= 0) {
        return PromoteSlot(static_cast<size_t>(readyIndex), path, requestId, true);
    }
    if (loadingIndex >= 0) {
        // 预载尚未出首帧时直接接管该核心，避免为同一文件再建一个播放核心。
        return PromoteSlot(static_cast<size_t>(loadingIndex), path, requestId, false);
    }
    return false;
}

bool VideoPresenter::PromoteSlot(size_t index, const std::wstring& path,
                                 VideoRequestId requestId, bool frameReady) {
    StandbySlot& slot = slots_[index];
    if (!slot.engine) {
        return false;
    }
    std::unique_ptr<MpvVideoEngine> previousEngine = std::move(engine_);
    std::unique_ptr<ImageBitmap> incomingBitmap = std::move(slot.bitmap);
    engine_ = std::move(slot.engine);
    slot = StandbySlot{};

    if (previousEngine) {
        // 旧 active 停止后回收到池中，供下一次方向性预载复用；
        // 全程不销毁 render context，避免切换卡顿。
        previousEngine->Stop();
        ParkEngine(std::move(previousEngine));
    }
    if (frameReady) {
        ParkBitmap(std::move(bitmap_));
        bitmap_ = std::move(incomingBitmap);
        spareBitmap_.reset();
    } else {
        // 保留旧 active 的最后一帧作为占位，等新视频首帧就绪后一次性交换。
        ParkBitmap(std::move(incomingBitmap));
        spareBitmap_.reset();
    }
    for (size_t other = 0; other < kSlotCount; ++other) {
        if (other == index) {
            continue;
        }
        if (slots_[other].engine) {
            slots_[other].engine->Stop();
            ParkEngine(std::move(slots_[other].engine));
        }
        ParkBitmap(std::move(slots_[other].bitmap));
        slots_[other] = StandbySlot{};
    }

    currentPath_ = path;
    openStopwatch_.Restart();
    switchGate_.BeginRequest(requestId, path);
    if (frameReady) {
        switchGate_.MarkFirstFrame();
    }
    firstFrameLogged_ = frameReady;
    firstFramePresentedPending_ = frameReady;
    awaitingFirstFrame_ = !frameReady;
    seeking_ = false;
    frozen_ = false;
    active_ = true;
    sourceSizeAuthoritative_ = false;
    sourceDisplayWidth_ = 0;
    sourceDisplayHeight_ = 0;
    range_ = {};
    pendingResume_ = false;
    cachedPosition_ = 0.0;
    cachedDuration_ = 0.0;
    cachedPaused_ = false;
    playbackGate_.Reset();
    pendingPauseIntentValid_ = false;
    forceFrameAfterSeek_ = false;
    seekFramePending_ = false;
    seekState_.Cancel();
    engine_->RetagRequest(requestId);
    RefreshSourceDisplaySizeFromEngine();
    ApplyPlaybackPreferences();
    engine_->SetPaused(false);
    VideoSwitchTrace::Mark("preload_promoted");
    return true;
}

void VideoPresenter::Stop() {
    // 预载核心停止并回收到池中保留一个 warm 核心，避免下次打开视频重建 render context。
    ResetPreloadState();
    TrimIdleEngines(1);
    // 引擎停止为异步命令，界面侧立即复位，避免等待播放核心。
    if (engine_) {
        engine_->Stop();
    }
    active_ = false;
    seeking_ = false;
    awaitingFirstFrame_ = false;
    frozen_ = false;
    cropCanvas_ = false;
    firstFramePresentedPending_ = false;
    bitmap_.reset();
    spareBitmap_.reset();
    bitmapErrorReported_ = false;
    range_ = {};
    pendingResume_ = false;
    cachedPosition_ = 0.0;
    cachedDuration_ = 0.0;
    cachedPaused_ = true;
    playbackGate_.Reset();
    pendingPauseIntentValid_ = false;
    forceFrameAfterSeek_ = false;
    seekFramePending_ = false;
    seekState_.Cancel();
    sourceDisplayWidth_ = 0;
    sourceDisplayHeight_ = 0;
    currentPath_.clear();
    switchGate_.Reset();
    sourceSizeAuthoritative_ = false;
}

void VideoPresenter::ResetForDeviceLost() {
    ++nextPreloadToken_;
    preloadInitInFlight_ = false;
    for (size_t index = 0; index < kSlotCount; ++index) {
        StandbySlot& slot = slots_[index];
        if (slot.engine) {
            RetireEngine(std::move(slot.engine));
        }
        slot = StandbySlot{};
        targets_[index] = PreloadTarget{};
    }
    for (RecycledCore& core : recycled_) {
        if (core.engine) {
            RetireEngine(std::move(core.engine));
        }
        core.bitmap.reset();
    }
    // 活动核心同样先摘除渲染上下文再退役，确保窗口层随后销毁设备时无后台线程访问 D3D。
    RetireEngine(std::move(engine_));
    bitmap_.reset();
    spareBitmap_.reset();
    switchGate_.ClearDisplayed();
    sourceSizeAuthoritative_ = false;
    active_ = false;
    seeking_ = false;
    awaitingFirstFrame_ = false;
    // 导出冻结状态跨设备丢失保留，由导出完成回调重新打开视频。
    bitmapErrorReported_ = false;
    forceFrameAfterSeek_ = false;
    seekFramePending_ = false;
    seekState_.Cancel();
}

bool VideoPresenter::ReopenAfterDeviceLost(VideoRequestId requestId) {
    if (currentPath_.empty()) {
        return false;
    }
    const std::wstring path = currentPath_;
    return Open(path, requestId);
}

bool VideoPresenter::Switching() const {
    return active_ && switchGate_.Switching();
}

bool VideoPresenter::Paused() const { return cachedPaused_; }

double VideoPresenter::Position() const { return EffectivePosition(); }

double VideoPresenter::Duration() const { return cachedDuration_; }

double VideoPresenter::EffectivePosition() const {
    if (seekState_.pending() && seekFrameStopwatch_.ElapsedMs() <= kVideoSeekSettleTimeoutMs) {
        return seekState_.target();
    }
    if (engine_ != nullptr) {
        return std::max(0.0, engine_->PositionSeconds());
    }
    return cachedPosition_;
}

void VideoPresenter::SyncSeekPosition() {
    if (engine_ == nullptr) {
        seekState_.Cancel();
        forceFrameAfterSeek_ = false;
        seekFramePending_ = false;
        return;
    }
    if (!seekState_.pending()) {
        if (seekFramePending_ && seekFrameStopwatch_.ElapsedMs() > kVideoSeekSettleTimeoutMs) {
            seekFramePending_ = false;
        }
        return;
    }
    const double enginePosition = engine_->PositionSeconds();
    if (seekState_.ObserveEnginePosition(enginePosition)) {
        if (seekFramePending_) {
            PerfRecordSample("seek_input_to_frame_ready_ms", seekFrameStopwatch_.ElapsedMs());
            seekFramePending_ = false;
        }
        return;
    }
    if (seekFrameStopwatch_.ElapsedMs() > kVideoSeekSettleTimeoutMs) {
        // 定位超时未收敛：回滚乐观目标并回到引擎回读位置。
        seekState_.Cancel();
        forceFrameAfterSeek_ = false;
        seekFramePending_ = false;
    }
}

void VideoPresenter::SeekToTarget(double target) {
    if (engine_ == nullptr) {
        return;
    }
    const double normalized = std::isfinite(target) ? std::max(0.0, target) : 0.0;
    forceFrameAfterSeek_ = true;
    seekState_.Begin(normalized);
    seekFramePending_ = true;
    seekFrameStopwatch_ = Stopwatch{};
    engine_->SeekAbsolute(normalized);
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::RefreshPlaybackCache() {
    if (engine_ == nullptr) {
        return;
    }
    cachedPosition_ = engine_->PositionSeconds();
    cachedDuration_ = engine_->DurationSeconds();
    SyncSeekPosition();
    // 播放/暂停状态由界面侧命令与 END_FILE 事件维护，避免异步属性事件回写造成回跳。
}

std::wstring VideoPresenter::StatusText() const {
    return engine_ != nullptr ? engine_->StatusText() : std::wstring();
}

VideoPresenter::PlaybackState VideoPresenter::GetPlaybackState() const {
    PlaybackState state;
    if (engine_ == nullptr) {
        return state;
    }
    state.paused = cachedPaused_;
    if (Switching()) {
        state.position = 0.0;
        state.duration = 0.0;
        state.positionText = MpvVideoEngine::FormatSecondsText(0.0);
        state.durationText.clear();
        return state;
    }
    if (range_.active && range_.out > range_.in) {
        state.duration = range_.out - range_.in;
        if (seeking_) {
            state.position = state.duration * std::clamp(seekPreviewRatio_, 0.0, 1.0);
        } else {
            state.position =
                std::clamp(EffectivePosition() - range_.in, 0.0, state.duration);
        }
    } else {
        state.duration = cachedDuration_;
        if (seeking_) {
            state.position = state.duration * std::clamp(seekPreviewRatio_, 0.0, 1.0);
        } else {
            state.position = EffectivePosition();
        }
    }
    state.positionText = MpvVideoEngine::FormatSecondsText(state.position);
    state.durationText = MpvVideoEngine::FormatSecondsText(state.duration);
    return state;
}

void VideoPresenter::SetSourceDisplaySize(int width, int height) {
    sourceDisplayWidth_ = std::max(0, width);
    sourceDisplayHeight_ = std::max(0, height);
    sourceSizeAuthoritative_ = sourceDisplayWidth_ > 0 && sourceDisplayHeight_ > 0;
}

void VideoPresenter::SourceDisplaySize(int& width, int& height) const {
    width = sourceDisplayWidth_;
    height = sourceDisplayHeight_;
}

void VideoPresenter::RefreshSourceDisplaySizeFromEngine() {
    if (!engine_ || sourceSizeAuthoritative_) {
        return;
    }
    int width = 0;
    int height = 0;
    if (engine_->GetDisplaySize(width, height)) {
        sourceDisplayWidth_ = width;
        sourceDisplayHeight_ = height;
    }
}

D2D1_RECT_F VideoPresenter::ContentRect(float width, float height, float topBar,
                                        float bottomInset) const {
    return ComputeVideoContentRect(width, height, topBar, bottomInset,
                                   sourceDisplayWidth_, sourceDisplayHeight_);
}

void VideoPresenter::PrepareFrame(uint32_t width, uint32_t height, uint32_t topBarHeight,
                                  uint32_t bottomInset) {
    lastFrameWidth_ = width;
    lastFrameHeight_ = height > topBarHeight + bottomInset
                           ? height - topBarHeight - bottomInset
                           : 0;
    // 预载首帧可能早于窗口尺寸就绪到达；尺寸确定后补渲染。
    PullPendingStandbyFrames();
    // 冻结期间保留最后一帧，禁止访问已停止的引擎。
    if (frozen_) {
        return;
    }
    if (!active_ || !engine_ || width == 0 || height <= topBarHeight + bottomInset) {
        return;
    }
    const uint32_t contentHeight = height - topBarHeight - bottomInset;
    // 暂停意图优先于 mpv 命令：立即停止拉取新帧，保留最后一帧纹理。
    // 但窗口尺寸变化时仍需重绘暂停帧，否则会留下旧尺寸纹理或白边。
    const bool needsTextureResize =
        !bitmap_ || bitmap_->width != width || bitmap_->height != contentHeight;
    if (!playbackGate_.ShouldPullFrames(awaitingFirstFrame_) && !forceFrameAfterSeek_ &&
        !needsTextureResize) {
        return;
    }

    if (awaitingFirstFrame_) {
        if (!spareBitmap_ || spareBitmap_->width != width ||
            spareBitmap_->height != contentHeight) {
            std::wstring error;
            spareBitmap_ = renderer_.CreateRenderTargetBitmap(width, contentHeight, error);
            if (!spareBitmap_) {
                if (!bitmapErrorReported_ && statusCallback_) {
                    bitmapErrorReported_ = true;
                    statusCallback_(error, true);
                }
                return;
            }
            bitmapErrorReported_ = false;
        }
        // 新文件尚未 START_FILE 时渲染上下文处于重配态，禁止在 UI 线程触碰。
        const bool newFrame =
            engine_->FileStarted() &&
            engine_->RenderFrame(spareBitmap_->texture.Get(), false);
        if (newFrame) {
            std::swap(bitmap_, spareBitmap_);
            awaitingFirstFrame_ = false;
            forceFrameAfterSeek_ = false;
            switchGate_.MarkFirstFrame();
            ApplyPreloadTargets();
            if (pendingPauseIntentValid_) {
                engine_->SetPaused(pendingPauseIntent_);
                cachedPaused_ = pendingPauseIntent_;
                pendingPauseIntentValid_ = false;
            }
            if (!firstFrameLogged_) {
                firstFrameLogged_ = true;
                firstFramePresentedPending_ = true;
                VideoSwitchTrace::Mark("first_frame_rendered");
                PerfLogEvent("video_first_frame_total", openStopwatch_.ElapsedMs());
            }
        }
        // 活动首帧已就绪、切换门禁已解除：补渲染被输入/切换延后的预载首帧。
        PullPendingStandbyFrames();
        renderer_.ResetContextState();
        return;
    }

    bool newFrame = false;
    if (!bitmap_ || bitmap_->width != width || bitmap_->height != contentHeight) {
        std::wstring error;
        std::unique_ptr<ImageBitmap> bitmap =
            renderer_.CreateRenderTargetBitmap(width, contentHeight, error);
        if (!bitmap) {
            bitmap_.reset();
            if (!bitmapErrorReported_ && statusCallback_) {
                bitmapErrorReported_ = true;
                statusCallback_(error, true);
            }
            return;
        }
        bitmap_ = std::move(bitmap);
        bitmapErrorReported_ = false;
        newFrame = engine_->RenderFrame(bitmap_->texture.Get(), true);
    } else {
        newFrame = engine_->RenderFrame(bitmap_->texture.Get(), false);
    }
    // 定位帧拉取必须等到未决目标收敛且本次确实渲染出新帧，避免暂停态下被旧帧状态提前清除。
    if (newFrame && !seekState_.pending()) {
        forceFrameAfterSeek_ = false;
    }
    if (!firstFrameLogged_ && newFrame) {
        firstFrameLogged_ = true;
        firstFramePresentedPending_ = true;
        switchGate_.MarkFirstFrame();
        ApplyPreloadTargets();
        if (pendingPauseIntentValid_) {
            engine_->SetPaused(pendingPauseIntent_);
            cachedPaused_ = pendingPauseIntent_;
            pendingPauseIntentValid_ = false;
        }
        VideoSwitchTrace::Mark("first_frame_rendered");
        PerfLogEvent("video_first_frame_total", openStopwatch_.ElapsedMs());
    }
    renderer_.ResetContextState();
}

void VideoPresenter::SetCropCanvas(bool whiteCanvas) {
    if (cropCanvas_ == whiteCanvas) {
        return;
    }
    cropCanvas_ = whiteCanvas;
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::Draw(D3DContext& renderer, float topBarHeight, float bottomInset,
                          const VideoCropRect* previewCrop, float canvasProgress) const {
    if (!active_ || !bitmap_) {
        return;
    }
    if (previewCrop == nullptr && cropCanvas_) {
        // 编辑画布：把位图里的视频子矩形映射到编辑内容区，与照片裁剪画布一致。
        // 过渡期间从浏览态的铺满位置连续收敛到编辑位置，黑边同步淡出为白色画布。
        const float bitmapWidth = static_cast<float>(bitmap_->width);
        const float bitmapHeight = static_cast<float>(bitmap_->height);
        const float windowHeight = bitmapHeight + topBarHeight;
        const float progress = std::clamp(canvasProgress, 0.0f, 1.0f);
        const D2D1_RECT_F source = ComputeVideoContentRect(
            bitmapWidth, bitmapHeight, 0.0f, 0.0f, sourceDisplayWidth_, sourceDisplayHeight_);
        const D2D1_RECT_F browseRect = ComputeVideoContentRect(
            bitmapWidth, windowHeight, topBarHeight, 0.0f, sourceDisplayWidth_,
            sourceDisplayHeight_);
        const D2D1_RECT_F editRect =
            ComputeVideoContentRect(bitmapWidth, windowHeight, topBarHeight, bottomInset,
                                    sourceDisplayWidth_, sourceDisplayHeight_);
        const bool valid = source.right > source.left && source.bottom > source.top &&
                           browseRect.right > browseRect.left &&
                           browseRect.bottom > browseRect.top && editRect.right > editRect.left &&
                           editRect.bottom > editRect.top;
        if (valid) {
            if (progress < 1.0f) {
                renderer.FillRect(D2D1::RectF(0.0f, topBarHeight, bitmapWidth, windowHeight),
                                  0x000000, 1.0f - progress);
            }
            const D2D1_RECT_F destination =
                D2D1::RectF(browseRect.left + (editRect.left - browseRect.left) * progress,
                            browseRect.top + (editRect.top - browseRect.top) * progress,
                            browseRect.right + (editRect.right - browseRect.right) * progress,
                            browseRect.bottom + (editRect.bottom - browseRect.bottom) * progress);
            renderer.DrawImageRegion(*bitmap_, destination, source,
                                     D2D1_INTERPOLATION_MODE_LINEAR);
            return;
        }
        // 显示尺寸未知时退回整幅绘制，避免编辑态出现空白帧。
        renderer.DrawImage(*bitmap_, D2D1::Matrix3x2F::Translation(0.0f, topBarHeight));
        return;
    }
    if (previewCrop == nullptr) {
        renderer.DrawImage(*bitmap_, D2D1::Matrix3x2F::Translation(0.0f, topBarHeight));
        return;
    }
    const float bitmapWidth = static_cast<float>(bitmap_->width);
    const float bitmapHeight = static_cast<float>(bitmap_->height);
    const D2D1_RECT_F video = ContentRect(bitmapWidth, bitmapHeight + topBarHeight + bottomInset,
                                          topBarHeight, bottomInset);
    if (video.right <= video.left || video.bottom <= video.top) {
        renderer.DrawImage(*bitmap_, D2D1::Matrix3x2F::Translation(0.0f, topBarHeight));
        return;
    }
    const float left = std::clamp(previewCrop->left, 0.0f, 1.0f);
    const float top = std::clamp(previewCrop->top, 0.0f, 1.0f);
    const float right = std::clamp(previewCrop->right, left + 0.0001f, 1.0f);
    const float bottom = std::clamp(previewCrop->bottom, top + 0.0001f, 1.0f);
    const float videoWidth = video.right - video.left;
    const float videoHeight = video.bottom - video.top;
    const D2D1_RECT_F source =
        D2D1::RectF(video.left + left * videoWidth,
                    video.top - topBarHeight + top * videoHeight,
                    video.left + right * videoWidth,
                    video.top - topBarHeight + bottom * videoHeight);
    const float cropWidth = source.right - source.left;
    const float cropHeight = source.bottom - source.top;
    const float scale =
        std::min(bitmapWidth / cropWidth, bitmapHeight / cropHeight);
    const float destinationWidth = cropWidth * scale;
    const float destinationHeight = cropHeight * scale;
    const D2D1_RECT_F destination =
        D2D1::RectF((bitmapWidth - destinationWidth) * 0.5f,
                    topBarHeight + (bitmapHeight - destinationHeight) * 0.5f,
                    (bitmapWidth + destinationWidth) * 0.5f,
                    topBarHeight + (bitmapHeight + destinationHeight) * 0.5f);
    renderer.DrawImageRegion(*bitmap_, destination, source,
                             D2D1_INTERPOLATION_MODE_LINEAR);
}

void VideoPresenter::ReportSwap() {
    if (engine_) {
        engine_->ReportSwap();
    }
    if (firstFramePresentedPending_) {
        firstFramePresentedPending_ = false;
        VideoSwitchTrace::Mark("first_frame_presented");
    }
}

void VideoPresenter::OnFrameMessage(VideoRequestId requestId) {
    if (requestId != kInvalidVideoRequestId && !switchGate_.Accepts(requestId)) {
        for (size_t index = 0; index < kSlotCount; ++index) {
            if (slots_[index].requestId == requestId) {
                OnStandbyFrameMessage(index);
                return;
            }
        }
    }
    if (!switchGate_.Accepts(requestId)) {
        return;
    }
    if (engine_ && !playbackGate_.ShouldPullFrames(awaitingFirstFrame_) && !forceFrameAfterSeek_) {
        engine_->ConsumeFrameNotification();
        return;
    }
    if (frozen_) {
        if (renderCallback_) {
            renderCallback_();
        }
        return;
    }
    if (engine_) {
        engine_->ConsumeFrameNotification();
        // 旋转属性可能晚于 width/height 到达；探针接管前持续校正。
        RefreshSourceDisplaySizeFromEngine();
        RefreshPlaybackCache();
        if (range_.active && range_.out > range_.in) {
            const double position = cachedPosition_;
            if (position >= range_.out - 0.001 && !cachedPaused_) {
                engine_->SetPaused(true);
                playbackGate_.SetIntentPaused(true);
                cachedPaused_ = true;
                SeekToTarget(range_.out);
            }
        }
    }
    if (frameCallback_) {
        // 目标时刻交给交换链 waitable 与 DWM 合成节拍；不在 UI 线程额外阻塞。
        frameCallback_(0);
    } else if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::OnEventMessage(const VideoEngineEvent& event) {
    if (event.requestId != kInvalidVideoRequestId && !switchGate_.Accepts(event.requestId)) {
        for (size_t index = 0; index < kSlotCount; ++index) {
            if (slots_[index].requestId == event.requestId) {
                OnStandbyEventMessage(index, event);
                return;
            }
        }
    }
    if (!switchGate_.Accepts(event.requestId)) {
        return;
    }
    if (frozen_) {
        if (renderCallback_) {
            renderCallback_();
        }
        return;
    }
    if (engine_ == nullptr) {
        if (renderCallback_) {
            renderCallback_();
        }
        return;
    }
    const int eventId = event.eventId;
    if (eventId == kVideoSeekFailedEvent) {
        // 定位被播放核心拒绝或超时：回滚乐观目标，界面时间回到引擎回读位置。
        seekState_.Cancel();
        forceFrameAfterSeek_ = false;
        seekFramePending_ = false;
        RefreshPlaybackCache();
        if (renderCallback_) {
            renderCallback_();
        }
        return;
    }
    if (eventId == kVideoCommandTimeoutEvent) {
        active_ = false;
        faulted_ = true;
        awaitingFirstFrame_ = false;
        cachedPaused_ = true;
        playbackGate_.SetIntentPaused(true);
        seekState_.Cancel();
        forceFrameAfterSeek_ = false;
        seekFramePending_ = false;
        FinishResume(false);
        bitmap_.reset();
        spareBitmap_.reset();
        switchGate_.ClearDisplayed();
        if (statusCallback_) {
            statusCallback_(L"视频播放核心无响应，已停止当前播放", true);
        }
        if (renderCallback_) {
            renderCallback_();
        }
        return;
    }
    if (eventId == kVideoLoadErrorEvent) {
        std::wstring error;
        if (engine_->ConsumeLoadError(error)) {
            active_ = false;
            awaitingFirstFrame_ = false;
            frozen_ = false;
            pendingResume_ = false;
            cachedPaused_ = true;
            playbackGate_.SetIntentPaused(true);
            cachedPosition_ = 0.0;
            seekState_.Cancel();
            forceFrameAfterSeek_ = false;
            seekFramePending_ = false;
            FinishResume(false);
            bitmap_.reset();
            spareBitmap_.reset();
            switchGate_.ClearDisplayed();
            if (statusCallback_) {
                statusCallback_(std::move(error), true);
            }
        }
    } else if (eventId == MPV_EVENT_FILE_LOADED) {
        VideoSwitchTrace::Mark("file_loaded");
        RefreshSourceDisplaySizeFromEngine();
        RefreshPlaybackCache();
        cachedVolume_ = engine_->Volume();
        cachedMuted_ = engine_->Muted();
        if (pendingResume_) {
            pendingResume_ = false;
            const double target = std::max(0.0, pendingResumeSeconds_);
            cachedPaused_ = !pendingResumePlaying_;
            if (target > 0.001) {
                engine_->SetPaused(true);
                SeekToTarget(target);
                if (pendingResumePlaying_) {
                    engine_->SetPaused(false);
                }
            } else if (!pendingResumePlaying_) {
                // 0 秒暂停恢复：先让核芯出首帧，首帧就绪后再落暂停意图。
                pendingPauseIntentValid_ = true;
                pendingPauseIntent_ = true;
            }
        }
        FinishResume(true);
    } else if (eventId == MPV_EVENT_PLAYBACK_RESTART) {
        // 定位完成信号：同步引擎已确认位置，新帧随后或已由帧消息拉取。
        RefreshSourceDisplaySizeFromEngine();
        RefreshPlaybackCache();
    } else if (eventId == MPV_EVENT_END_FILE) {
        if (repeat_ && active_ && !frozen_) {
            SeekToTarget(0.0);
            engine_->SetPaused(false);
            cachedPaused_ = false;
            if (renderCallback_) {
                renderCallback_();
            }
            return;
        }
        seekState_.Cancel();
        forceFrameAfterSeek_ = false;
        seekFramePending_ = false;
        RefreshPlaybackCache();
        cachedPaused_ = true;
        playbackGate_.SetIntentPaused(true);
        if (statusCallback_) {
            statusCallback_(L"播放结束", false);
        }
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::TogglePause() {
    if (engine_ == nullptr || !active_ || frozen_) {
        return;
    }
    if (range_.active && range_.out > range_.in && cachedPaused_) {
        const double position = EffectivePosition();
        if (position >= range_.out - 0.001 || position < range_.in - 0.001) {
            SeekToTarget(range_.in);
        }
    }
    if (engine_->IsEofReached()) {
        // 先解除暂停，再定位到开头。
        SetPaused(false);
        SeekToTarget(0.0);
        return;
    }
    SetPaused(!cachedPaused_);
}

void VideoPresenter::SetPaused(bool paused) {
    if (engine_ && active_ && !frozen_) {
        playbackGate_.SetIntentPaused(paused);
        cachedPaused_ = paused;
        PerfLogInteger("video_pause_request", paused ? 1 : 0);
        if (Switching()) {
            pendingPauseIntentValid_ = true;
            pendingPauseIntent_ = paused;
            if (renderCallback_) {
                renderCallback_();
            }
            return;
        }
        engine_->SetPaused(paused);
        if (renderCallback_) {
            renderCallback_();
        }
    }
}

void VideoPresenter::SeekTo(double seconds) {
    if (engine_ && active_ && !frozen_ && !Switching()) {
        const double duration = engine_->DurationSeconds();
        double target = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
        if (std::isfinite(duration) && duration > 0.0) {
            target = std::min(target, duration);
        }
        SeekToTarget(target);
    }
}

void VideoPresenter::SetPlaybackRange(const PlaybackRange& range) {
    range_ = range;
    if (range_.active && range_.out <= range_.in) {
        range_.active = false;
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::ClearPlaybackRange() {
    range_ = {};
    if (renderCallback_) {
        renderCallback_();
    }
}

bool VideoPresenter::RequestFreezeForExport(ReleaseCallback done) {
    if (frozen_) {
        if (done) {
            done(true);
        }
        return true;
    }
    if (!active_ || !bitmap_) {
        return false;
    }
    // 暂停编辑态下 mpv 的 stop 不保证回投 END_FILE，冻结不能依赖该事件。
    // 直接退役整个播放核心，由后台销毁关闭源文件句柄，同时保留最后帧纹理。
    frozen_ = true;
    seeking_ = false;
    const bool accepted = RetireCurrentEngine(
        [this, callback = std::move(done)](bool ok) mutable {
            if (!ok) {
                frozen_ = false;
                active_ = false;
            }
            if (callback) {
                callback(ok);
            }
            if (renderCallback_) {
                renderCallback_();
            }
        });
    if (!accepted) {
        frozen_ = false;
    }
    return accepted;
}

bool VideoPresenter::RetireCurrentEngine(ReleaseCallback done) {
    const uint64_t token = ++nextRetireToken_;
    if (done) {
        retireCallbacks_[token] = std::move(done);
    }
    int pending = 0;
    const auto retire = [this, token, &pending](std::unique_ptr<MpvVideoEngine> engine) {
        if (!engine) {
            return;
        }
        ++pending;
        // 渲染上下文只能在窗口线程同步释放；先停止核心，再把剩余对象交后台拆除。
        // 同步释放是 mpv 的线程亲和性要求，耗时通过 PerfLog 记录以便评估卡顿。
        Stopwatch freeStopwatch;
        engine->Stop();
        engine->DetachRenderContext();
        PerfLogEvent("video_render_context_free_ms", freeStopwatch.ElapsedMs());
        EnqueueBackgroundJob(
            std::make_unique<RetireEngineJob>(notifyWindow_, std::move(engine), token));
    };
    retire(std::move(engine_));
    const std::wstring deletedPath = currentPath_;
    for (size_t index = 0; index < kSlotCount; ++index) {
        StandbySlot& slot = slots_[index];
        if (!slot.engine || deletedPath.empty()) {
            continue;
        }
        const bool samePath =
            _wcsicmp(slot.path.c_str(), deletedPath.c_str()) == 0 ||
            _wcsicmp(slot.loadingPath.c_str(), deletedPath.c_str()) == 0;
        if (!samePath) {
            continue;
        }
        // 池内核心同样持有待删除文件：一并驱逐，确保删除前句柄全部关闭。
        retire(std::move(slot.engine));
        ParkBitmap(std::move(slot.bitmap));
        slot = StandbySlot{};
        targets_[index] = PreloadTarget{};
    }
    if (pending == 0) {
        const auto found = retireCallbacks_.find(token);
        if (found == retireCallbacks_.end()) {
            return true;
        }
        ReleaseCallback callback = std::move(found->second);
        retireCallbacks_.erase(found);
        callback(true);
        return true;
    }
    retirePending_[token] = pending;
    return true;
}

void VideoPresenter::OnEngineRetired(uint64_t token) {
    const auto pending = retirePending_.find(token);
    if (pending == retirePending_.end()) {
        return;
    }
    if (--pending->second > 0) {
        return;
    }
    retirePending_.erase(pending);
    const auto found = retireCallbacks_.find(token);
    if (found == retireCallbacks_.end()) {
        return;
    }
    ReleaseCallback callback = std::move(found->second);
    retireCallbacks_.erase(found);
    callback(true);
}

bool VideoPresenter::RequestResumeAfterExport(bool reopenNewSource, double seconds,
                                              bool resumePlaying, ReleaseCallback done) {
    if (currentPath_.empty()) {
        return false;
    }
    frozen_ = false;
    pendingResume_ = false;
    resumeCallback_ = std::move(done);
    cachedPaused_ = !resumePlaying;
    playbackGate_.SetIntentPaused(!resumePlaying);
    switchGate_.BeginResume(switchGate_.current_request_id(), currentPath_);
    std::wstring error;
    // Open 已异步受理；文件加载完成后由 FILE_LOADED 事件执行挂起的定位与恢复回调。
    if (!EnsureEngine(error) ||
        !engine_->Open(currentPath_, switchGate_.current_request_id(), error)) {
        active_ = false;
        FinishResume(false);
        if (statusCallback_) {
            statusCallback_(error.empty() ? L"视频重新打开失败" : error, true);
        }
        if (renderCallback_) {
            renderCallback_();
        }
        return false;
    }
    active_ = true;
    awaitingFirstFrame_ = bitmap_ != nullptr;
    firstFrameLogged_ = false;
    firstFramePresentedPending_ = false;
    bitmapErrorReported_ = false;
    forceFrameAfterSeek_ = false;
    seekFramePending_ = false;
    seekState_.Cancel();
    pendingPauseIntentValid_ = false;
    // 文件尚未加载完成时 seek 可能被忽略；挂起到 FILE_LOADED 后再定位。
    // 此处不能提前暂停：0 秒 seek 对尚未出帧的暂停核心是空操作，会导致恢复后永久白屏。
    pendingResume_ = true;
    pendingResumeSeconds_ = reopenNewSource ? 0.0 : std::max(0.0, seconds);
    pendingResumePlaying_ = resumePlaying;
    cachedPaused_ = !resumePlaying;
    // 冻结期间目标可能已更新；恢复时重新按目标装载预载核心。
    ApplyPreloadTargets();
    if (renderCallback_) {
        renderCallback_();
    }
    return true;
}

void VideoPresenter::CancelPendingCallbacks() {
    resumeCallback_ = nullptr;
    retireCallbacks_.clear();
    retirePending_.clear();
    // 使在途预载初始化结果失效，避免关闭阶段再触碰已撤销的状态。
    ++nextPreloadToken_;
    preloadInitInFlight_ = false;
    for (size_t index = 0; index < kSlotCount; ++index) {
        slots_[index].initToken = 0;
        slots_[index].initInFlight = false;
        slots_[index].loading = false;
        slots_[index].ready = false;
        targets_[index] = PreloadTarget{};
    }
}

void VideoPresenter::FinishResume(bool ok) {
    if (!resumeCallback_) {
        return;
    }
    ReleaseCallback callback = std::move(resumeCallback_);
    resumeCallback_ = nullptr;
    callback(ok);
}

void VideoPresenter::SeekRelative(double seconds) {
    if (engine_ && active_ && !Switching() && !frozen_) {
        // 连续按键按乐观位置累积，引擎侧只保留最新目标，避免多个 seek 串行排队。
        const double base = EffectivePosition();
        const double duration = engine_->DurationSeconds();
        SeekToTarget(ResolveRelativeSeekTarget(base, duration, seconds));
    }
}

void VideoPresenter::ChangeVolume(double delta) {
    SetVolume(cachedVolume_ + delta);
}

void VideoPresenter::ToggleMute() {
    SetMuted(!cachedMuted_);
}

void VideoPresenter::SetVolume(double volume) {
    cachedVolume_ = std::clamp(volume, 0.0, 100.0);
    if (engine_) {
        engine_->SetVolume(cachedVolume_);
    }
}

void VideoPresenter::SetMuted(bool muted) {
    cachedMuted_ = muted;
    if (engine_) {
        engine_->SetMuted(muted);
    }
}

void VideoPresenter::SetSpeed(double speed) {
    cachedSpeed_ = std::clamp(speed, kVideoSpeedMin, kVideoSpeedMax);
    if (engine_) {
        engine_->SetSpeed(cachedSpeed_);
    }
}

void VideoPresenter::ToggleRepeat() {
    repeat_ = !repeat_;
    if (statusCallback_) {
        statusCallback_(repeat_ ? L"循环播放已开启" : L"循环播放已关闭", false);
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::SeekAt(double ratio) {
    if (!active_ || !engine_ || frozen_) {
        return;
    }
    const double clamped = std::clamp(ratio, 0.0, 1.0);
    double target = 0.0;
    if (range_.active && range_.out > range_.in) {
        target = range_.in + (range_.out - range_.in) * clamped;
    } else {
        const double duration = engine_->DurationSeconds();
        if (!(std::isfinite(duration) && duration > 0.0)) {
            return;
        }
        target = duration * clamped;
    }
    SeekToTarget(target);
}

void VideoPresenter::BeginSeek(double ratio) {
    if (!active_ || Switching()) {
        return;
    }
    // 拖动期间只更新 UI 预览位置，不向 mpv 发 seek；松手后再精确定位。
    seeking_ = true;
    seekPreviewRatio_ = std::clamp(ratio, 0.0, 1.0);
    if (renderCallback_) {
        renderCallback_();
    }
}

void VideoPresenter::UpdateSeek(double ratio) {
    if (!active_ || !seeking_) {
        return;
    }
    const double next = std::clamp(ratio, 0.0, 1.0);
    if (std::abs(next - seekPreviewRatio_) > 1e-6) {
        seekPreviewRatio_ = next;
        if (renderCallback_) {
            renderCallback_();
        }
    }
}

void VideoPresenter::EndSeek(double ratio) {
    if (!active_ || !seeking_) {
        return;
    }
    seeking_ = false;
    SeekAt(ratio);
}

void VideoPresenter::CancelSeek() {
    if (!seeking_) {
        return;
    }
    seeking_ = false;
    if (renderCallback_) {
        renderCallback_();
    }
}

}  // namespace mediapeek
