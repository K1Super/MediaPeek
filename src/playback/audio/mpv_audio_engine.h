#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "domain/audio/audio_engine.h"
#include "foundation/mpv/mpv_api.h"

namespace mediapeek {

// 无渲染（vo=no）的 libmpv 播放核心：只负责音频解码与 WASAPI 输出。
// 事件线程只写原子缓存并回投事件；所有命令由 UI 线程下发，不阻塞等待。
class MpvAudioEngine : public AudioEngine {
public:
    MpvAudioEngine(HWND notifyWindow, UINT eventMessage);
    ~MpvAudioEngine() override;

    bool Initialize(std::wstring& error) override;
    void Shutdown() override;

    bool SetPlaylist(const std::vector<std::wstring>& paths, size_t startIndex,
                     uint64_t commandId, uint64_t generation, bool autoplay) override;
    bool ReorderPlaylist(const std::vector<size_t>& currentOrder,
                         const std::vector<size_t>& targetOrder, uint64_t commandId) override;
    bool PlayIndex(size_t index, uint64_t commandId) override;
    bool RemoveIndex(size_t index, uint64_t commandId) override;
    bool InsertIndex(size_t index, const std::wstring& path, uint64_t commandId) override;

    void SetPaused(bool paused) override;
    bool SeekAbsolute(double seconds, uint64_t commandId) override;
    void SetVolume(double volume) override;
    void SetMuted(bool muted) override;
    void Stop() override;

    bool paused() const override { return paused_.load(); }
    double position() const override { return position_.load(); }
    double duration() const override { return duration_.load(); }
    bool eof() const override { return eof_.load(); }
    int64_t playlistPos() const override { return playlistPos_.load(); }
    int64_t playlistCount() const override { return playlistCount_.load(); }

private:
    void EventLoop(std::stop_token stopToken);
    bool SendCommand(std::vector<std::string> args, uint64_t commandId = 0);
    void PostEvent(AudioEngineEvent::Type type, int reason = 0, int error = 0,
                   uint64_t commandId = 0);
    void HandlePropertyChange(const mpv_event_property& property);

    HWND notifyWindow_ = nullptr;
    UINT eventMessage_ = 0;
    MpvApi api_;
    mpv_handle* mpv_ = nullptr;
    std::jthread eventThread_;

    std::atomic<bool> initialized_{false};
    std::atomic<uint64_t> generation_{0};
    std::atomic<int64_t> playlistPos_{-1};
    std::atomic<int64_t> playlistCount_{0};
    std::atomic<double> position_{0.0};
    std::atomic<double> duration_{0.0};
    std::atomic<bool> eof_{false};
    std::atomic<bool> paused_{true};
    std::atomic<uint64_t> seekStartMs_{0};
};

}  // namespace mediapeek
