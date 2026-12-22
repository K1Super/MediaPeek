#include "domain/audio/audio_session.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "domain/audio/audio_session_internal.h"
#include "foundation/messages/app_messages.h"
#include "foundation/platform/path_utils.h"

namespace mediapeek {
namespace {

using namespace audio_session_detail;

std::wstring FileNameOf(const std::wstring& path) { return GetFileName(path); }

bool IsReadableFile(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(file);
    return true;
}

}  // namespace

AudioSession::AudioSession(HWND notifyWindow, std::unique_ptr<AudioEngine> engine)
    : notifyWindow_(notifyWindow), engine_(std::move(engine)) {}

AudioSession::~AudioSession() { Shutdown(); }

void AudioSession::Initialize(StatusCallback statusCallback, NotifyCallback notifyCallback) {
    statusCallback_ = std::move(statusCallback);
    notifyCallback_ = std::move(notifyCallback);
    initialized_ = true;
}

void AudioSession::Shutdown() {
    initialized_ = false;
    if (engine_) {
        engine_->Shutdown();
    }
    engineInitialized_ = false;
    engineAvailable_ = false;
}

bool AudioSession::EnsureEngine() {
    if (engineInitialized_) {
        return engineAvailable_;
    }
    engineInitialized_ = true;
    if (!engine_) {
        engineAvailable_ = false;
        engineError_ = L"音乐播放不可用：缺少 libmpv-2.dll";
        return false;
    }
    std::wstring error;
    if (!engine_->Initialize(error)) {
        engineAvailable_ = false;
        engineError_ = error.empty() ? L"音乐播放不可用：缺少 libmpv-2.dll" : error;
        return false;
    }
    engineAvailable_ = true;
    engineError_.clear();
    engine_->SetVolume(volume_);
    engine_->SetMuted(muted_);
    return true;
}

void AudioSession::BeginStartMeasurement(StartMeasureKind kind) {
    startMeasureKind_ = kind;
    startMeasureAtMs_ = NowMs();
}

void AudioSession::ResetStartMeasurement() {
    startMeasureKind_ = StartMeasureKind::None;
    startMeasureAtMs_ = 0;
}

void AudioSession::SetError(std::wstring text) {
    ResetStartMeasurement();
    errorText_ = std::move(text);
    state_ = AudioPlaybackState::Error;
    Status(errorText_, true);
    Notify(Event::StateChanged);
}

void AudioSession::Notify(Event event) {
    if (notifyCallback_) {
        notifyCallback_(event);
    }
}

void AudioSession::Status(std::wstring text, bool error) {
    if (statusCallback_) {
        statusCallback_(std::move(text), error);
    }
}

const std::wstring& AudioSession::current_path() const {
    static const std::wstring empty;
    const AudioTrackInfo* track = current_track();
    return track != nullptr ? track->path : empty;
}

double AudioSession::enginePosition() const {
    if (!engineAvailable_ || !engineInitialized_) {
        return 0.0;
    }
    // Idle（队列非空）以当前曲起点展示：重播语义是 seek 0，不沿用 EOF 位置。
    if (state_ == AudioPlaybackState::Idle) {
        return 0.0;
    }
    const double position = engine_->position();
    return std::isfinite(position) && position > 0.0 ? position : 0.0;
}

double AudioSession::engineDuration() const {
    if (engineAvailable_ && engineInitialized_) {
        const double duration = engine_->duration();
        if (std::isfinite(duration) && duration > 0.0) {
            return duration;
        }
    }
    const AudioTrackInfo* track = queue_.current();
    return track != nullptr ? track->durationSeconds : 0.0;
}

double AudioSession::duration() const { return engineDuration(); }

bool AudioSession::can_go_next() const {
    if (queue_.empty()) {
        return false;
    }
    if (queue_.repeat_mode() != AudioRepeatMode::Off) {
        return true;
    }
    return queue_.current_position() + 1 < queue_.visible_count();
}

bool AudioSession::can_go_previous() const {
    if (queue_.empty()) {
        return false;
    }
    if (queue_.repeat_mode() != AudioRepeatMode::Off) {
        return true;
    }
    return queue_.current_position() > 0;
}

void AudioSession::OpenPath(const std::wstring& path) {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
        Status(L"正在删除，请稍候", false);
        return;
    }
    const std::wstring normalized = NormalizePath(path);
    if (normalized.empty()) {
        Status(L"路径无效", true);
        return;
    }
    if (IsDirectory(normalized)) {
        OpenDirectory(normalized, {});
        return;
    }
    if (ClassifyMediaExtension(normalized) != MediaKind::Audio) {
        Status(L"不支持的文件类型", true);
        return;
    }
    if (!IsReadableFile(normalized)) {
        SetOpenError(L"无法打开：" + FileNameOf(normalized));
        return;
    }
    BeginStartMeasurement(StartMeasureKind::Open);
    OpenDirectory(GetParentDirectory(normalized), normalized);
}

void AudioSession::OpenDirectory(const std::wstring& directory, const std::wstring& targetPath) {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
        Status(L"正在删除，请稍候", false);
        return;
    }
    const std::wstring normalized = NormalizePath(directory);
    if (normalized.empty()) {
        Status(L"路径无效", true);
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
    // 同一目录重复打开复用队列：当前曲目已在播放时不做任何打断。
    if (normalized == directory_ && !queue_.empty()) {
        if (!targetPath.empty() && queue_.SetCurrentPath(targetPath)) {
            BeginStartMeasurement(StartMeasureKind::Switch);
            StartCurrent();
            return;
        }
        if (state_ == AudioPlaybackState::Paused || state_ == AudioPlaybackState::Idle) {
            Play();
        }
        return;
    }

    BeginStartMeasurement(StartMeasureKind::Open);
    ++generation_;
    ++coverSerial_;
    coverPath_.clear();
    directory_ = normalized;
    targetPath_ = targetPath;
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
    errorText_.clear();
    engine_->Stop();
    state_ = AudioPlaybackState::Loading;
    Notify(Event::QueueChanged);
    Notify(Event::StateChanged);
    Notify(Event::CoverInvalidated);
    if (targetPath_.empty()) {
        Status(L"正在读取音乐文件夹", false);
    }
    if (scanRequest_) {
        scanRequest_(normalized, targetPath_, generation_);
    }
}

bool AudioSession::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    switch (message) {
        case WM_APP_AUDIO_SCAN_BATCH: {
            std::unique_ptr<AudioScanBatch> batch(
                reinterpret_cast<AudioScanBatch*>(lParam));
            OnScanBatch(std::move(batch));
            return true;
        }
        case WM_APP_AUDIO_SCAN_DONE: {
            std::unique_ptr<AudioScanDone> done(reinterpret_cast<AudioScanDone*>(lParam));
            (void)done;
            return true;
        }
        case WM_APP_AUDIO_TAGS_BATCH: {
            std::unique_ptr<AudioTagBatch> batch(
                reinterpret_cast<AudioTagBatch*>(lParam));
            OnTagBatch(std::move(batch));
            return true;
        }
        case WM_APP_AUDIO_ENGINE_EVENT: {
            std::unique_ptr<AudioEngineEvent> event(
                reinterpret_cast<AudioEngineEvent*>(lParam));
            OnEngineEvent(std::move(event));
            return true;
        }
        case WM_APP_AUDIO_DELETE_RESULT: {
            std::unique_ptr<DeleteResult> result(reinterpret_cast<DeleteResult*>(lParam));
            OnDeleteResult(std::move(result));
            return true;
        }
        default:
            return false;
    }
}

void AudioSession::OnScanBatch(std::unique_ptr<AudioScanBatch> batch) {
    if (!batch || batch->generation != generation_ || batch->directory != directory_) {
        return;
    }
    if (batch->tracks.empty()) {
        ResetStartMeasurement();
        queue_.Clear();
        state_ = AudioPlaybackState::Empty;
        errorText_.clear();
        ++coverSerial_;
        coverPath_.clear();
        Status(L"文件夹中没有可播放的音乐", false);
        Notify(Event::QueueChanged);
        Notify(Event::CoverInvalidated);
        Notify(Event::StateChanged);
        return;
    }
    const bool hasTarget = !batch->targetPath.empty();
    const std::wstring targetPath = batch->targetPath;
    queue_.SetTracks(std::move(batch->tracks), targetPath);
    if (hasTarget && queue_.IndexOfPath(targetPath) >= queue_.track_count()) {
        SetOpenError(L"无法打开：" + FileNameOf(targetPath));
        return;
    }
    if (batch->truncated) {
        Status(L"曲目过多，仅加载前 5000 首", false);
    }
    Notify(Event::QueueChanged);
    RebuildPlaylist(queue_.current_position(), true);
    RequestCover();
    Notify(Event::TrackChanged);
}

void AudioSession::OnTagBatch(std::unique_ptr<AudioTagBatch> batch) {
    if (!batch || batch->generation != generation_ || batch->directory != directory_) {
        return;
    }
    bool currentChanged = false;
    bool anyChanged = false;
    const size_t currentIndex = queue_.current_index();
    for (AudioTagUpdate& update : batch->updates) {
        // 删除会前移曲目下标；有路径时按稳定路径定位，避免元数据串位。
        const size_t index =
            update.path.empty() ? update.index : queue_.IndexOfPath(update.path);
        if (index >= queue_.track_count()) {
            continue;
        }
        queue_.UpdateTrackInfo(index, std::move(update.tags), update.codec,
                               update.durationSeconds);
        anyChanged = true;
        if (index == currentIndex) {
            currentChanged = true;
        }
    }
    if (currentChanged) {
        Notify(Event::TrackChanged);
    } else if (anyChanged) {
        Notify(Event::QueueChanged);
    }
}


void AudioSession::TogglePlayPause() {
    switch (state_) {
        case AudioPlaybackState::Playing:
            Pause();
            break;
        case AudioPlaybackState::Paused:
        case AudioPlaybackState::Idle:
            Play();
            break;
        case AudioPlaybackState::Loading:
            // 加载中的按键只表达起播后的暂停意图，不打断加载；再次按下取反。
            pauseWhenStarted_ = !pauseWhenStarted_;
            if (!pauseWhenStarted_ && engineAvailable_ && engine_) {
                engine_->SetPaused(false);
            }
            break;
        case AudioPlaybackState::Error:
        case AudioPlaybackState::OutputUnavailable:
            Retry();
            break;
        default:
            break;
    }
}

void AudioSession::Play() {
    switch (state_) {
        case AudioPlaybackState::Idle: {
            if (queue_.current() == nullptr || !EnsureEngine()) {
                return;
            }
            const uint64_t commandId = NextCommandId();
            engine_->SeekAbsolute(0.0, commandId);
            engine_->SetPaused(false);
            state_ = AudioPlaybackState::Playing;
            Notify(Event::StateChanged);
            break;
        }
        case AudioPlaybackState::Paused:
            if (!EnsureEngine()) {
                return;
            }
            engine_->SetPaused(false);
            state_ = AudioPlaybackState::Playing;
            Notify(Event::StateChanged);
            break;
        case AudioPlaybackState::Loading:
            pauseWhenStarted_ = false;
            if (engineAvailable_ && engine_) {
                engine_->SetPaused(false);
            }
            break;
        case AudioPlaybackState::Error:
        case AudioPlaybackState::OutputUnavailable:
            Retry();
            break;
        default:
            break;
    }
}

void AudioSession::Pause() {
    if (state_ == AudioPlaybackState::Playing && engine_) {
        engine_->SetPaused(true);
        state_ = AudioPlaybackState::Paused;
        Notify(Event::StateChanged);
    } else if (state_ == AudioPlaybackState::Loading) {
        pauseWhenStarted_ = true;
    }
}

void AudioSession::PauseForVideo() {
    if (state_ == AudioPlaybackState::Playing) {
        Pause();
    } else if (state_ == AudioPlaybackState::Loading) {
        pauseWhenStarted_ = true;
    }
}

void AudioSession::PlayQueuePosition(size_t position) {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm || pendingDelete_.active) {
        return;
    }
    const std::vector<size_t>& order = queue_.playback_order();
    if (position >= order.size()) {
        return;
    }
    if (!queue_.SetCurrentIndex(order[position])) {
        return;
    }
    consecutiveFailures_ = 0;
    BeginStartMeasurement(StartMeasureKind::Switch);
    StartCurrent();
}

void AudioSession::StopPlayback() {
    if (state_ == AudioPlaybackState::Playing || state_ == AudioPlaybackState::Paused) {
        if (engine_) {
            engine_->SetPaused(true);
            engine_->SeekAbsolute(0.0, NextCommandId());
        }
        pauseWhenStarted_ = false;
        state_ = AudioPlaybackState::Idle;
        Notify(Event::StateChanged);
        return;
    }
    if (state_ == AudioPlaybackState::Loading) {
        pauseWhenStarted_ = true;
    }
}

void AudioSession::Next() {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
        return;
    }
    if (queue_.NextManual()) {
        consecutiveFailures_ = 0;
        BeginStartMeasurement(StartMeasureKind::Switch);
        StartCurrent();
    }
}

void AudioSession::Previous() {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
        return;
    }
    if (queue_.PreviousManual()) {
        consecutiveFailures_ = 0;
        BeginStartMeasurement(StartMeasureKind::Switch);
        StartCurrent();
    }
}

void AudioSession::Skip(int steps) {
    if (steps == 0 || state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm) {
        return;
    }
    bool moved = false;
    if (steps > 0) {
        for (int index = 0; index < steps; ++index) {
            if (!queue_.NextManual()) {
                break;
            }
            moved = true;
        }
    } else {
        for (int index = 0; index < -steps; ++index) {
            if (!queue_.PreviousManual()) {
                break;
            }
            moved = true;
        }
    }
    if (moved) {
        consecutiveFailures_ = 0;
        BeginStartMeasurement(StartMeasureKind::Switch);
        StartCurrent();
    }
}

void AudioSession::SeekToFraction(double ratio) {
    if (queue_.current() == nullptr) {
        return;
    }
    if (state_ != AudioPlaybackState::Playing && state_ != AudioPlaybackState::Paused &&
        state_ != AudioPlaybackState::Idle) {
        return;
    }
    const double duration = engineDuration();
    if (!(duration > 0.0)) {
        return;
    }
    const double clamped = std::clamp(ratio, 0.0, 1.0);
    const uint64_t commandId = NextCommandId();
    if (EnsureEngine() && engine_->SeekAbsolute(clamped * duration, commandId)) {
        seekCommandId_ = commandId;
        seekDeadlineMs_ = NowMs() + kSeekTimeoutMs;
    }
    if (state_ == AudioPlaybackState::Idle) {
        engine_->SetPaused(false);
        state_ = AudioPlaybackState::Playing;
    }
    Notify(Event::StateChanged);
}

void AudioSession::SeekRelative(double seconds) {
    const double duration = engineDuration();
    if (!(duration > 0.0)) {
        return;
    }
    const double target = std::clamp(enginePosition() + seconds, 0.0, duration);
    SeekToFraction(target / duration);
}

void AudioSession::SetVolume(double volume) {
    volume_ = std::clamp(volume, 0.0, 100.0);
    if (muted_ && volume_ > 0.0) {
        muted_ = false;
        if (engineAvailable_) {
            engine_->SetMuted(false);
        }
    }
    if (engineAvailable_) {
        engine_->SetVolume(volume_);
    }
    Notify(Event::StateChanged);
}

void AudioSession::AdjustVolume(double delta) { SetVolume(volume_ + delta); }

void AudioSession::ToggleMute() {
    muted_ = !muted_;
    if (engineAvailable_) {
        engine_->SetMuted(muted_);
    }
    Notify(Event::StateChanged);
}

void AudioSession::CycleRepeatMode() {
    AudioRepeatMode next = AudioRepeatMode::All;
    if (queue_.repeat_mode() == AudioRepeatMode::Off) {
        next = AudioRepeatMode::All;
    } else if (queue_.repeat_mode() == AudioRepeatMode::All) {
        next = AudioRepeatMode::One;
    } else {
        next = AudioRepeatMode::Off;
    }
    queue_.SetRepeatMode(next);
    Notify(Event::StateChanged);
}

void AudioSession::ToggleShuffle() {
    if (state_ == AudioPlaybackState::Deleting ||
        state_ == AudioPlaybackState::AwaitingDeleteConfirm ||
        state_ == AudioPlaybackState::Error ||
        state_ == AudioPlaybackState::OutputUnavailable) {
        return;
    }
    if (queue_.empty()) {
        queue_.SetShuffle(!queue_.shuffle());
        Notify(Event::StateChanged);
        return;
    }
    const AudioPlaybackState prior = state_;
    const bool wasPaused =
        prior == AudioPlaybackState::Paused || prior == AudioPlaybackState::Idle;
    const std::vector<size_t> oldOrder = queue_.playback_order();
    const double savedPosition = enginePosition();
    const bool canReorderInPlace =
        engineAvailable_ && engine_ && sync_ == SyncState::Synced &&
        static_cast<int64_t>(queue_.visible_count()) == engine_->playlistCount() &&
        static_cast<int64_t>(queue_.current_position()) == engine_->playlistPos() &&
        (prior == AudioPlaybackState::Playing || prior == AudioPlaybackState::Paused ||
         prior == AudioPlaybackState::Idle);
    queue_.SetShuffle(!queue_.shuffle());
    Notify(Event::StateChanged);
    if (canReorderInPlace) {
        const std::vector<size_t> newOrder = queue_.playback_order();
        const uint64_t commandId = NextCommandId();
        if (engine_->ReorderPlaylist(oldOrder, newOrder, commandId)) {
            reorderCommandId_ = commandId;
            sync_ = SyncState::Mutating;
            expectedCount_ = static_cast<int64_t>(newOrder.size());
            expectedPos_ = static_cast<int64_t>(queue_.current_position());
            syncDeadlineMs_ = NowMs() + kSeekTimeoutMs;
            return;
        }
    }
    if (prior == AudioPlaybackState::Playing || prior == AudioPlaybackState::Paused ||
        prior == AudioPlaybackState::Idle) {
        restorePending_ = true;
        restorePosition_ = savedPosition;
        restorePaused_ = wasPaused;
        RebuildPlaylist(queue_.current_position(), false);
    } else {
        RebuildPlaylist(queue_.current_position(), !pauseWhenStarted_);
    }
    RequestCover();
    Notify(Event::TrackChanged);
}

void AudioSession::Retry() {
    if (queue_.empty()) {
        return;
    }
    if (!EnsureEngine()) {
        errorText_ = engineError_;
        state_ = AudioPlaybackState::Empty;
        Status(engineError_, true);
        Notify(Event::StateChanged);
        return;
    }
    consecutiveFailures_ = 0;
    rebuildAttempted_ = false;
    BeginStartMeasurement(StartMeasureKind::Switch);
    StartCurrent();
}

void AudioSession::Tick() {
    const uint64_t now = NowMs();
    const bool deleting = state_ == AudioPlaybackState::Deleting ||
                          state_ == AudioPlaybackState::AwaitingDeleteConfirm;
    const bool transaction = deleting || pendingDelete_.active;
    if (!transaction && (sync_ == SyncState::Building || sync_ == SyncState::Settling ||
                         sync_ == SyncState::Mutating) &&
        syncDeadlineMs_ != 0 && now >= syncDeadlineMs_) {
        if (!rebuildAttempted_) {
            rebuildAttempted_ = true;
            RebuildAfterSyncFailure();
        } else {
            SetError(L"播放列表初始化失败");
        }
    }
    if (seekCommandId_ != 0 && now >= seekDeadlineMs_) {
        seekCommandId_ = 0;
        Status(L"跳转失败", true);
    }
    if (pendingDelete_.active && !awaitingConfirm_) {
        if (deletePhase_ == DeletePhase::Unloading) {
            if (now >= deleteDeadlineMs_) {
                CancelDeleteAndRestore(L"删除超时，已取消");
                return;
            }
            if (now >= deleteReadyAtMs_) {
                BeginDeleteRequest();
            }
        } else if (deletePhase_ == DeletePhase::Deleting && now >= deleteDeadlineMs_) {
            CancelDeleteAndRestore(L"删除超时，已取消");
        }
    }
}

}  // namespace mediapeek
