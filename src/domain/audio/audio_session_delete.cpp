#include <windows.h>

#include <utility>

#include "domain/audio/audio_session.h"

#include "domain/audio/audio_session_internal.h"

namespace mediapeek {
namespace {

constexpr uint64_t kUnloadTimeoutMs = 2000;
constexpr uint64_t kUnloadReadyDelayMs = 250;
constexpr uint64_t kDeleteTimeoutMs = 15000;

uint64_t NowMs() { return GetTickCount64(); }

}  // namespace

void AudioSession::OnDeleteResult(std::unique_ptr<DeleteResult> result) {
    if (!result || !pendingDelete_.active || result->token != pendingDelete_.token) {
        return;
    }
    if (result->needsPermanentConfirm) {
        awaitingConfirm_ = true;
        deletePhase_ = DeletePhase::AwaitingConfirm;
        if (pendingDelete_.affectsCurrent) {
            state_ = AudioPlaybackState::AwaitingDeleteConfirm;
            Notify(Event::StateChanged);
        }
        Notify(Event::DeleteConfirmRequested);
        return;
    }
    if (FAILED(result->hr) || result->aborted) {
        CancelDeleteAndRestore(L"无法删除文件");
        return;
    }
    if (pendingDelete_.affectsCurrent) {
        FinishDeleteSuccess();
    } else {
        FinishBackgroundDeleteSuccess();
    }
}

void AudioSession::BeginDeleteRequest() {
    if (!pendingDelete_.active || deletePhase_ != DeletePhase::Unloading ||
        awaitingConfirm_) {
        return;
    }
    // 用户显式选择永久删除时，句柄卸载完成后先二次确认，再交给系统删除。
    if (pendingDelete_.permanent && !pendingDelete_.confirmed) {
        awaitingConfirm_ = true;
        deletePhase_ = DeletePhase::AwaitingConfirm;
        if (pendingDelete_.affectsCurrent) {
            state_ = AudioPlaybackState::AwaitingDeleteConfirm;
            Notify(Event::StateChanged);
        }
        Notify(Event::DeleteConfirmRequested);
        return;
    }
    deletePhase_ = DeletePhase::Deleting;
    deleteDeadlineMs_ = NowMs() + kDeleteTimeoutMs;
    if (!deleteRequest_) {
        CancelDeleteAndRestore(L"无法删除文件");
        return;
    }
    deleteRequest_(pendingDelete_.token, pendingDelete_.path, pendingDelete_.permanent);
}

void AudioSession::FinishDeleteSuccess() {
    const uint64_t token = pendingDelete_.token;
    const bool wasPaused = pendingDelete_.wasPaused;
    queue_.CommitDelete(token);
    pendingDelete_ = PendingDelete{};
    deletePhase_ = DeletePhase::None;
    awaitingConfirm_ = false;
    errorText_.clear();
    Notify(Event::QueueChanged);
    if (queue_.empty()) {
        state_ = AudioPlaybackState::Empty;
        if (engine_) {
            engine_->Stop();
        }
        ++coverSerial_;
        coverPath_.clear();
        Notify(Event::CoverInvalidated);
        Notify(Event::StateChanged);
        return;
    }
    RebuildPlaylist(queue_.current_position(), !wasPaused);
    RequestCover();
    Notify(Event::TrackChanged);
    Notify(Event::StateChanged);
}

void AudioSession::FinishBackgroundDeleteSuccess() {
    const uint64_t token = pendingDelete_.token;
    queue_.CommitDelete(token);
    pendingDelete_ = PendingDelete{};
    deletePhase_ = DeletePhase::None;
    awaitingConfirm_ = false;
    errorText_.clear();
    CheckConvergence();
    Notify(Event::QueueChanged);
}

void AudioSession::CancelDeleteAndRestore(std::wstring statusText) {
    if (!pendingDelete_.active) {
        return;
    }
    const PendingDelete saved = pendingDelete_;
    const bool background = !saved.affectsCurrent;
    const bool livePlaybackState =
        state_ == AudioPlaybackState::Playing || state_ == AudioPlaybackState::Paused ||
        state_ == AudioPlaybackState::Idle;
    const bool engineAligned =
        engineAvailable_ && engine_ && livePlaybackState &&
        engine_->playlistCount() == static_cast<int64_t>(queue_.visible_count()) &&
        engine_->playlistPos() == static_cast<int64_t>(queue_.current_position());
    const double livePosition = enginePosition();
    const bool livePaused =
        state_ == AudioPlaybackState::Paused || state_ == AudioPlaybackState::Idle;
    queue_.RollbackDelete(saved.token);
    pendingDelete_ = PendingDelete{};
    deletePhase_ = DeletePhase::None;
    awaitingConfirm_ = false;
    Status(std::move(statusText), true);
    if (background) {
        if (engineAligned && engine_) {
            const uint64_t commandId = NextCommandId();
            if (engine_->InsertIndex(saved.mpvIndex, saved.path, commandId)) {
                sync_ = SyncState::Mutating;
                expectedCount_ = static_cast<int64_t>(queue_.visible_count());
                expectedPos_ = static_cast<int64_t>(queue_.current_position());
                syncDeadlineMs_ = NowMs() + audio_session_detail::kSeekTimeoutMs;
                restorePending_ = false;
                Notify(Event::QueueChanged);
                return;
            }
        }
        // 无法原位恢复播放列表时按当前实时状态重建，避免套用删除前旧曲目快照。
        restorePending_ = true;
        restorePosition_ = livePosition;
        restorePaused_ = livePaused;
        state_ = AudioPlaybackState::Loading;
        RebuildPlaylist(queue_.current_position(), false);
        Notify(Event::QueueChanged);
        Notify(Event::TrackChanged);
        Notify(Event::StateChanged);
        return;
    }
    restorePending_ = true;
    restorePosition_ = saved.position;
    restorePaused_ = saved.wasPaused;
    state_ = AudioPlaybackState::Loading;
    // 先以暂停态建表，等 StartFile 后按快照 seek 并恢复原播放/暂停状态。
    RebuildPlaylist(queue_.current_position(), false);
    Notify(Event::QueueChanged);
    Notify(Event::TrackChanged);
    Notify(Event::StateChanged);
}

void AudioSession::DeleteCurrent(bool permanent) {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm || pendingDelete_.active) {
        return;
    }
    if (queue_.current() == nullptr) {
        return;
    }
    BeginDeleteAt(queue_.current_position(), queue_.current_index(), permanent, true);
}

void AudioSession::DeleteQueuePosition(size_t position, bool permanent) {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm || pendingDelete_.active) {
        return;
    }
    const std::vector<size_t>& order = queue_.playback_order();
    if (position >= order.size()) {
        return;
    }
    const size_t trackIndex = order[position];
    BeginDeleteAt(position, trackIndex, permanent, trackIndex == queue_.current_index());
}

void AudioSession::BeginDeleteAt(size_t mpvIndex, size_t trackIndex, bool permanent,
                                 bool affectsCurrent) {
    const AudioTrackInfo* track = queue_.track_at(trackIndex);
    if (track == nullptr) {
        return;
    }
    if (!EnsureEngine()) {
        Status(engineError_, true);
        return;
    }
    PendingDelete snapshot;
    snapshot.trackIndex = trackIndex;
    snapshot.mpvIndex = mpvIndex;
    snapshot.position = enginePosition();
    snapshot.wasPaused =
        state_ == AudioPlaybackState::Paused || state_ == AudioPlaybackState::Idle;
    snapshot.permanent = permanent;
    snapshot.affectsCurrent = affectsCurrent;
    snapshot.path = track->path;
    const uint64_t token = queue_.MarkPendingDeleteAt(trackIndex);
    if (token == 0) {
        return;
    }
    snapshot.token = token;
    snapshot.active = true;
    pendingDelete_ = std::move(snapshot);
    deletePhase_ = DeletePhase::Unloading;
    awaitingConfirm_ = false;
    deleteDeadlineMs_ = NowMs() + kUnloadTimeoutMs;
    deleteReadyAtMs_ = NowMs() + kUnloadReadyDelayMs;
    errorText_.clear();
    sync_ = SyncState::Mutating;
    expectedCount_ = static_cast<int64_t>(queue_.visible_count());
    syncDeadlineMs_ = NowMs() + kUnloadTimeoutMs;
    if (affectsCurrent) {
        expectedPos_ = -1;
        state_ = AudioPlaybackState::Deleting;
        engine_->SetPaused(true);
    } else {
        expectedPos_ = static_cast<int64_t>(queue_.current_position());
    }
    const uint64_t commandId = NextCommandId();
    engine_->RemoveIndex(mpvIndex, commandId);
    Notify(Event::QueueChanged);
    if (affectsCurrent) {
        Notify(Event::StateChanged);
    }
}

void AudioSession::ConfirmPermanentDelete(bool confirm) {
    if (!awaitingConfirm_ || !pendingDelete_.active) {
        return;
    }
    if (!confirm) {
        CancelDeleteAndRestore(L"已取消删除");
        return;
    }
    awaitingConfirm_ = false;
    pendingDelete_.permanent = true;
    pendingDelete_.confirmed = true;
    deletePhase_ = DeletePhase::Deleting;
    deleteDeadlineMs_ = NowMs() + kDeleteTimeoutMs;
    if (pendingDelete_.affectsCurrent) {
        state_ = AudioPlaybackState::Deleting;
    }
    if (pendingDelete_.affectsCurrent) {
        Notify(Event::StateChanged);
    }
    if (!deleteRequest_) {
        CancelDeleteAndRestore(L"无法删除文件");
        return;
    }
    deleteRequest_(pendingDelete_.token, pendingDelete_.path, true);
}

}  // namespace mediapeek
