#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mediapeek {

// 音频会话状态机。Empty 同时承担「libmpv 缺失」时的界面折叠态。
enum class AudioPlaybackState {
    Empty,
    Idle,
    Loading,
    Playing,
    Paused,
    Deleting,
    AwaitingDeleteConfirm,
    Error,
    OutputUnavailable,
};

// mpv 事件回投：事件线程只写原子缓存并 PostMessage，不触碰 UI 状态。
struct AudioEngineEvent {
    enum class Type {
        StartFile,
        FileLoaded,
        EndFile,
        CommandReply,
        StateChanged,
        Shutdown,
    };

    Type type = Type::StateChanged;
    // END_FILE 原因：0 EOF，2 STOP，4 ERROR（与 mpv end-file reason 对齐）。
    int reason = 0;
    int error = 0;
    uint64_t commandId = 0;
    uint64_t generation = 0;
};

// 播放内核接口：会话通过它下发命令，测试可注入假引擎。
// 所有方法都在 UI 线程调用，实现不得同步等待。
class AudioEngine {
public:
    virtual ~AudioEngine() = default;

    virtual bool Initialize(std::wstring& error) = 0;
    virtual void Shutdown() = 0;

    // 用给定顺序整表建立播放列表；autoplay 为 false 时建表后保持暂停，等待外部恢复。
    virtual bool SetPlaylist(const std::vector<std::wstring>& paths, size_t startIndex,
                             uint64_t commandId, uint64_t generation, bool autoplay) = 0;
    // 仅调整 mpv 播放列表顺序，不重新加载当前曲目；commandId 用于最终回复收敛。
    virtual bool ReorderPlaylist(const std::vector<size_t>& currentOrder,
                                 const std::vector<size_t>& targetOrder,
                                 uint64_t commandId) = 0;
    // 只切换播放列表位置，不改变 pause 属性；起播与暂停由调用方通过 SetPaused 显式控制。
    virtual bool PlayIndex(size_t index, uint64_t commandId) = 0;
    virtual bool RemoveIndex(size_t index, uint64_t commandId) = 0;
    // 在指定位置恢复被回滚的播放列表项，不打断当前曲目；commandId 用于回复收敛。
    virtual bool InsertIndex(size_t index, const std::wstring& path, uint64_t commandId) = 0;

    virtual void SetPaused(bool paused) = 0;
    virtual bool SeekAbsolute(double seconds, uint64_t commandId) = 0;
    virtual void SetVolume(double volume) = 0;
    virtual void SetMuted(bool muted) = 0;
    virtual void Stop() = 0;

    virtual bool paused() const = 0;
    virtual double position() const = 0;
    virtual double duration() const = 0;
    virtual bool eof() const = 0;
    virtual int64_t playlistPos() const = 0;
    virtual int64_t playlistCount() const = 0;
};

}  // namespace mediapeek
