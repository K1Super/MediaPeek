#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "domain/audio/audio_engine.h"
#include "domain/audio/audio_queue.h"
#include "domain/audio/audio_scan.h"
#include "foundation/shell/delete_service.h"

namespace mediapeek {

// 音频会话：队列、播放状态机、命令账本、删除事务与错误映射。
// 全部在 UI 线程执行；扫描与封面由外部服务完成并通过消息回投。
class AudioSession {
public:
    enum class Event {
        StateChanged,
        TrackChanged,
        QueueChanged,
        DeleteConfirmRequested,
        CoverInvalidated,
    };

    using StatusCallback = std::function<void(std::wstring, bool)>;
    using NotifyCallback = std::function<void(Event)>;
    using ScanRequest =
        std::function<void(const std::wstring& directory, const std::wstring& targetPath,
                           uint64_t generation)>;
    using CoverRequest = std::function<void(const std::wstring& path, uint64_t serial)>;
    using DeleteRequest =
        std::function<void(uint64_t token, const std::wstring& path, bool permanent)>;
    using OutputProbe = std::function<bool()>;

    AudioSession(HWND notifyWindow, std::unique_ptr<AudioEngine> engine);
    ~AudioSession();

    AudioSession(const AudioSession&) = delete;
    AudioSession& operator=(const AudioSession&) = delete;

    void Initialize(StatusCallback statusCallback, NotifyCallback notifyCallback);
    void SetScanRequest(ScanRequest request) { scanRequest_ = std::move(request); }
    void SetCoverRequest(CoverRequest request) { coverRequest_ = std::move(request); }
    void SetDeleteRequest(DeleteRequest request) { deleteRequest_ = std::move(request); }
    void SetOutputProbe(OutputProbe probe) { outputProbe_ = std::move(probe); }

    void Shutdown();
    // 跨线程消息：扫描批次、标签批次、引擎事件与删除结果。
    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void OpenPath(const std::wstring& path);
    void OpenDirectory(const std::wstring& directory, const std::wstring& targetPath = {});
    void TogglePlayPause();
    void Play();
    void Pause();
    void Next();
    void Previous();
    // 滚轮合并后的多步导航：只加载最终目标，不逐首加载中间项。
    void Skip(int steps);
    void SeekToFraction(double ratio);
    void SeekRelative(double seconds);
    void SetVolume(double volume);
    void AdjustVolume(double delta);
    void ToggleMute();
    void CycleRepeatMode();
    void ToggleShuffle();
    void DeleteCurrent(bool permanent);
    // 队列面板按可见行下标播放或删除；删除非当前曲不打断当前播放。
    void PlayQueuePosition(size_t position);
    void DeleteQueuePosition(size_t position, bool permanent);
    bool has_pending_delete() const { return pendingDelete_.active; }
    void ConfirmPermanentDelete(bool confirm);
    void StopPlayback();
    void Retry();
    // 打开视频时暂停音乐；不改变当前曲目与队列。
    void PauseForVideo();
    // UI 定时器节拍：命令超时、删除卸载超时与跳转超时。
    void Tick();

    // 图形设备恢复后重新请求当前曲目封面；无曲目时不做事。
    void RefreshCover();
    bool engine_available() const { return engineAvailable_; }
    const std::wstring& engine_error() const { return engineError_; }
    AudioPlaybackState state() const { return state_; }
    bool has_track() const { return queue_.current_display() != nullptr; }
    const AudioTrackInfo* current_track() const { return queue_.current_display(); }
    const AudioQueue& queue() const { return queue_; }
    const std::wstring& current_path() const;
    const std::wstring& error_text() const { return errorText_; }
    double position() const { return enginePosition(); }
    double duration() const;
    double volume() const { return volume_; }
    bool muted() const { return muted_; }
    AudioRepeatMode repeat_mode() const { return queue_.repeat_mode(); }
    bool shuffle() const { return queue_.shuffle(); }
    size_t visible_ordinal() const { return queue_.visible_ordinal(); }
    size_t visible_count() const { return queue_.visible_count(); }
    uint64_t generation() const { return generation_; }
    uint64_t cover_serial() const { return coverSerial_; }
    // 封面结果必须同时匹配当前请求序号，过期结果直接丢弃。
    bool AcceptsCover(uint64_t serial) const {
        return serial != 0 && serial == coverSerial_;
    }
    bool playing() const { return state_ == AudioPlaybackState::Playing; }
    bool paused() const { return state_ == AudioPlaybackState::Paused; }
    bool loading() const { return state_ == AudioPlaybackState::Loading; }
    // 边界禁用：Off 模式首/末曲不可再前后移动；循环模式恒可用。
    bool can_go_next() const;
    bool can_go_previous() const;

private:
    enum class SyncState {
        Synced,
        Building,
        Settling,
        Mutating,
    };

    enum class DeletePhase {
        None,
        Unloading,
        AwaitingConfirm,
        Deleting,
    };

    enum class StartMeasureKind {
        None,
        Open,
        Switch,
    };

    void BeginStartMeasurement(StartMeasureKind kind);
    void ResetStartMeasurement();
    void NotifyPlaybackStarted();

    struct PendingDelete {
        bool active = false;
        uint64_t token = 0;
        size_t trackIndex = 0;
        size_t mpvIndex = 0;
        double position = 0.0;
        bool wasPaused = false;
        bool permanent = false;
        bool confirmed = false;
        bool affectsCurrent = true;
        std::wstring path;
    };

    bool EnsureEngine();
    void SetError(std::wstring text);
    void Notify(Event event);
    void Status(std::wstring text, bool error);
    uint64_t NextCommandId() { return nextCommandId_++; }
    double enginePosition() const;
    double engineDuration() const;

    void OnScanBatch(std::unique_ptr<AudioScanBatch> batch);
    void OnTagBatch(std::unique_ptr<AudioTagBatch> batch);
    void OnEngineEvent(std::unique_ptr<AudioEngineEvent> event);
    void OnDeleteResult(std::unique_ptr<DeleteResult> result);

    void StartCurrent();
    void RebuildPlaylist(size_t startPosition, bool autoplay);
    void RebuildAfterSyncFailure();
    void SetOpenError(std::wstring text);
    void RequestCover();
    void HandleTrackEnded();
    void HandlePlaybackFailure();
    void CheckConvergence();
    void BeginDeleteRequest();
    void BeginDeleteAt(size_t mpvIndex, size_t trackIndex, bool permanent, bool affectsCurrent);
    void CancelDeleteAndRestore(std::wstring statusText);
    void FinishDeleteSuccess();
    void FinishBackgroundDeleteSuccess();
    void ApplyRestoreAfterLoad();

    HWND notifyWindow_ = nullptr;
    std::unique_ptr<AudioEngine> engine_;
    AudioQueue queue_;
    AudioPlaybackState state_ = AudioPlaybackState::Empty;
    std::wstring directory_;
    std::wstring targetPath_;
    std::wstring errorText_;
    std::wstring engineError_;
    bool engineInitialized_ = false;
    bool engineAvailable_ = false;
    bool initialized_ = false;
    uint64_t generation_ = 0;
    uint64_t coverSerial_ = 0;
    std::wstring coverPath_;
    int consecutiveFailures_ = 0;
    bool pauseWhenStarted_ = false;
    double volume_ = 100.0;
    bool muted_ = false;

    SyncState sync_ = SyncState::Synced;
    int64_t expectedPos_ = -1;
    int64_t expectedCount_ = -1;
    uint64_t syncDeadlineMs_ = 0;
    uint64_t buildCommandId_ = 0;
    uint64_t reorderCommandId_ = 0;
    bool rebuildAttempted_ = false;
    uint64_t nextCommandId_ = 1;

    uint64_t seekCommandId_ = 0;
    uint64_t seekDeadlineMs_ = 0;

    bool restorePending_ = false;
    double restorePosition_ = 0.0;
    bool restorePaused_ = true;

    PendingDelete pendingDelete_;
    DeletePhase deletePhase_ = DeletePhase::None;
    bool awaitingConfirm_ = false;
    uint64_t deleteDeadlineMs_ = 0;
    uint64_t deleteReadyAtMs_ = 0;
    StartMeasureKind startMeasureKind_ = StartMeasureKind::None;
    uint64_t startMeasureAtMs_ = 0;

    StatusCallback statusCallback_;
    NotifyCallback notifyCallback_;
    ScanRequest scanRequest_;
    CoverRequest coverRequest_;
    DeleteRequest deleteRequest_;
    OutputProbe outputProbe_;
};

}  // namespace mediapeek
