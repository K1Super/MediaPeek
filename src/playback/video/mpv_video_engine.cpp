#include "playback/video/mpv_video_engine.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "foundation/diagnostics/perf_log.h"
#include "foundation/platform/win32_error.h"
#include "domain/video/playback/video_command_timeout.h"
#include "domain/video/playback/video_seek_state.h"

namespace mediapeek {
namespace {

enum PropertyId : uint64_t {
    kPropTimePos = 1,
    kPropDuration,
    kPropEofReached,
    kPropWidth,
    kPropHeight,
    kPropRotate,
};

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                         static_cast<int>(text.size()), nullptr, 0, nullptr,
                                         nullptr);
    if (size <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring Utf8ToWide(const char* text) {
    if (text == nullptr || *text == '\0') {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (size <= 1) {
        return {};
    }
    std::wstring buffer(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, buffer.data(), size);
    buffer.resize(static_cast<size_t>(size - 1));
    return buffer;
}

uint64_t NowMs() {
    LARGE_INTEGER frequency{};
    LARGE_INTEGER counter{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return static_cast<uint64_t>(
        static_cast<double>(counter.QuadPart) * 1000.0 /
        static_cast<double>(frequency.QuadPart));
}

std::wstring FormatSeconds(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        seconds = 0.0;
    }
    const int total = static_cast<int>(seconds + 0.5);
    const int hours = total / 3600;
    const int minutes = (total % 3600) / 60;
    const int remaining = total % 60;
    wchar_t buffer[32]{};
    if (hours > 0) {
        swprintf_s(buffer, L"%02d:%02d:%02d", hours, minutes, remaining);
    } else {
        swprintf_s(buffer, L"%02d:%02d", minutes, remaining);
    }
    return buffer;
}

}  // namespace

MpvVideoEngine::MpvVideoEngine(HWND notifyWindow, UINT frameMessage, UINT eventMessage)
    : notifyWindow_(notifyWindow), frameMessage_(frameMessage), eventMessage_(eventMessage) {}

MpvVideoEngine::~MpvVideoEngine() {
    if (eventThread_.joinable()) {
        eventThread_.request_stop();
        if (mpv_ != nullptr && api_.wakeup != nullptr) {
            api_.wakeup(mpv_);
        }
        eventThread_.join();
    }
    if (renderContext_ != nullptr && api_.render_context_free != nullptr) {
        // 渲染上下文只能在创建它的渲染所有权线程释放，跨线程释放会与 UI 渲染竞争。
        assert(renderThreadId_ == 0 || GetCurrentThreadId() == renderThreadId_);
        api_.render_context_free(renderContext_);
        renderContext_ = nullptr;
    }
    if (mpv_ != nullptr && api_.terminate_destroy != nullptr) {
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
    }
    api_.Unload();
}

bool MpvVideoEngine::Initialize(ID3D11Device* device, std::wstring& error) {
    if (!InitializeCore(error)) {
        return false;
    }
    return AttachRenderContext(device, error);
}

bool MpvVideoEngine::InitializeCore(std::wstring& error) {
    if (mpv_ != nullptr) {
        return true;
    }
    if (!api_.Load(error)) {
        return false;
    }

    mpv_ = api_.create();
    if (mpv_ == nullptr) {
        error = L"mpv_create 失败";
        api_.Unload();
        return false;
    }

    const auto setOption = [this](const char* name, const char* value) {
        api_.set_option_string(mpv_, name, value);
    };
    setOption("vo", "libmpv");
    setOption("gpu-api", "d3d11");
    setOption("hwdec", "auto-safe");
    // 查看器只打开本地文件，关闭预读缓存以降低首帧延迟。
    setOption("cache", "no");
    setOption("keep-open", "yes");
    setOption("idle", "yes");
    setOption("pause", "yes");
    setOption("config", "no");
    setOption("load-scripts", "no");
    setOption("osc", "no");
    setOption("osd-level", "0");
    setOption("input-default-bindings", "no");
    setOption("input-vo-keyboard", "no");
    setOption("force-window", "no");
    setOption("terminal", "no");
    setOption("audio-client-name", "MediaPeek");
    // 几何契约：等比 contain、禁止平移裁切、锁定黑边颜色。
    // video-rotate=0 表示在容器元数据旋转上不附加额外旋转；禁止使用 no，
    // 否则会关闭元数据旋转，导致裁剪坐标与预览错位。
    setOption("keepaspect", "yes");
    setOption("panscan", "0");
    setOption("background-color", "#000000");
    setOption("video-rotate", "0");

    const int initResult = api_.initialize(mpv_);
    if (initResult < 0) {
        error = L"mpv 初始化失败：" + Utf8ToWide(api_.error_string(initResult));
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        api_.Unload();
        return false;
    }

    // 属性观察替代同步 get_property：渲染与交互线程只读缓存，不等待播放核心。
    const auto observe = [this](uint64_t id, const char* name, mpv_format format) {
        return api_.observe_property(mpv_, id, name, format);
    };
    // pause/volume/mute 只由本应用修改，保持本地权威，避免属性事件回写覆盖乐观状态。
    if (observe(kPropTimePos, "time-pos", MPV_FORMAT_DOUBLE) < 0 ||
        observe(kPropDuration, "duration", MPV_FORMAT_DOUBLE) < 0 ||
        observe(kPropEofReached, "eof-reached", MPV_FORMAT_FLAG) < 0 ||
        observe(kPropWidth, "width", MPV_FORMAT_INT64) < 0 ||
        observe(kPropHeight, "height", MPV_FORMAT_INT64) < 0 ||
        observe(kPropRotate, "video-params/rotate", MPV_FORMAT_INT64) < 0) {
        error = L"mpv 属性观察初始化失败";
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        api_.Unload();
        return false;
    }

    eventThread_ = std::jthread(
        [this](std::stop_token stopToken) { EventLoop(stopToken); });
    return true;
}

bool MpvVideoEngine::AttachRenderContext(ID3D11Device* device, std::wstring& error) {
    if (renderContext_ != nullptr) {
        return true;
    }
    if (mpv_ == nullptr) {
        error = L"视频引擎尚未初始化";
        return false;
    }
    if (device == nullptr) {
        error = L"图形设备不可用";
        return false;
    }

    mpv_d3d11_init_params initParameters{};
    initParameters.device = device;
    mpv_render_param renderParams[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_D3D11)},
        {MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &initParameters},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    const int renderResult =
        api_.render_context_create(&renderContext_, mpv_, renderParams);
    if (renderResult < 0) {
        error = L"mpv D3D11 渲染上下文创建失败：" +
                Utf8ToWide(api_.error_string(renderResult));
        return false;
    }

    api_.render_context_set_update_callback(renderContext_, &MpvVideoEngine::RenderUpdateCallback,
                                            this);
    renderThreadId_ = GetCurrentThreadId();
    return true;
}

bool MpvVideoEngine::Open(const std::wstring& path, VideoRequestId requestId,
                          std::wstring& error, bool startPaused) {
    if (mpv_ == nullptr || renderContext_ == nullptr) {
        error = L"视频引擎尚未初始化";
        return false;
    }
    if (faulted_) {
        error = L"视频播放核心无响应";
        return false;
    }
    lastError_.clear();
    const std::string utf8Path = WideToUtf8(path);
    if (utf8Path.empty()) {
        error = L"视频路径无效";
        return false;
    }
    active_ = true;
    ended_ = false;
    eofReached_ = false;
    eofNotified_ = false;
    fileStarted_ = false;
    framePending_ = false;
    loadFailed_ = false;
    loadErrorCode_ = 0;
    position_ = 0.0;
    duration_ = 0.0;
    videoWidth_ = 0;
    videoHeight_ = 0;
    videoRotation_ = 0;
    requestId_ = requestId;
    // 新文件不继承旧文件尚未执行的定位目标，避免迟到回复把旧目标下发到新视频。
    {
        std::lock_guard<std::mutex> seekLock(seekMutex_);
        ClearSeekStateLocked();
    }
    bool issueLoad = false;
    {
        std::lock_guard<std::mutex> lock(loadMutex_);
        desiredPath_ = utf8Path;
        desiredRequestId_ = requestId;
        desiredStartPaused_ = startPaused;
        // 已有加载等待启动时只记录最新请求，等 START_FILE 后统一发起，避免加载交错。
        if (!loadAwaitingStart_) {
            issuedPath_ = desiredPath_;
            issuedRequestId_ = desiredRequestId_;
            issuedStartPaused_ = desiredStartPaused_;
            loadAwaitingStart_ = true;
            loadCancelled_ = false;
            issueLoad = true;
        }
    }
    if (issueLoad) {
        // 加载与控制命令直接下发；mpv 自身按提交顺序执行，不经过应用层等待队列。
        loadDeadlineMs_ = NowMs() + 2000;
        loadWatchdogRequestId_ = requestId;
        SendLoadCommands(utf8Path, requestId, startPaused);
    }
    // 丢弃 loadfile 前遗留的渲染更新，避免旧帧被误判为新视频首帧。
    // 导航合并后该调用每次切换只执行一次，不再随周期性绘制重复进入 mpv。
    api_.render_context_update(renderContext_);
    return true;
}

void MpvVideoEngine::Stop() {
    if (mpv_ == nullptr) {
        return;
    }
    const bool wasActive = active_.exchange(false);
    ended_ = false;
    eofReached_ = false;
    eofNotified_ = false;
    fileStarted_ = false;
    framePending_ = true;
    loadFailed_ = false;
    loadErrorCode_ = 0;
    position_ = 0.0;
    duration_ = 0.0;
    loadDeadlineMs_ = 0;
    loadWatchdogRequestId_ = kInvalidVideoRequestId;
    {
        std::lock_guard<std::mutex> seekLock(seekMutex_);
        ClearSeekStateLocked();
    }
    requestId_ = kInvalidVideoRequestId;
    {
        std::lock_guard<std::mutex> lock(loadMutex_);
        // 目标清空后，仍在途的加载即使启动也不会被当作当前文件；
        // 后续再打开同一路径时必须重新发起加载，不能复用已被停止命令覆盖的那次。
        desiredPath_.clear();
        desiredRequestId_ = kInvalidVideoRequestId;
        startedRequestId_ = kInvalidVideoRequestId;
        if (loadAwaitingStart_) {
            loadCancelled_ = true;
        }
    }
    if (wasActive && !faulted_) {
        SendCommand({"stop"});
    }
}

void MpvVideoEngine::DetachRenderContext() {
    active_ = false;
    fileStarted_ = false;
    framePending_ = false;
    if (renderContext_ != nullptr) {
        assert(renderThreadId_ == 0 || GetCurrentThreadId() == renderThreadId_);
        api_.render_context_set_update_callback(renderContext_, nullptr, nullptr);
        api_.render_context_free(renderContext_);
        renderContext_ = nullptr;
    }
}

void MpvVideoEngine::RetagRequest(VideoRequestId requestId) {
    requestId_ = requestId;
    {
        std::lock_guard<std::mutex> lock(loadMutex_);
        // 预载核心晋升后，START_FILE/END_FILE/eof-reached 都按这里记录的标识回投。
        // 只更新帧标识会让播放结束事件带着旧预载标识被界面的请求门禁丢弃，
        // 表现为视频播完仍停留在暂停按钮状态。
        desiredRequestId_ = requestId;
        issuedRequestId_ = requestId;
        if (startedPath_ == desiredPath_) {
            startedRequestId_ = requestId;
        }
        if (loadWatchdogRequestId_ != kInvalidVideoRequestId) {
            loadWatchdogRequestId_ = requestId;
        }
    }
    if (framePending_.exchange(false, std::memory_order_acq_rel)) {
        PostMessageW(notifyWindow_, frameMessage_, static_cast<WPARAM>(requestId), 0);
    }
}

bool MpvVideoEngine::RenderFrame(ID3D11Texture2D* texture, bool force) {
    if (renderContext_ == nullptr || texture == nullptr) {
        return false;
    }
    assert(renderThreadId_ == 0 || GetCurrentThreadId() == renderThreadId_);
    // 新文件尚未 START_FILE 时不得触碰 mpv 渲染上下文：加载期间的重配可能阻塞 UI 线程。
    if (!active_ || faulted_ || !fileStarted_) {
        return false;
    }
    const uint64_t updateFlags = api_.render_context_update(renderContext_);
    const bool hasNewFrame = (updateFlags & MPV_RENDER_UPDATE_FRAME) != 0;
    if (!hasNewFrame && !force) {
        return false;
    }
    mpv_d3d11_fbo fbo{};
    fbo.tex = texture;
    // 渲染线程不等待目标显示时刻；播放节奏由 Present 与 mpv 的 swap 汇报维持。
    int blockForTargetTime = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTargetTime},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    const int renderResult = api_.render_context_render(renderContext_, params);
    return renderResult >= 0 && hasNewFrame;
}

void MpvVideoEngine::ReportSwap() {
    if (renderContext_ != nullptr) {
        api_.render_context_report_swap(renderContext_);
    }
}

void MpvVideoEngine::ConsumeFrameNotification() {
    framePending_ = false;
}

bool MpvVideoEngine::IsEofReached() const { return eofReached_.load() || ended_.load(); }

void MpvVideoEngine::MarkFaulted() {
    faulted_ = true;
    active_ = false;
    fileStarted_ = false;
    requestId_ = kInvalidVideoRequestId;
    loadDeadlineMs_ = 0;
    loadWatchdogRequestId_ = kInvalidVideoRequestId;
    {
        std::lock_guard<std::mutex> seekLock(seekMutex_);
        ClearSeekStateLocked();
    }
    {
        std::lock_guard<std::mutex> loadLock(loadMutex_);
        desiredPath_.clear();
        desiredRequestId_ = kInvalidVideoRequestId;
        startedRequestId_ = kInvalidVideoRequestId;
        loadAwaitingStart_ = false;
        loadCancelled_ = false;
    }
}

bool MpvVideoEngine::GetDisplaySize(int& width, int& height) const {
    int codedWidth = videoWidth_.load();
    int codedHeight = videoHeight_.load();
    if (codedWidth <= 0 || codedHeight <= 0) {
        return false;
    }
    const int rotation = videoRotation_.load();
    width = (rotation == 90 || rotation == 270) ? codedHeight : codedWidth;
    height = (rotation == 90 || rotation == 270) ? codedWidth : codedHeight;
    return true;
}

bool MpvVideoEngine::ConsumeLoadError(std::wstring& error) {
    if (!loadFailed_.exchange(false)) {
        return false;
    }
    const int code = loadErrorCode_.exchange(0);
    const char* text = api_.error_string != nullptr ? api_.error_string(code) : nullptr;
    const std::wstring detail = Utf8ToWide(text);
    error = detail.empty() ? L"视频加载失败" : L"视频加载失败：" + detail;
    return true;
}

void MpvVideoEngine::SetPaused(bool paused) {
    if (mpv_ == nullptr || !active_ || faulted_) {
        return;
    }
    SendCommand({"set", "pause", paused ? "yes" : "no"});
    if (!paused) {
        ended_ = false;
        eofReached_ = false;
    }
    PostMessageW(notifyWindow_, frameMessage_,
                 static_cast<WPARAM>(requestId_.load()), 0);
}

void MpvVideoEngine::SeekAbsolute(double seconds) {
    if (mpv_ == nullptr || !active_ || faulted_) {
        return;
    }
    const double target = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
    {
        std::lock_guard<std::mutex> lock(seekMutex_);
        pendingSeekTarget_ = target;
        seekPending_ = true;
        if (!seekInFlight_) {
            DispatchSeekLocked();
        }
    }
    ended_ = false;
    eofReached_ = false;
    framePending_ = true;
    PostMessageW(notifyWindow_, frameMessage_,
                 static_cast<WPARAM>(requestId_.load()), 0);
}

void MpvVideoEngine::ChangeVolume(double delta) {
    if (mpv_ == nullptr) {
        return;
    }
    SetVolume(volume_.load() + delta);
}

void MpvVideoEngine::ToggleMute() {
    if (mpv_ == nullptr) {
        return;
    }
    SetMuted(!muted_.load());
}

void MpvVideoEngine::SetVolume(double volume) {
    if (mpv_ == nullptr || faulted_) {
        return;
    }
    const double value = std::clamp(volume, 0.0, 100.0);
    volume_ = value;
    char text[32]{};
    snprintf(text, sizeof(text), "%.2f", value);
    SendCommand({"set", "volume", text});
}

double MpvVideoEngine::Volume() const {
    return std::clamp(volume_.load(), 0.0, 100.0);
}

bool MpvVideoEngine::Muted() const { return muted_.load(); }

void MpvVideoEngine::SetMuted(bool muted) {
    if (mpv_ == nullptr || faulted_) {
        return;
    }
    muted_ = muted;
    SendCommand({"set", "mute", muted ? "yes" : "no"});
}

void MpvVideoEngine::SetSpeed(double speed) {
    if (mpv_ == nullptr || faulted_) {
        return;
    }
    const double value = std::clamp(speed, kVideoSpeedMin, kVideoSpeedMax);
    speed_ = value;
    char text[32]{};
    snprintf(text, sizeof(text), "%.2f", value);
    // 音调校正由 mpv 默认开启，倍速变化不改变人声音高。
    SendCommand({"set", "speed", text});
}

double MpvVideoEngine::Speed() const { return speed_.load(); }

double MpvVideoEngine::PositionSeconds() const { return position_.load(); }

double MpvVideoEngine::DurationSeconds() const { return duration_.load(); }

std::wstring MpvVideoEngine::StatusText() const {
    if (mpv_ == nullptr || !active_) {
        return {};
    }
    return FormatTimeText(PositionSeconds(), DurationSeconds());
}

std::wstring MpvVideoEngine::FormatSecondsText(double seconds) {
    return FormatSeconds(seconds);
}

std::wstring MpvVideoEngine::FormatTimeText(double position, double duration) {
    if (!std::isfinite(duration) || duration <= 0.0) {
        return {};
    }
    return FormatSeconds(position) + L" / " + FormatSeconds(duration);
}

void MpvVideoEngine::RenderUpdateCallback(void* context) {
    auto* engine = static_cast<MpvVideoEngine*>(context);
    if (engine == nullptr) {
        return;
    }
    bool expected = false;
    if (engine->framePending_.compare_exchange_strong(expected, true)) {
        if (PostMessageW(engine->notifyWindow_, engine->frameMessage_,
                         static_cast<WPARAM>(engine->requestId_.load()), 0) == FALSE) {
            engine->framePending_ = false;
        }
    }
}

void MpvVideoEngine::EventLoop(std::stop_token stopToken) {
    while (!stopToken.stop_requested()) {
        mpv_event* event = api_.wait_event(mpv_, 0.05);
        CheckCommandTimeout();
        if (event == nullptr) {
            continue;
        }
        switch (event->event_id) {
            case MPV_EVENT_NONE:
                break;
            case MPV_EVENT_SHUTDOWN:
                return;
            case MPV_EVENT_COMMAND_REPLY:
                HandleCommandReply(event->reply_userdata, event->error);
                break;
            case MPV_EVENT_PROPERTY_CHANGE: {
                const auto* property = static_cast<const mpv_event_property*>(event->data);
                if (property != nullptr) {
                    HandlePropertyChange(*property);
                }
                break;
            }
            case MPV_EVENT_START_FILE: {
                const auto* startFile = static_cast<const mpv_event_start_file*>(event->data);
                bool knownLoad = false;
                bool isCurrent = false;
                bool issueLoad = false;
                bool issueStartPaused = false;
                std::string issuePath;
                VideoRequestId issueRequestId = kInvalidVideoRequestId;
                VideoRequestId startedRequestId = kInvalidVideoRequestId;
                {
                    std::lock_guard<std::mutex> lock(loadMutex_);
                    if (loadAwaitingStart_) {
                        knownLoad = true;
                        loadAwaitingStart_ = false;
                        const bool cancelled = loadCancelled_;
                        loadCancelled_ = false;
                        startedPath_ = issuedPath_;
                        startedRequestId_ = issuedRequestId_;
                        if (startFile != nullptr) {
                            // 记录最近启动的条目，迟到的 END_FILE 靠它识别归属。
                            currentEntryId_ = startFile->playlist_entry_id;
                        }
                        if (active_ && !desiredPath_.empty()) {
                            if (!cancelled && startedPath_ == desiredPath_) {
                                isCurrent = true;
                                startedRequestId = startedRequestId_;
                            } else {
                                // 启动的是被取代或已取消的旧请求，立即发起最新请求。
                                issuedPath_ = desiredPath_;
                                issuedRequestId_ = desiredRequestId_;
                                issuedStartPaused_ = desiredStartPaused_;
                                loadAwaitingStart_ = true;
                                loadCancelled_ = false;
                                issuePath = issuedPath_;
                                issueRequestId = issuedRequestId_;
                                issueStartPaused = issuedStartPaused_;
                                issueLoad = true;
                            }
                        }
                    }
                }
                if (issueLoad) {
                    fileStarted_ = false;
                    loadDeadlineMs_ = NowMs() + 2000;
                    loadWatchdogRequestId_ = issueRequestId;
                    SendLoadCommands(issuePath, issueRequestId, issueStartPaused);
                }
                if (!knownLoad || !isCurrent) {
                    break;
                }
                // 新文件尚未到达 EOF，清掉旧文件遗留的结束态。
                fileStarted_ = true;
                loadDeadlineMs_ = 0;
                loadWatchdogRequestId_ = kInvalidVideoRequestId;
                eofReached_ = false;
                eofNotified_ = false;
                ended_ = false;
                // 加载期间的帧通知可能已在 START_FILE 前被消费；这里主动唤醒 UI 拉取首帧，
                // 否则渲染路径在 START_FILE 前被门禁挡住后可能再也收不到下一次通知。
                bool expected = false;
                if (framePending_.compare_exchange_strong(expected, true,
                                                          std::memory_order_acq_rel)) {
                    if (PostMessageW(notifyWindow_, frameMessage_,
                                     static_cast<WPARAM>(startedRequestId), 0) == FALSE) {
                        framePending_ = false;
                    }
                }
                break;
            }
            case MPV_EVENT_FILE_LOADED: {
                bool isCurrent = false;
                VideoRequestId loadedRequestId = kInvalidVideoRequestId;
                {
                    std::lock_guard<std::mutex> lock(loadMutex_);
                    isCurrent = active_ && !desiredPath_.empty() &&
                                !loadAwaitingStart_ && startedPath_ == desiredPath_;
                    loadedRequestId = startedRequestId_;
                }
                if (!isCurrent) {
                    break;
                }
                loadDeadlineMs_ = 0;
                loadWatchdogRequestId_ = kInvalidVideoRequestId;
                // pause 状态由本地命令维护，事件线程不做同步属性查询。
                PostEvent(MPV_EVENT_FILE_LOADED, loadedRequestId);
                break;
            }
            case MPV_EVENT_END_FILE: {
                const auto* endFile = static_cast<const mpv_event_end_file*>(event->data);
                if (endFile == nullptr) {
                    break;
                }
                const int64_t entry = endFile->playlist_entry_id;
                const int64_t currentEntry = currentEntryId_.load();
                const bool isStartedFile = currentEntry >= 0 && entry == currentEntry;
                bool process = false;
                bool issueLoad = false;
                bool issueStartPaused = false;
                std::string issuePath;
                VideoRequestId issueRequestId = kInvalidVideoRequestId;
                VideoRequestId endedRequestId = kInvalidVideoRequestId;
                {
                    std::lock_guard<std::mutex> lock(loadMutex_);
                    endedRequestId = startedRequestId_;
                    if (isStartedFile) {
                        // 只有最近启动且仍是最新目标的文件结束才上报界面。
                        process = active_ && !desiredPath_.empty() &&
                                  !loadAwaitingStart_ && startedPath_ == desiredPath_;
                    } else if (loadAwaitingStart_) {
                        // 尚未 START_FILE 的加载结束（失败或被替换）。
                        loadAwaitingStart_ = false;
                        const bool cancelled = loadCancelled_;
                        loadCancelled_ = false;
                        if (active_ && !desiredPath_.empty()) {
                            if (!cancelled && desiredPath_ == issuedPath_) {
                                process = true;
                                endedRequestId = issuedRequestId_;
                            } else {
                                issuedPath_ = desiredPath_;
                                issuedRequestId_ = desiredRequestId_;
                                issuedStartPaused_ = desiredStartPaused_;
                                loadAwaitingStart_ = true;
                                loadCancelled_ = false;
                                issuePath = issuedPath_;
                                issueRequestId = issuedRequestId_;
                                issueStartPaused = issuedStartPaused_;
                                issueLoad = true;
                            }
                        }
                    }
                }
                if (issueLoad) {
                    fileStarted_ = false;
                    loadDeadlineMs_ = NowMs() + 2000;
                    loadWatchdogRequestId_ = issueRequestId;
                    SendLoadCommands(issuePath, issueRequestId, issueStartPaused);
                }
                if (!process) {
                    break;
                }
                if (endFile->reason == MPV_END_FILE_REASON_ERROR) {
                    loadErrorCode_ = endFile->error;
                    loadFailed_ = true;
                    ended_ = false;
                    PostEvent(kVideoLoadErrorEvent, endedRequestId);
                    break;
                }
                const bool eof = endFile->reason == MPV_END_FILE_REASON_EOF;
                ended_ = eof;
                // stop/loadfile 也会产生 END_FILE，不能把它们误报成播放结束。
                if (eof && !eofNotified_.exchange(true)) {
                    PostEvent(MPV_EVENT_END_FILE, endedRequestId);
                }
                break;
            }
            case MPV_EVENT_VIDEO_RECONFIG:
            case MPV_EVENT_PLAYBACK_RESTART: {
                VideoRequestId requestId = kInvalidVideoRequestId;
                {
                    std::lock_guard<std::mutex> lock(loadMutex_);
                    requestId = startedRequestId_;
                }
                PostEvent(event->event_id, requestId);
                break;
            }
            default:
                break;
        }
    }
}

void MpvVideoEngine::PostEvent(int eventId, VideoRequestId requestId,
                               uint64_t releaseToken, int errorCode) const {
    auto* packet = new VideoEngineEvent{requestId, eventId, errorCode, releaseToken};
    if (PostMessageW(notifyWindow_, eventMessage_, 0,
                     reinterpret_cast<LPARAM>(packet)) == FALSE) {
        delete packet;
    }
}

void MpvVideoEngine::SendCommand(std::vector<std::string> args) {
    if (mpv_ == nullptr) {
        return;
    }
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const std::string& arg : args) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);
    const uint64_t token = nextCommandId_.fetch_add(1, std::memory_order_relaxed);
    api_.command_async(mpv_, token, argv.data());
}

void MpvVideoEngine::SendLoadCommands(const std::string& path, VideoRequestId requestId,
                                      bool startPaused) {
    (void)requestId;
    SendCommand({"loadfile", path, "replace"});
    // 不等待 FILE_LOADED 再设置暂停；两条命令按提交顺序由 mpv 核心执行。
    SendCommand({"set", "pause", startPaused ? "yes" : "no"});
}

void MpvVideoEngine::DispatchSeekLocked() {
    if (!seekPending_ || mpv_ == nullptr || faulted_) {
        return;
    }
    char value[32]{};
    snprintf(value, sizeof(value), "%.3f", pendingSeekTarget_);
    const char* argv[] = {
        "seek", value, kVideoSeekCommandFlags, nullptr,
    };
    seekCommandId_ = nextCommandId_.fetch_add(1, std::memory_order_relaxed);
    if (api_.command_async(mpv_, seekCommandId_, argv) >= 0) {
        seekInFlight_ = true;
        seekPending_ = false;
        seekDeadlineMs_ = NowMs() + 5000;
    } else {
        seekInFlight_ = false;
        seekCommandId_ = 0;
        seekPending_ = false;
        seekDeadlineMs_ = 0;
        PostEvent(kVideoSeekFailedEvent, requestId_.load());
    }
}

void MpvVideoEngine::ClearSeekStateLocked() {
    seekInFlight_ = false;
    seekPending_ = false;
    seekCommandId_ = 0;
    seekDeadlineMs_ = 0;
}

void MpvVideoEngine::HandleCommandReply(uint64_t replyUserdata, int errorCode) {
    std::lock_guard<std::mutex> lock(seekMutex_);
    if (!seekInFlight_ || replyUserdata != seekCommandId_) {
        return;
    }
    seekInFlight_ = false;
    seekCommandId_ = 0;
    seekDeadlineMs_ = 0;
    if (errorCode < 0) {
        // 定位被播放核心拒绝：丢弃挂起目标并回报界面回滚乐观位置。
        seekPending_ = false;
        PostEvent(kVideoSeekFailedEvent, requestId_.load());
        return;
    }
    DispatchSeekLocked();
}

void MpvVideoEngine::CheckCommandTimeout() {
    bool seekTimedOut = false;
    {
        std::lock_guard<std::mutex> lock(seekMutex_);
        if (seekInFlight_ && seekDeadlineMs_ != 0 && NowMs() >= seekDeadlineMs_) {
            // seek 超时只丢弃该次命令，播放核心可能仍在处理；不得终止当前播放。
            seekInFlight_ = false;
            seekCommandId_ = 0;
            seekDeadlineMs_ = 0;
            if (seekPending_) {
                DispatchSeekLocked();
            } else {
                PostEvent(kVideoSeekFailedEvent, requestId_.load());
            }
            seekTimedOut = true;
        }
    }
    if (seekTimedOut) {
        PerfLogEvent("command_timeout_nonfatal", 1.0);
    }

    const uint64_t loadDeadline = loadDeadlineMs_.load(std::memory_order_relaxed);
    if (loadDeadline == 0 || NowMs() < loadDeadline) {
        return;
    }
    loadDeadlineMs_ = 0;
    const VideoRequestId timedOutRequestId =
        loadWatchdogRequestId_.exchange(kInvalidVideoRequestId, std::memory_order_relaxed);
    faulted_ = true;
    active_ = false;
    fileStarted_ = false;
    {
        std::lock_guard<std::mutex> seekLock(seekMutex_);
        ClearSeekStateLocked();
    }
    {
        std::lock_guard<std::mutex> loadLock(loadMutex_);
        desiredPath_.clear();
        desiredRequestId_ = kInvalidVideoRequestId;
        startedRequestId_ = kInvalidVideoRequestId;
        loadAwaitingStart_ = false;
        loadCancelled_ = false;
    }
    PostEvent(kVideoCommandTimeoutEvent, timedOutRequestId);
}

void MpvVideoEngine::HandlePropertyChange(const mpv_event_property& property) {
    if (property.name == nullptr || property.data == nullptr) {
        return;
    }
    const std::string name = property.name;
    if (name == "time-pos") {
        if (property.format == MPV_FORMAT_DOUBLE) {
            position_ = *static_cast<const double*>(property.data);
        }
    } else if (name == "duration") {
        if (property.format == MPV_FORMAT_DOUBLE) {
            duration_ = *static_cast<const double*>(property.data);
        }
    } else if (name == "width") {
        if (property.format == MPV_FORMAT_INT64) {
            videoWidth_ = static_cast<int>(*static_cast<const int64_t*>(property.data));
        }
    } else if (name == "height") {
        if (property.format == MPV_FORMAT_INT64) {
            videoHeight_ = static_cast<int>(*static_cast<const int64_t*>(property.data));
        }
    } else if (name == "video-params/rotate") {
        if (property.format == MPV_FORMAT_INT64) {
            videoRotation_ = static_cast<int>(*static_cast<const int64_t*>(property.data));
        }
    } else if (name == "eof-reached") {
        if (property.format == MPV_FORMAT_FLAG) {
            const bool eof = *static_cast<const int*>(property.data) != 0;
            eofReached_ = eof;
            if (!eof) {
                eofNotified_ = false;
                ended_ = false;
                return;
            }
            bool isCurrent = false;
            VideoRequestId eofRequestId = kInvalidVideoRequestId;
            {
                std::lock_guard<std::mutex> lock(loadMutex_);
                isCurrent = active_ && !desiredPath_.empty() &&
                            !loadAwaitingStart_ && startedPath_ == desiredPath_;
                eofRequestId = startedRequestId_;
            }
            // 与 END_FILE 共用去重标记，keep-open 场景只补发一次通知。
            if (isCurrent && currentEntryId_ >= 0 && !eofNotified_.exchange(true)) {
                ended_ = true;
                PostEvent(MPV_EVENT_END_FILE, eofRequestId);
            }
        }
    }
}

}  // namespace mediapeek
