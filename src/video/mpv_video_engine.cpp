#include "video/mpv_video_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "platform/win32_error.h"

namespace mediapeek {
namespace {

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
    if (mpv_ != nullptr) {
        return true;
    }
    if (device == nullptr) {
        error = L"图形设备不可用";
        return false;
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

    const int initResult = api_.initialize(mpv_);
    if (initResult < 0) {
        error = L"mpv 初始化失败：" + Utf8ToWide(api_.error_string(initResult));
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        api_.Unload();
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
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        api_.Unload();
        return false;
    }

    api_.render_context_set_update_callback(renderContext_, &MpvVideoEngine::RenderUpdateCallback,
                                            this);
    eventThread_ = std::jthread(
        [this](std::stop_token stopToken) { EventLoop(stopToken); });
    return true;
}

bool MpvVideoEngine::Open(const std::wstring& path, std::wstring& error) {
    if (mpv_ == nullptr || renderContext_ == nullptr) {
        error = L"视频引擎尚未初始化";
        return false;
    }
    Stop();
    lastError_.clear();
    const std::string utf8Path = WideToUtf8(path);
    if (utf8Path.empty()) {
        error = L"视频路径无效";
        return false;
    }
    SetFlagProperty("pause", false);
    const char* command[] = {"loadfile", utf8Path.c_str(), "replace", nullptr};
    const int result = api_.command(mpv_, command);
    if (result < 0) {
        active_ = false;
        paused_ = true;
        error = L"视频加载失败：" + Utf8ToWide(api_.error_string(result));
        return false;
    }
    active_ = true;
    paused_ = false;
    ended_ = false;
    eofNotified_ = false;
    // 丢弃 loadfile 前遗留的渲染更新，避免旧帧被误判为新视频首帧。
    if (renderContext_ != nullptr) {
        api_.render_context_update(renderContext_);
    }
    renderedFrame_ = false;
    framePending_ = false;
    return true;
}

void MpvVideoEngine::Stop() {
    if (mpv_ == nullptr) {
        return;
    }
    const char* command[] = {"stop", nullptr};
    api_.command(mpv_, command);
    active_ = false;
    paused_ = true;
    ended_ = false;
    eofNotified_ = false;
    renderedFrame_ = false;
    framePending_ = true;
    currentEntryId_ = -1;
    loadFailed_ = false;
    loadErrorCode_ = 0;
}

void MpvVideoEngine::RenderFrame(ID3D11Texture2D* texture, bool force) {
    if (renderContext_ == nullptr || texture == nullptr) {
        return;
    }
    const uint64_t updateFlags = api_.render_context_update(renderContext_);
    if ((updateFlags & MPV_RENDER_UPDATE_FRAME) == 0 && !force) {
        return;
    }
    mpv_d3d11_fbo fbo{};
    fbo.tex = texture;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    const int renderResult = api_.render_context_render(renderContext_, params);
    if (renderResult >= 0 && (updateFlags & MPV_RENDER_UPDATE_FRAME) != 0) {
        renderedFrame_ = true;
    }
}

void MpvVideoEngine::ReportSwap() {
    if (renderContext_ != nullptr) {
        api_.render_context_report_swap(renderContext_);
    }
}

void MpvVideoEngine::ConsumeFrameNotification() {
    framePending_ = false;
}

bool MpvVideoEngine::IsEofReached() const {
    bool eof = false;
    return GetFlagProperty("eof-reached", eof) && eof;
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

void MpvVideoEngine::TogglePause() {
    if (!active_) {
        return;
    }
    if (ended_ || IsEofReached()) {
        SeekAbsolute(0.0, true);
        SetFlagProperty("pause", false);
        paused_ = false;
        ended_ = false;
        return;
    }
    bool paused = false;
    if (!GetFlagProperty("pause", paused)) {
        return;
    }
    SetFlagProperty("pause", !paused);
    paused_ = !paused;
}

void MpvVideoEngine::SeekRelative(double seconds) {
    if (mpv_ == nullptr || !active_) {
        return;
    }
    char value[32]{};
    snprintf(value, sizeof(value), "%.3f", seconds);
    const char* command[] = {"seek", value, "relative", "exact", nullptr};
    api_.command(mpv_, command);
    ended_ = false;
    framePending_ = true;
    PostMessageW(notifyWindow_, frameMessage_, 0, 0);
}

void MpvVideoEngine::SeekAbsolute(double seconds, bool exact) {
    if (mpv_ == nullptr || !active_) {
        return;
    }
    char value[32]{};
    snprintf(value, sizeof(value), "%.3f", seconds);
    const char* command[] = {"seek", value,
                             exact ? "absolute+exact" : "absolute+keyframes", nullptr};
    api_.command(mpv_, command);
    ended_ = false;
    framePending_ = true;
    PostMessageW(notifyWindow_, frameMessage_, 0, 0);
}

void MpvVideoEngine::ChangeVolume(double delta) {
    if (mpv_ == nullptr) {
        return;
    }
    double volume = 100.0;
    if (!GetDoubleProperty("volume", volume)) {
        return;
    }
    volume = std::clamp(volume + delta, 0.0, 100.0);
    api_.set_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &volume);
}

void MpvVideoEngine::ToggleMute() {
    if (mpv_ == nullptr) {
        return;
    }
    bool muted = false;
    if (!GetFlagProperty("mute", muted)) {
        return;
    }
    SetFlagProperty("mute", !muted);
}

double MpvVideoEngine::PositionSeconds() const {
    double value = 0.0;
    return GetDoubleProperty("time-pos", value) ? value : 0.0;
}

double MpvVideoEngine::DurationSeconds() const {
    double value = 0.0;
    return GetDoubleProperty("duration", value) ? value : 0.0;
}

std::wstring MpvVideoEngine::StatusText() const {
    if (mpv_ == nullptr || !active_) {
        return {};
    }
    return FormatTimeText(PositionSeconds(), DurationSeconds());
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
        PostMessageW(engine->notifyWindow_, engine->frameMessage_, 0, 0);
    }
}

void MpvVideoEngine::EventLoop(std::stop_token stopToken) {
    while (!stopToken.stop_requested()) {
        mpv_event* event = api_.wait_event(mpv_, 0.2);
        if (event == nullptr) {
            continue;
        }
        switch (event->event_id) {
            case MPV_EVENT_NONE:
                break;
            case MPV_EVENT_SHUTDOWN:
                return;
            case MPV_EVENT_START_FILE: {
                const auto* startFile = static_cast<const mpv_event_start_file*>(event->data);
                if (startFile != nullptr) {
                    currentEntryId_ = startFile->playlist_entry_id;
                }
                break;
            }
            case MPV_EVENT_FILE_LOADED:
                paused_ = false;
                PostEvent(MPV_EVENT_FILE_LOADED);
                break;
            case MPV_EVENT_END_FILE: {
                const auto* endFile = static_cast<const mpv_event_end_file*>(event->data);
                const int64_t currentEntry = currentEntryId_.load();
                // 迟到的旧文件事件不能覆盖或终止刚切换的新文件。
                if (endFile == nullptr || currentEntry < 0 ||
                    endFile->playlist_entry_id != currentEntry) {
                    break;
                }
                if (endFile->reason == MPV_END_FILE_REASON_ERROR) {
                    loadErrorCode_ = endFile->error;
                    loadFailed_ = true;
                    paused_ = true;
                    ended_ = false;
                    PostEvent(kVideoLoadErrorEvent);
                    break;
                }
                const bool eof = endFile->reason == MPV_END_FILE_REASON_EOF;
                paused_ = true;
                ended_ = eof;
                // stop/loadfile 也会产生 END_FILE，不能把它们误报成播放结束。
                if (eof && !eofNotified_.exchange(true)) {
                    PostEvent(MPV_EVENT_END_FILE);
                }
                break;
            }
            case MPV_EVENT_VIDEO_RECONFIG:
            case MPV_EVENT_PLAYBACK_RESTART:
                PostEvent(event->event_id);
                break;
            default:
                break;
        }

        // keep-open 下部分文件不会产生 END_FILE，用 eof-reached 属性补齐一次性通知。
        bool eofNow = false;
        if (active_ && GetFlagProperty("eof-reached", eofNow)) {
            if (eofNow) {
                if (!eofNotified_.exchange(true)) {
                    paused_ = true;
                    ended_ = true;
                    PostEvent(MPV_EVENT_END_FILE);
                }
            } else {
                eofNotified_ = false;
                ended_ = false;
            }
        }
    }
}

void MpvVideoEngine::PostEvent(int eventId) const {
    PostMessageW(notifyWindow_, eventMessage_, static_cast<WPARAM>(eventId), 0);
}

bool MpvVideoEngine::GetDoubleProperty(const char* name, double& value) const {
    if (mpv_ == nullptr) {
        return false;
    }
    return api_.get_property(mpv_, name, MPV_FORMAT_DOUBLE, &value) >= 0;
}

bool MpvVideoEngine::GetFlagProperty(const char* name, bool& value) const {
    if (mpv_ == nullptr) {
        return false;
    }
    int flag = 0;
    if (api_.get_property(mpv_, name, MPV_FORMAT_FLAG, &flag) < 0) {
        return false;
    }
    value = flag != 0;
    return true;
}

void MpvVideoEngine::SetFlagProperty(const char* name, bool value) {
    if (mpv_ == nullptr) {
        return;
    }
    int flag = value ? 1 : 0;
    api_.set_property(mpv_, name, MPV_FORMAT_FLAG, &flag);
}

}  // namespace mediapeek
