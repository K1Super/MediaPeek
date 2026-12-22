#include "domain/audio/audio_session.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "domain/audio/audio_session_internal.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/messages/app_messages.h"
#include "foundation/platform/path_utils.h"

namespace mediapeek {
namespace {
using namespace audio_session_detail;
}  // namespace

void AudioSession::NotifyPlaybackStarted() {
    if (startMeasureKind_ == StartMeasureKind::None) {
        return;
    }
    const double elapsedMs = static_cast<double>(NowMs() - startMeasureAtMs_);
    const char* metric = startMeasureKind_ == StartMeasureKind::Open
                             ? "audio_open_to_playing_ms"
                             : "audio_switch_to_playing_ms";
    PerfLogEvent(metric, elapsedMs);
    PerfRecordSample(metric, elapsedMs);
    ResetStartMeasurement();
}

void AudioSession::OnEngineEvent(std::unique_ptr<AudioEngineEvent> event) {
    if (!event || !engine_ || event->generation != generation_) {
        return;
    }
    switch (event->type) {
        case AudioEngineEvent::Type::StartFile: {
            if (state_ == AudioPlaybackState::Deleting ||
                state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
                return;
            }
            rebuildAttempted_ = false;
            sync_ = SyncState::Synced;
            expectedCount_ = -1;
            expectedPos_ = -1;
            errorText_.clear();
            if (restorePending_) {
                ApplyRestoreAfterLoad();
                return;
            }
            if (pauseWhenStarted_) {
                engine_->SetPaused(true);
                pauseWhenStarted_ = false;
                state_ = AudioPlaybackState::Paused;
            } else {
                engine_->SetPaused(false);
                state_ = AudioPlaybackState::Playing;
            }
            NotifyPlaybackStarted();
            Notify(Event::StateChanged);
            break;
        }
        case AudioEngineEvent::Type::FileLoaded:
            // 文件成功打开后连续失败链条已经中断。
            consecutiveFailures_ = 0;
            break;
        case AudioEngineEvent::Type::EndFile: {
            if (deletePhase_ == DeletePhase::Unloading && pendingDelete_.active &&
                pendingDelete_.affectsCurrent &&
                state_ == AudioPlaybackState::Deleting) {
                BeginDeleteRequest();
                return;
            }
            if (state_ == AudioPlaybackState::Deleting ||
                state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
                return;
            }
            if (event->reason == kEndFileStop || event->reason == kEndFileQuit) {
                return;
            }
            if (event->reason == kEndFileError) {
                HandlePlaybackFailure();
                return;
            }
            HandleTrackEnded();
            break;
        }
        case AudioEngineEvent::Type::CommandReply: {
            if (event->error != 0) {
                if (event->commandId == buildCommandId_ && buildCommandId_ != 0) {
                    if (!rebuildAttempted_) {
                        rebuildAttempted_ = true;
                        RebuildPlaylist(queue_.current_position(), !pauseWhenStarted_);
                    } else {
                        SetError(L"播放列表初始化失败");
                    }
                } else if (event->commandId == reorderCommandId_ &&
                           reorderCommandId_ != 0) {
                    reorderCommandId_ = 0;
                    RebuildAfterSyncFailure();
                } else if (event->commandId == seekCommandId_) {
                    seekCommandId_ = 0;
                    Status(L"跳转失败", true);
                }
                return;
            }
            if (event->commandId == buildCommandId_) {
                sync_ = SyncState::Settling;
                CheckConvergence();
            } else if (event->commandId == reorderCommandId_ &&
                       reorderCommandId_ != 0) {
                reorderCommandId_ = 0;
                if (sync_ != SyncState::Synced) {
                    sync_ = SyncState::Settling;
                    CheckConvergence();
                }
            } else if (event->commandId == seekCommandId_) {
                seekCommandId_ = 0;
            }
            break;
        }
        case AudioEngineEvent::Type::StateChanged:
            CheckConvergence();
            break;
        case AudioEngineEvent::Type::Shutdown:
            engineAvailable_ = false;
            engineError_ = L"音乐播放核心已停止";
            SetError(engineError_);
            break;
    }
}

void AudioSession::StartCurrent() {
    if (queue_.empty()) {
        ResetStartMeasurement();
        state_ = AudioPlaybackState::Empty;
        Notify(Event::StateChanged);
        return;
    }
    if (!EnsureEngine()) {
        ResetStartMeasurement();
        errorText_ = engineError_;
        state_ = AudioPlaybackState::Empty;
        Status(engineError_, true);
        Notify(Event::StateChanged);
        return;
    }
    const size_t position = queue_.current_position();
    state_ = AudioPlaybackState::Loading;
    errorText_.clear();
    pauseWhenStarted_ = false;
    RequestCover();
    const int64_t count = engine_->playlistCount();
    // 播放列表内容与顺序未变时只下发位置切换，避免整表重建打断同参数无缝衔接。
    if (sync_ == SyncState::Synced &&
        count == static_cast<int64_t>(queue_.visible_count())) {
        if (engine_->playlistPos() == static_cast<int64_t>(position)) {
            // 同一曲目（重试、暂停后重播、重复打开当前文件）：seek 0 后直接播放。
            engine_->SeekAbsolute(0.0, NextCommandId());
            engine_->SetPaused(false);
            state_ = AudioPlaybackState::Playing;
            NotifyPlaybackStarted();
            Notify(Event::TrackChanged);
            Notify(Event::StateChanged);
            return;
        }
        const uint64_t commandId = NextCommandId();
        if (!engine_->PlayIndex(position, commandId)) {
            RebuildPlaylist(position, true);
        } else {
            engine_->SetPaused(false);
            sync_ = SyncState::Mutating;
            expectedCount_ = static_cast<int64_t>(queue_.visible_count());
            expectedPos_ = static_cast<int64_t>(position);
            syncDeadlineMs_ = NowMs() + kSeekTimeoutMs;
        }
    } else {
        RebuildPlaylist(position, true);
    }
    Notify(Event::TrackChanged);
    Notify(Event::StateChanged);
}

void AudioSession::RebuildPlaylist(size_t startPosition, bool autoplay) {
    if (!EnsureEngine()) {
        errorText_ = engineError_;
        state_ = AudioPlaybackState::Empty;
        Notify(Event::StateChanged);
        return;
    }
    std::vector<std::wstring> paths;
    paths.reserve(queue_.visible_count());
    for (const size_t index : queue_.playback_order()) {
        const AudioTrackInfo* track = queue_.track_at(index);
        if (track != nullptr) {
            paths.push_back(track->path);
        }
    }
    if (paths.empty()) {
        state_ = AudioPlaybackState::Empty;
        Notify(Event::StateChanged);
        return;
    }
    const size_t start = std::min(startPosition, paths.size() - 1);
    sync_ = SyncState::Building;
    expectedCount_ = static_cast<int64_t>(paths.size());
    expectedPos_ = static_cast<int64_t>(start);
    buildCommandId_ = NextCommandId();
    syncDeadlineMs_ = NowMs() + kBuildTimeoutMs;
    state_ = AudioPlaybackState::Loading;
    pauseWhenStarted_ = !autoplay;
    reorderCommandId_ = 0;
    if (!engine_->SetPlaylist(paths, start, buildCommandId_, generation_, autoplay)) {
        SetError(L"播放列表初始化失败");
        return;
    }
    Notify(Event::StateChanged);
}

void AudioSession::RebuildAfterSyncFailure() {
    const AudioPlaybackState prior = state_;
    if (prior == AudioPlaybackState::Playing || prior == AudioPlaybackState::Paused ||
        prior == AudioPlaybackState::Idle) {
        restorePending_ = true;
        restorePosition_ = enginePosition();
        restorePaused_ =
            prior == AudioPlaybackState::Paused || prior == AudioPlaybackState::Idle;
        RebuildPlaylist(queue_.current_position(), false);
        return;
    }
    RebuildPlaylist(queue_.current_position(), !pauseWhenStarted_);
}

void AudioSession::SetOpenError(std::wstring text) {
    ResetStartMeasurement();
    ++generation_;
    ++coverSerial_;
    coverPath_.clear();
    directory_.clear();
    targetPath_.clear();
    queue_.Clear();
    pendingDelete_ = PendingDelete{};
    deletePhase_ = DeletePhase::None;
    awaitingConfirm_ = false;
    restorePending_ = false;
    consecutiveFailures_ = 0;
    pauseWhenStarted_ = false;
    seekCommandId_ = 0;
    reorderCommandId_ = 0;
    sync_ = SyncState::Synced;
    expectedPos_ = -1;
    expectedCount_ = -1;
    rebuildAttempted_ = false;
    errorText_ = std::move(text);
    if (engine_) {
        engine_->Stop();
    }
    state_ = AudioPlaybackState::Error;
    Status(errorText_, true);
    Notify(Event::QueueChanged);
    Notify(Event::CoverInvalidated);
    Notify(Event::StateChanged);
}

void AudioSession::RequestCover() {
    const AudioTrackInfo* track = current_track();
    ++coverSerial_;
    coverPath_.clear();
    Notify(Event::CoverInvalidated);
    if (track == nullptr) {
        return;
    }
    coverPath_ = track->path;
    if (coverRequest_) {
        coverRequest_(coverPath_, coverSerial_);
    }
}

void AudioSession::RefreshCover() {
    if (!has_track()) {
        return;
    }
    RequestCover();
}

void AudioSession::HandleTrackEnded() {
    if (queue_.empty()) {
        state_ = AudioPlaybackState::Empty;
        Notify(Event::StateChanged);
        return;
    }
    const size_t previousPosition = queue_.current_position();
    const size_t previousCount = queue_.visible_count();
    const AudioAutoAdvance advance = queue_.OnTrackEnded();
    switch (advance) {
        case AudioAutoAdvance::Stop:
            state_ = AudioPlaybackState::Idle;
            if (engine_) {
                engine_->SetPaused(true);
            }
            Notify(Event::StateChanged);
            break;
        case AudioAutoAdvance::RepeatCurrent: {
            if (!engine_) {
                break;
            }
            const size_t position = queue_.current_position();
            // 先显式回到当前曲，再 seek 0；这样即使 mpv 已自动前进也能回到本曲。
            engine_->PlayIndex(position, NextCommandId());
            engine_->SeekAbsolute(0.0, NextCommandId());
            engine_->SetPaused(false);
            state_ = AudioPlaybackState::Playing;
            Notify(Event::StateChanged);
            break;
        }
        case AudioAutoAdvance::PlayNext:
            // 顺序内部相邻曲目由 mpv 连续解码自动前进，应用只同步队列与界面。
            if (previousCount > 0 && previousPosition + 1 < previousCount) {
                state_ = AudioPlaybackState::Loading;
                sync_ = SyncState::Synced;
                expectedCount_ = -1;
                expectedPos_ = -1;
                RequestCover();
                Notify(Event::TrackChanged);
                Notify(Event::StateChanged);
            } else {
                StartCurrent();
            }
            break;
        case AudioAutoAdvance::ReshuffleAndRestart:
            RebuildPlaylist(queue_.current_position(), true);
            RequestCover();
            Notify(Event::TrackChanged);
            break;
    }
}

void AudioSession::HandlePlaybackFailure() {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
        return;
    }
    ++consecutiveFailures_;
    const AudioTrackInfo* track = queue_.current();
    const std::wstring fileName = track != nullptr ? track->fileName : std::wstring();
    if (outputProbe_ && !outputProbe_()) {
        state_ = AudioPlaybackState::OutputUnavailable;
        errorText_ = L"没有可用的音频输出设备";
        Status(errorText_, true);
        Notify(Event::StateChanged);
        return;
    }
    if (consecutiveFailures_ >= kMaxConsecutiveFailures) {
        SetError(L"连续 3 首无法播放");
        return;
    }
    if (queue_.NextManual()) {
        StartCurrent();
        return;
    }
    const std::wstring path = track != nullptr ? track->path : std::wstring();
    const DWORD attributes = path.empty() ? INVALID_FILE_ATTRIBUTES
                                          : GetFileAttributesW(path.c_str());
    SetError(attributes == INVALID_FILE_ATTRIBUTES
                 ? L"无法打开：" + fileName
                 : L"无法解码此音频");
}

void AudioSession::CheckConvergence() {
    if (sync_ == SyncState::Synced || !engine_) {
        return;
    }
    const int64_t count = engine_->playlistCount();
    const int64_t position = engine_->playlistPos();
    if (expectedCount_ >= 0 && count != expectedCount_) {
        return;
    }
    if (expectedPos_ >= 0 && position != expectedPos_) {
        return;
    }
    sync_ = SyncState::Synced;
    expectedCount_ = -1;
    expectedPos_ = -1;
}

void AudioSession::ApplyRestoreAfterLoad() {
    restorePending_ = false;
    pauseWhenStarted_ = false;
    ResetStartMeasurement();
    if (!engine_) {
        return;
    }
    const uint64_t commandId = NextCommandId();
    engine_->SeekAbsolute(std::max(0.0, restorePosition_), commandId);
    engine_->SetPaused(restorePaused_);
    state_ = restorePaused_ ? AudioPlaybackState::Paused : AudioPlaybackState::Playing;
    Notify(Event::StateChanged);
}

}  // namespace mediapeek
