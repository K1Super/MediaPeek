#include "playback/audio/mpv_audio_engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string_view>
#include <utility>

#include "foundation/diagnostics/perf_log.h"

namespace mediapeek {
namespace {

enum PropertyId : uint64_t {
    kPropTimePos = 1,
    kPropDuration,
    kPropEofReached,
    kPropPlaylistPos,
    kPropPlaylistCount,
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

std::string NumberText(double value) {
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    return buffer;
}

}  // namespace

MpvAudioEngine::MpvAudioEngine(HWND notifyWindow, UINT eventMessage)
    : notifyWindow_(notifyWindow), eventMessage_(eventMessage) {}

MpvAudioEngine::~MpvAudioEngine() { Shutdown(); }

void MpvAudioEngine::PostEvent(AudioEngineEvent::Type type, int reason, int error,
                               uint64_t commandId) {
    if (notifyWindow_ == nullptr) {
        return;
    }
    auto event = std::make_unique<AudioEngineEvent>();
    event->type = type;
    event->reason = reason;
    event->error = error;
    event->commandId = commandId;
    event->generation = generation_.load();
    if (PostMessageW(notifyWindow_, eventMessage_, 0,
                     reinterpret_cast<LPARAM>(event.get()))) {
        event.release();
    }
}

bool MpvAudioEngine::Initialize(std::wstring& error) {
    if (initialized_.load()) {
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
    // 无渲染音频核心：禁止视频输出、脚本与用户配置，保持应用权威。
    setOption("vid", "no");
    setOption("audio-display", "no");
    setOption("idle", "yes");
    setOption("keep-open", "yes");
    setOption("config", "no");
    setOption("load-scripts", "no");
    setOption("osc", "no");
    setOption("osd-level", "0");
    setOption("input-default-bindings", "no");
    setOption("input-vo-keyboard", "no");
    setOption("terminal", "no");
    setOption("audio-client-name", "MediaPeek");
    setOption("cache", "no");
    setOption("gapless-audio", "yes");
    setOption("loop-playlist", "no");
    setOption("loop-file", "no");

    const int initResult = api_.initialize(mpv_);
    if (initResult < 0) {
        error = L"mpv 初始化失败：" + Utf8ToWide(api_.error_string(initResult));
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        api_.Unload();
        return false;
    }
    const auto observe = [this](uint64_t id, const char* name, mpv_format format) {
        return api_.observe_property(mpv_, id, name, format);
    };
    if (observe(kPropTimePos, "time-pos", MPV_FORMAT_DOUBLE) < 0 ||
        observe(kPropDuration, "duration", MPV_FORMAT_DOUBLE) < 0 ||
        observe(kPropEofReached, "eof-reached", MPV_FORMAT_FLAG) < 0 ||
        observe(kPropPlaylistPos, "playlist-pos", MPV_FORMAT_INT64) < 0 ||
        observe(kPropPlaylistCount, "playlist-count", MPV_FORMAT_INT64) < 0) {
        error = L"mpv 属性观察初始化失败";
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
        api_.Unload();
        return false;
    }
    initialized_ = true;
    eventThread_ = std::jthread(
        [this](std::stop_token stopToken) { EventLoop(stopToken); });
    return true;
}

void MpvAudioEngine::Shutdown() {
    if (!initialized_.exchange(false) && mpv_ == nullptr) {
        return;
    }
    if (eventThread_.joinable()) {
        eventThread_.request_stop();
        if (mpv_ != nullptr && api_.wakeup != nullptr) {
            api_.wakeup(mpv_);
        }
        eventThread_.join();
    }
    if (mpv_ != nullptr && api_.terminate_destroy != nullptr) {
        api_.terminate_destroy(mpv_);
        mpv_ = nullptr;
    }
    api_.Unload();
    playlistPos_ = -1;
    playlistCount_ = 0;
    position_ = 0.0;
    duration_ = 0.0;
    eof_ = false;
}

bool MpvAudioEngine::SendCommand(std::vector<std::string> args, uint64_t commandId) {
    if (mpv_ == nullptr || args.empty()) {
        return false;
    }
    std::vector<const char*> pointers;
    pointers.reserve(args.size() + 1);
    for (const std::string& arg : args) {
        pointers.push_back(arg.c_str());
    }
    pointers.push_back(nullptr);
    return api_.command_async(mpv_, commandId, pointers.data()) >= 0;
}

bool MpvAudioEngine::SetPlaylist(const std::vector<std::wstring>& paths, size_t startIndex,
                                 uint64_t commandId, uint64_t generation, bool autoplay) {
    if (!initialized_.load() || paths.empty()) {
        return false;
    }
    generation_ = generation;
    playlistPos_ = -1;
    playlistCount_ = 0;
    position_ = 0.0;
    duration_ = 0.0;
    eof_ = false;
    paused_ = !autoplay;
    seekStartMs_ = 0;
    // stop 清空旧列表；先保持暂停再追加并定位目标，避免首项在跳转前被加载播放。
    SendCommand({"stop"});
    SendCommand({"set", "pause", "yes"});
    for (const std::wstring& widePath : paths) {
        const std::string path = WideToUtf8(widePath);
        if (path.empty()) {
            continue;
        }
        if (!SendCommand({"loadfile", path, "append"})) {
            return false;
        }
    }
    const size_t start = std::min(startIndex, paths.size() - 1);
    SendCommand({"playlist-play-index", std::to_string(start)});
    // 最后一条命令带构建 id：它完成后目标已定位且暂停态已确定，回复用于账本收敛。
    return SendCommand({"set", "pause", autoplay ? "no" : "yes"}, commandId);
}

bool MpvAudioEngine::ReorderPlaylist(const std::vector<size_t>& currentOrder,
                                     const std::vector<size_t>& targetOrder,
                                     uint64_t commandId) {
    if (!initialized_.load() || currentOrder.empty() ||
        currentOrder.size() != targetOrder.size()) {
        return false;
    }
    std::vector<size_t> arrangement = currentOrder;
    for (size_t targetPosition = 0; targetPosition < targetOrder.size(); ++targetPosition) {
        const size_t wanted = targetOrder[targetPosition];
        const auto found = std::find(arrangement.begin() +
                                         static_cast<ptrdiff_t>(targetPosition),
                                     arrangement.end(), wanted);
        if (found == arrangement.end()) {
            return false;
        }
        const size_t fromPosition =
            static_cast<size_t>(found - arrangement.begin());
        if (fromPosition == targetPosition) {
            continue;
        }
        if (!SendCommand({"playlist-move", std::to_string(fromPosition),
                          std::to_string(targetPosition)})) {
            return false;
        }
        arrangement.erase(found);
        arrangement.insert(arrangement.begin() + static_cast<ptrdiff_t>(targetPosition),
                           wanted);
    }
    // 顺序不变时也需要一条带 id 的命令回复，供账本确认本次重排结束。
    return SendCommand({"set", "pause", paused_.load() ? "yes" : "no"}, commandId);
}

bool MpvAudioEngine::PlayIndex(size_t index, uint64_t commandId) {
    if (!initialized_.load()) {
        return false;
    }
    return SendCommand({"playlist-play-index", std::to_string(index)}, commandId);
}

bool MpvAudioEngine::RemoveIndex(size_t index, uint64_t commandId) {
    if (!initialized_.load()) {
        return false;
    }
    return SendCommand({"playlist-remove", std::to_string(index)}, commandId);
}

bool MpvAudioEngine::InsertIndex(size_t index, const std::wstring& path, uint64_t commandId) {
    if (!initialized_.load()) {
        return false;
    }
    const std::string encoded = WideToUtf8(path);
    if (encoded.empty()) {
        return false;
    }
    const int64_t count = playlistCount_.load();
    if (count < 0) {
        return false;
    }
    const size_t appendedIndex = static_cast<size_t>(count);
    const size_t targetIndex = std::min(index, appendedIndex);
    // 追加到末尾再移动到目标位置，避免重新加载当前曲目。
    if (!SendCommand({"loadfile", encoded, "append"})) {
        return false;
    }
    if (targetIndex != appendedIndex &&
        !SendCommand({"playlist-move", std::to_string(appendedIndex),
                      std::to_string(targetIndex)})) {
        return false;
    }
    return SendCommand({"set", "pause", paused_.load() ? "yes" : "no"}, commandId);
}

void MpvAudioEngine::SetPaused(bool paused) {
    if (!initialized_.load()) {
        return;
    }
    paused_ = paused;
    SendCommand({"set", "pause", paused ? "yes" : "no"});
}

bool MpvAudioEngine::SeekAbsolute(double seconds, uint64_t commandId) {
    if (!initialized_.load()) {
        return false;
    }
    const double target = std::isfinite(seconds) && seconds > 0.0 ? seconds : 0.0;
    position_ = target;
    if (!SendCommand({"seek", NumberText(target), "absolute+exact"}, commandId)) {
        return false;
    }
    const uint64_t nowMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    seekStartMs_ = nowMs;
    return true;
}

void MpvAudioEngine::SetVolume(double volume) {
    if (!initialized_.load()) {
        return;
    }
    const double clamped = std::clamp(volume, 0.0, 100.0);
    SendCommand({"set", "volume", NumberText(clamped)});
}

void MpvAudioEngine::SetMuted(bool muted) {
    if (!initialized_.load()) {
        return;
    }
    SendCommand({"set", "mute", muted ? "yes" : "no"});
}

void MpvAudioEngine::Stop() {
    if (!initialized_.load()) {
        return;
    }
    SendCommand({"stop"});
    playlistPos_ = -1;
    playlistCount_ = 0;
    position_ = 0.0;
    duration_ = 0.0;
    eof_ = false;
    seekStartMs_ = 0;
}

void MpvAudioEngine::HandlePropertyChange(const mpv_event_property& property) {
    if (property.name == nullptr) {
        return;
    }
    const std::string_view name(property.name);
    if (name == "time-pos") {
        if (property.format == MPV_FORMAT_DOUBLE && property.data != nullptr) {
            position_ = *static_cast<double*>(property.data);
            const uint64_t seekStartMs = seekStartMs_.exchange(0);
            if (seekStartMs != 0) {
                const uint64_t nowMs = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
                const double elapsedMs =
                    nowMs >= seekStartMs ? static_cast<double>(nowMs - seekStartMs) : 0.0;
                PerfLogEvent("audio_seek_ms", elapsedMs);
                PerfRecordSample("audio_seek_ms", elapsedMs);
            }
        }
        return;
    }
    if (name == "duration") {
        if (property.format == MPV_FORMAT_DOUBLE && property.data != nullptr) {
            duration_ = *static_cast<double*>(property.data);
        }
        return;
    }
    if (name == "eof-reached") {
        if (property.format == MPV_FORMAT_FLAG && property.data != nullptr) {
            eof_ = *static_cast<int*>(property.data) != 0;
        }
        PostEvent(AudioEngineEvent::Type::StateChanged);
        return;
    }
    if (name == "playlist-pos") {
        if (property.format == MPV_FORMAT_INT64 && property.data != nullptr) {
            playlistPos_ = *static_cast<int64_t*>(property.data);
        }
        PostEvent(AudioEngineEvent::Type::StateChanged);
        return;
    }
    if (name == "playlist-count") {
        if (property.format == MPV_FORMAT_INT64 && property.data != nullptr) {
            playlistCount_ = *static_cast<int64_t*>(property.data);
        }
        PostEvent(AudioEngineEvent::Type::StateChanged);
    }
}

void MpvAudioEngine::EventLoop(std::stop_token stopToken) {
    while (!stopToken.stop_requested()) {
        if (mpv_ == nullptr) {
            break;
        }
        mpv_event* event = api_.wait_event(mpv_, 200);
        if (event == nullptr || event->event_id == MPV_EVENT_NONE) {
            continue;
        }
        switch (event->event_id) {
            case MPV_EVENT_START_FILE:
                PostEvent(AudioEngineEvent::Type::StartFile);
                break;
            case MPV_EVENT_FILE_LOADED:
                PostEvent(AudioEngineEvent::Type::FileLoaded);
                break;
            case MPV_EVENT_END_FILE: {
                const auto* end = static_cast<mpv_event_end_file*>(event->data);
                PostEvent(AudioEngineEvent::Type::EndFile,
                          end != nullptr ? end->reason : 0);
                break;
            }
            case MPV_EVENT_COMMAND_REPLY:
                PostEvent(AudioEngineEvent::Type::CommandReply, 0, event->error,
                          event->reply_userdata);
                break;
            case MPV_EVENT_PROPERTY_CHANGE: {
                const auto* property = static_cast<mpv_event_property*>(event->data);
                if (property != nullptr) {
                    HandlePropertyChange(*property);
                }
                break;
            }
            case MPV_EVENT_SHUTDOWN:
                PostEvent(AudioEngineEvent::Type::Shutdown);
                return;
            default:
                break;
        }
    }
}

}  // namespace mediapeek
