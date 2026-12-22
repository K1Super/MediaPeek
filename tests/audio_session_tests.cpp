#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "foundation/messages/app_messages.h"
#include "domain/audio/audio_engine.h"
#include "domain/audio/audio_session.h"
#include "foundation/platform/path_utils.h"

namespace {

using mediapeek::AudioEngineEvent;
using mediapeek::AudioPlayMode;
using mediapeek::AudioPlaybackState;
using mediapeek::AudioScanBatch;
using mediapeek::AudioSession;
using mediapeek::AudioTagBatch;
using mediapeek::AudioTagUpdate;
using mediapeek::AudioTrackInfo;
using mediapeek::DeleteResult;
using mediapeek::WM_APP_AUDIO_DELETE_RESULT;
using mediapeek::WM_APP_AUDIO_ENGINE_EVENT;
using mediapeek::WM_APP_AUDIO_SCAN_BATCH;
using mediapeek::WM_APP_AUDIO_TAGS_BATCH;

int failures = 0;

void Check(bool condition, const char* name) {
    if (!condition) {
        std::printf("FAIL: %s\n", name);
        ++failures;
    }
}

class FakeAudioEngine : public mediapeek::AudioEngine {
public:
    bool Initialize(std::wstring& error) override {
        if (!initializeOk) {
            error = L"音乐播放不可用：缺少 libmpv-2.dll";
            return false;
        }
        initialized = true;
        return true;
    }
    void Shutdown() override { shutdown = true; }

    bool SetPlaylist(const std::vector<std::wstring>& paths, size_t startIndex,
                     uint64_t commandId, uint64_t generation, bool autoplay) override {
        if (!setPlaylistOk) {
            return false;
        }
        playlist = paths;
        startPosition = startIndex;
        ++setPlaylistCalls;
        lastCommandId = commandId;
        lastGeneration = generation;
        lastAutoplay = autoplay;
        playlistCountValue = static_cast<int64_t>(paths.size());
        playlistPosValue = static_cast<int64_t>(startIndex);
        paused_ = !autoplay;
        return true;
    }
    bool ReorderPlaylist(const std::vector<size_t>& currentOrder,
                         const std::vector<size_t>& targetOrder,
                         uint64_t commandId) override {
        if (!reorderOk || currentOrder.size() != targetOrder.size()) {
            return false;
        }
        ++reorderCalls;
        lastReorderCommandId = commandId;
        if (playlistPosValue >= 0 &&
            static_cast<size_t>(playlistPosValue) < currentOrder.size()) {
            const size_t currentTrack = currentOrder[static_cast<size_t>(playlistPosValue)];
            const auto found = std::find(targetOrder.begin(), targetOrder.end(), currentTrack);
            if (found != targetOrder.end()) {
                playlistPosValue = static_cast<int64_t>(found - targetOrder.begin());
            }
        }
        return true;
    }
    bool PlayIndex(size_t index, uint64_t commandId) override {
        (void)commandId;
        ++playIndexCalls;
        lastPlayIndex = index;
        playlistPosValue = static_cast<int64_t>(index);
        return true;
    }
    bool RemoveIndex(size_t index, uint64_t commandId) override {
        (void)commandId;
        ++removeCalls;
        lastRemoveIndex = index;
        if (index < playlist.size()) {
            playlist.erase(playlist.begin() + static_cast<ptrdiff_t>(index));
        }
        playlistCountValue = static_cast<int64_t>(playlist.size());
        if (playlistPosValue >= 0) {
            if (index < static_cast<size_t>(playlistPosValue)) {
                --playlistPosValue;
            } else if (index == static_cast<size_t>(playlistPosValue)) {
                playlistPosValue = -1;
            }
        }
        return true;
    }
    bool InsertIndex(size_t index, const std::wstring& path, uint64_t commandId) override {
        if (!insertOk) {
            return false;
        }
        ++insertCalls;
        lastInsertIndex = index;
        lastInsertPath = path;
        lastInsertCommandId = commandId;
        const size_t target = std::min(index, playlist.size());
        playlist.insert(playlist.begin() + static_cast<ptrdiff_t>(target), path);
        playlistCountValue = static_cast<int64_t>(playlist.size());
        if (playlistPosValue >= 0 && target <= static_cast<size_t>(playlistPosValue)) {
            ++playlistPosValue;
        }
        return true;
    }
    void SetPaused(bool paused) override { paused_ = paused; }
    bool SeekAbsolute(double seconds, uint64_t commandId) override {
        (void)commandId;
        seeks.push_back(seconds);
        positionValue = seconds;
        return true;
    }
    void SetVolume(double value) override { volume = value; }
    void SetMuted(bool value) override { muted = value; }
    void Stop() override {
        stopped = true;
        playlistCountValue = 0;
        playlistPosValue = -1;
        positionValue = 0.0;
        paused_ = true;
    }

    bool paused() const override { return paused_; }
    double position() const override { return positionValue; }
    double duration() const override { return durationValue; }
    bool eof() const override { return eofValue; }
    int64_t playlistPos() const override { return playlistPosValue; }
    int64_t playlistCount() const override { return playlistCountValue; }

    bool initializeOk = true;
    bool initialized = false;
    bool shutdown = false;
    bool stopped = false;
    std::vector<std::wstring> playlist;
    size_t startPosition = 0;
    int setPlaylistCalls = 0;
    int reorderCalls = 0;
    int playIndexCalls = 0;
    int removeCalls = 0;
    int insertCalls = 0;
    bool insertOk = true;
    bool reorderOk = true;
    bool setPlaylistOk = true;
    bool lastAutoplay = true;
    uint64_t lastReorderCommandId = 0;
    size_t lastPlayIndex = 0;
    size_t lastRemoveIndex = 0;
    size_t lastInsertIndex = 0;
    std::wstring lastInsertPath;
    uint64_t lastInsertCommandId = 0;
    uint64_t lastCommandId = 0;
    uint64_t lastGeneration = 0;
    int64_t playlistCountValue = 0;
    int64_t playlistPosValue = -1;
    double positionValue = 0.0;
    double durationValue = 100.0;
    double volume = 100.0;
    bool muted = false;
    bool eofValue = false;
    std::vector<double> seeks;

private:
    bool paused_ = true;
};

AudioTrackInfo MakeTrack(const wchar_t* path, double duration, const wchar_t* title) {
    AudioTrackInfo track;
    track.path = path;
    track.fileName = mediapeek::GetFileName(path);
    track.format = mediapeek::AudioFormat::Flac;
    track.durationSeconds = duration;
    track.tags.title = title;
    return track;
}

void SendScan(AudioSession& session, uint64_t generation, const std::wstring& directory,
              const std::wstring& target, std::vector<AudioTrackInfo> tracks) {
    auto* batch = new AudioScanBatch();
    batch->generation = generation;
    batch->directory = directory;
    batch->targetPath = target;
    batch->tracks = std::move(tracks);
    session.HandleMessage(WM_APP_AUDIO_SCAN_BATCH, 0, reinterpret_cast<LPARAM>(batch));
}

void SendEngine(AudioSession& session, AudioEngineEvent::Type type, uint64_t generation,
                int reason = 0, int error = 0, uint64_t commandId = 0) {
    auto* event = new AudioEngineEvent();
    event->type = type;
    event->generation = generation;
    event->reason = reason;
    event->error = error;
    event->commandId = commandId;
    session.HandleMessage(WM_APP_AUDIO_ENGINE_EVENT, 0, reinterpret_cast<LPARAM>(event));
}

void SendDeleteResult(AudioSession& session, uint64_t token, HRESULT hr,
                      bool needsConfirm = false, bool aborted = false) {
    auto* result = new DeleteResult();
    result->token = token;
    result->hr = hr;
    result->needsPermanentConfirm = needsConfirm;
    result->aborted = aborted;
    session.HandleMessage(WM_APP_AUDIO_DELETE_RESULT, 0,
                          reinterpret_cast<LPARAM>(result));
}

struct Harness {
    FakeAudioEngine* engine = nullptr;
    std::unique_ptr<AudioSession> session;
    std::vector<AudioSession::Event> events;
    std::vector<std::wstring> statuses;
    int scanRequests = 0;
    int coverRequests = 0;
    uint64_t deleteToken = 0;
    bool deletePermanent = false;
    int deleteRequests = 0;

    void Build(bool initializeOk = true) {
        auto fake = std::make_unique<FakeAudioEngine>();
        fake->initializeOk = initializeOk;
        engine = fake.get();
        session = std::make_unique<AudioSession>(nullptr, std::move(fake));
        session->Initialize(
            [this](std::wstring text, bool) { statuses.push_back(std::move(text)); },
            [this](AudioSession::Event event) { events.push_back(event); });
        session->SetScanRequest([this](const std::wstring&, const std::wstring&, uint64_t) {
            ++scanRequests;
        });
        session->SetCoverRequest([this](const std::wstring&, uint64_t) { ++coverRequests; });
        session->SetDeleteRequest(
            [this](uint64_t token, const std::wstring&, bool permanent) {
                deleteToken = token;
                deletePermanent = permanent;
                ++deleteRequests;
            });
    }

    uint64_t generation() const { return session->generation(); }
};

void OpenThreeTracks(Harness& harness, const wchar_t* target = L"C:\\Music\\b.flac") {
    harness.session->OpenDirectory(L"C:\\Music");
    std::vector<AudioTrackInfo> tracks;
    tracks.push_back(MakeTrack(L"C:\\Music\\a.flac", 100.0, L"A"));
    tracks.push_back(MakeTrack(L"C:\\Music\\b.flac", 200.0, L"B"));
    tracks.push_back(MakeTrack(L"C:\\Music\\c.flac", 300.0, L"C"));
    SendScan(*harness.session, harness.generation(), L"C:\\Music", target,
             std::move(tracks));
}

}  // namespace

int RunAudioSessionTests() {
    // 基本播放闭环：打开 -> 建列表 -> 起播 -> 暂停/恢复 -> 跳转 -> 切歌 -> EOF。
    {
        Harness harness;
        harness.Build();
        harness.session->OpenDirectory(L"C:\\Music");
        Check(harness.scanRequests == 1, "audio session requests scan");
        Check(harness.engine->stopped, "audio session stops engine on open");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session loading after open");

        std::vector<AudioTrackInfo> tracks;
        tracks.push_back(MakeTrack(L"C:\\Music\\a.flac", 100.0, L"A"));
        tracks.push_back(MakeTrack(L"C:\\Music\\b.flac", 200.0, L"B"));
        tracks.push_back(MakeTrack(L"C:\\Music\\c.flac", 300.0, L"C"));
        SendScan(*harness.session, harness.generation(), L"C:\\Music",
                 L"C:\\Music\\b.flac", std::move(tracks));
        Check(harness.engine->setPlaylistCalls == 1, "audio session builds playlist");
        Check(harness.engine->playlist.size() == 3, "audio session playlist size");
        Check(harness.engine->startPosition == 1, "audio session starts target");
        Check(harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio session current target");
        Check(harness.coverRequests > 0, "audio session requests cover");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session loading after playlist");

        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->state() == AudioPlaybackState::Playing,
              "audio session playing after start");
        Check(harness.session->AcceptsCover(harness.session->cover_serial()),
              "audio session accepts current cover serial");
        Check(!harness.session->AcceptsCover(harness.session->cover_serial() + 1),
              "audio session rejects stale cover serial");

        auto* tags = new AudioTagBatch();
        tags->generation = harness.generation();
        tags->directory = L"C:\\Music";
        AudioTagUpdate update;
        update.index = 1;
        update.tags.title = L"B 标题";
        update.durationSeconds = 210.0;
        tags->updates.push_back(update);
        tags->last = true;
        harness.session->HandleMessage(WM_APP_AUDIO_TAGS_BATCH, 0,
                                       reinterpret_cast<LPARAM>(tags));
        Check(harness.session->current_track() != nullptr &&
                  harness.session->current_track()->tags.title == L"B 标题",
              "audio session applies tag batch");

        harness.session->TogglePlayPause();
        Check(harness.engine->paused() && harness.session->state() == AudioPlaybackState::Paused,
              "audio session pause");
        harness.session->TogglePlayPause();
        Check(!harness.engine->paused() &&
                  harness.session->state() == AudioPlaybackState::Playing,
              "audio session resume");

        harness.engine->durationValue = 120.0;
        harness.session->SeekToFraction(0.25);
        Check(!harness.engine->seeks.empty() &&
                  harness.engine->seeks.back() > 29.9 && harness.engine->seeks.back() < 30.1,
              "audio session seek fraction");

        harness.session->AdjustVolume(-10.0);
        Check(harness.engine->volume == 90.0, "audio session volume down");
        harness.session->AdjustVolume(-200.0);
        Check(harness.engine->volume == 0.0, "audio session volume clamped");
        harness.session->ToggleMute();
        Check(harness.engine->muted, "audio session mute");

        Check(harness.session->play_mode() == AudioPlayMode::Loop,
              "audio session default loop mode");
        harness.session->Next();
        Check(harness.session->current_path() == L"C:\\Music\\c.flac",
              "audio session next track");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session loading on next");

        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->SetVolume(50.0);
        harness.session->StopPlayback();
        Check(harness.session->state() == AudioPlaybackState::Idle,
              "audio session idle after stop");
        const size_t seeksBeforeReplay = harness.engine->seeks.size();
        harness.session->Play();
        Check(harness.session->state() == AudioPlaybackState::Playing,
              "audio session replay from idle");
        Check(harness.engine->seeks.size() > seeksBeforeReplay &&
                  harness.engine->seeks.back() == 0.0,
              "audio session replay seeks zero");
    }

    // 播放模式单按钮三态循环：顺序循环 -> 随机播放 -> 单曲循环 -> 顺序循环。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        const int reorderBefore = harness.engine->reorderCalls;
        harness.session->CyclePlayMode();  // Loop -> Shuffle
        Check(harness.session->play_mode() == AudioPlayMode::Shuffle,
              "audio session cycle to shuffle");
        Check(harness.engine->reorderCalls == reorderBefore + 1,
              "audio session shuffle reorders in place");
        Check(harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio session shuffle keeps current track");
        Check(!harness.statuses.empty() && harness.statuses.back() == L"播放模式：随机播放",
              "audio session shuffle toast");
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, 0,
                   harness.engine->lastReorderCommandId);
        SendEngine(*harness.session, AudioEngineEvent::Type::StateChanged,
                   harness.generation());

        harness.session->CyclePlayMode();  // Shuffle -> Single
        Check(harness.session->play_mode() == AudioPlayMode::Single,
              "audio session cycle to single");
        Check(harness.engine->reorderCalls == reorderBefore + 2,
              "audio session single restores order in place");
        Check(harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio session single keeps current track");
        Check(harness.statuses.back() == L"播放模式：单曲循环",
              "audio session single toast");
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, 0,
                   harness.engine->lastReorderCommandId);
        SendEngine(*harness.session, AudioEngineEvent::Type::StateChanged,
                   harness.generation());

        const int reorderAtSingle = harness.engine->reorderCalls;
        harness.session->CyclePlayMode();  // Single -> Loop
        Check(harness.session->play_mode() == AudioPlayMode::Loop,
              "audio session cycle back to loop");
        Check(harness.engine->reorderCalls == reorderAtSingle,
              "audio session loop cycle keeps order");
        Check(harness.statuses.back() == L"播放模式：顺序循环",
              "audio session loop toast");
    }

    // 单曲循环与自动下一首。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->CyclePlayMode();  // Loop -> Shuffle
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, 0,
                   harness.engine->lastReorderCommandId);
        SendEngine(*harness.session, AudioEngineEvent::Type::StateChanged,
                   harness.generation());
        harness.session->CyclePlayMode();  // Shuffle -> Single
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, 0,
                   harness.engine->lastReorderCommandId);
        SendEngine(*harness.session, AudioEngineEvent::Type::StateChanged,
                   harness.generation());
        Check(harness.session->play_mode() == AudioPlayMode::Single,
              "audio session single setup");
        const size_t seeksBefore = harness.engine->seeks.size();
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 0);
        Check(harness.session->state() == AudioPlaybackState::Playing,
              "audio session repeat one stays playing");
        Check(harness.engine->seeks.size() > seeksBefore &&
                  harness.engine->seeks.back() == 0.0,
              "audio session repeat one seeks zero");

        harness.session->CyclePlayMode();  // Single -> Loop
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 0);
        Check(harness.session->current_path() == L"C:\\Music\\c.flac",
              "audio session auto advance current");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session auto advance awaits mpv");
    }

    // 解码失败连续 3 次进入错误态；无输出设备进入 OutputUnavailable。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness, L"C:\\Music\\a.flac");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        for (int attempt = 0; attempt < 3; ++attempt) {
            SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                       harness.generation(), 4);
            if (harness.session->state() == AudioPlaybackState::Error) {
                break;
            }
            SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                       harness.generation());
        }
        Check(harness.session->state() == AudioPlaybackState::Error,
              "audio session consecutive failure error");
        Check(harness.session->error_text() == L"连续 3 首无法播放",
              "audio session consecutive failure text");
    }
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        harness.session->SetOutputProbe([] { return false; });
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 4);
        Check(harness.session->state() == AudioPlaybackState::OutputUnavailable,
              "audio session output unavailable");
    }

    // 滚轮多步导航与打开视频暂停音乐。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->Skip(2);
        Check(harness.session->current_path() == L"C:\\Music\\a.flac",
              "audio session skip wraps to final target");
        Check(harness.engine->playIndexCalls == 1,
              "audio session skip loads only final target");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session skip awaits start");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->PauseForVideo();
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio session pause for video");
    }

    // 顺序循环默认在列表边界回绕与删除最后一首。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness, L"C:\\Music\\c.flac");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 0);
        Check(harness.session->current_path() == L"C:\\Music\\a.flac",
              "audio session loop mode wraps");
        Check(harness.engine->playIndexCalls == 1,
              "audio session loop mode reloads first");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session loop mode awaits start");
    }
    {
        Harness harness;
        harness.Build();
        harness.session->OpenDirectory(L"C:\\Single");
        std::vector<AudioTrackInfo> tracks;
        tracks.push_back(MakeTrack(L"C:\\Single\\only.flac", 90.0, L"Only"));
        SendScan(*harness.session, harness.generation(), L"C:\\Single",
                 L"C:\\Single\\only.flac", std::move(tracks));
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->visible_count() == 0, "audio delete last track queue empty");
        Check(harness.session->state() == AudioPlaybackState::Empty,
              "audio delete last track empty state");
        Check(harness.engine->stopped, "audio delete last track stops engine");
    }

    // 播放列表构建失败：先整表重建一次，再失败进入错误态。
    {
        Harness harness;
        harness.Build();
        harness.session->OpenDirectory(L"C:\\Music");
        std::vector<AudioTrackInfo> tracks;
        tracks.push_back(MakeTrack(L"C:\\Music\\a.flac", 100.0, L"A"));
        SendScan(*harness.session, harness.generation(), L"C:\\Music", {},
                 std::move(tracks));
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, -1, harness.engine->lastCommandId);
        Check(harness.engine->setPlaylistCalls == 2,
              "audio session playlist build retries once");
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, -1, harness.engine->lastCommandId);
        Check(harness.session->state() == AudioPlaybackState::Error,
              "audio session playlist build error");
    }

    // 用户显式永久删除：卸载完成后必须先确认，确认前不发起删除。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->DeleteCurrent(true);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        Check(harness.session->state() == AudioPlaybackState::AwaitingDeleteConfirm,
              "audio permanent delete awaits confirm");
        Check(harness.deleteRequests == 0, "audio permanent delete not sent before confirm");
        harness.session->ConfirmPermanentDelete(true);
        Check(harness.deleteRequests == 1 && harness.deletePermanent,
              "audio permanent delete sent after confirm");
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->visible_count() == 2,
              "audio permanent delete committed");
    }

    // 删除当前曲：卸载成功后删除、回滚、永久确认。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->positionValue = 42.0;
        harness.session->DeleteCurrent(false);
        Check(harness.session->state() == AudioPlaybackState::Deleting,
              "audio delete deleting state");
        Check(harness.engine->removeCalls == 1 && harness.engine->lastRemoveIndex == 1,
              "audio delete removes mpv index");
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        Check(harness.deleteRequests == 1, "audio delete requests shell delete");
        Check(!harness.deletePermanent, "audio delete recycle mode");
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->visible_count() == 2, "audio delete committed");
        Check(harness.session->current_path() == L"C:\\Music\\c.flac",
              "audio delete advances current");
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio delete rebuilds playlist");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());

        // 删除失败回滚：恢复到原曲目与播放位置。
        harness.engine->positionValue = 33.0;
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, E_FAIL);
        Check(harness.session->visible_count() == 2, "audio delete rollback count");
        Check(harness.session->current_path() == L"C:\\Music\\c.flac",
              "audio delete rollback current");
        const size_t seeksBeforeRestore = harness.engine->seeks.size();
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.engine->seeks.size() > seeksBeforeRestore &&
                  harness.engine->seeks.back() == 33.0,
              "audio delete rollback restores position");
        Check(harness.session->state() == AudioPlaybackState::Playing,
              "audio delete rollback state");

        // 永久删除需确认：取消与确认两条路径。
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK, true);
        Check(harness.session->state() == AudioPlaybackState::AwaitingDeleteConfirm,
              "audio delete awaiting confirm");
        bool confirmEvent = false;
        for (const AudioSession::Event event : harness.events) {
            confirmEvent = confirmEvent || event == AudioSession::Event::DeleteConfirmRequested;
        }
        Check(confirmEvent, "audio delete confirm event");
        harness.session->ConfirmPermanentDelete(false);
        Check(harness.session->visible_count() == 2, "audio delete confirm cancel keeps");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());

        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK, true);
        harness.session->ConfirmPermanentDelete(true);
        Check(harness.deletePermanent, "audio delete confirm permanent");
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->visible_count() == 1, "audio delete confirm committed");
    }

    // 空目录与过期扫描批次。
    {
        Harness harness;
        harness.Build();
        harness.session->OpenDirectory(L"C:\\Empty");
        const uint64_t firstGeneration = harness.generation();
        harness.session->OpenDirectory(L"C:\\Other");
        SendScan(*harness.session, firstGeneration, L"C:\\Empty", {},
                 std::vector<AudioTrackInfo>{});
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio session drops stale scan");
        SendScan(*harness.session, harness.generation(), L"C:\\Other", {},
                 std::vector<AudioTrackInfo>{});
        Check(harness.session->state() == AudioPlaybackState::Empty,
              "audio session empty directory state");
        Check(!harness.statuses.empty() &&
                  harness.statuses.back() == L"文件夹中没有可播放的音乐",
              "audio session empty directory status");
    }

    // libmpv 缺失：打开音频进入 Empty + 明确错误，不崩溃。
    {
        Harness harness;
        harness.Build(false);
        harness.session->OpenDirectory(L"C:\\Music");
        Check(harness.session->state() == AudioPlaybackState::Empty,
              "audio session engine missing empty");
        Check(harness.session->error_text().find(L"libmpv") != std::wstring::npos,
              "audio session engine missing text");
    }

    // 删除及永久确认期间保留当前曲目展示快照。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->positionValue = 42.0;
        harness.session->DeleteCurrent(false);
        Check(harness.session->state() == AudioPlaybackState::Deleting,
              "audio delete keeps deleting state");
        Check(harness.session->has_track() && harness.session->current_track() != nullptr &&
                  harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio delete keeps display track");
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK, true);
        Check(harness.session->state() == AudioPlaybackState::AwaitingDeleteConfirm,
              "audio delete confirm keeps confirm state");
        Check(harness.session->has_track() && harness.session->current_track() != nullptr &&
                  harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio delete confirm keeps display track");
        harness.session->ConfirmPermanentDelete(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
    }

    // 切歌立即失效旧封面并请求新封面。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.events.clear();
        const int coverBefore = harness.coverRequests;
        harness.session->Next();
        bool invalidated = false;
        for (const AudioSession::Event event : harness.events) {
            invalidated = invalidated || event == AudioSession::Event::CoverInvalidated;
        }
        Check(harness.coverRequests > coverBefore && invalidated,
              "audio track switch invalidates cover");
    }

    // 随机切换在合适状态下原地重排，不重建播放列表且保持暂停态。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->positionValue = 42.0;
        const int setPlaylistBefore = harness.engine->setPlaylistCalls;
        harness.session->CyclePlayMode();  // Loop -> Shuffle
        Check(harness.session->play_mode() == AudioPlayMode::Shuffle,
              "audio shuffle mode selected");
        Check(harness.engine->reorderCalls == 1,
              "audio shuffle reorders playlist in place");
        Check(harness.engine->setPlaylistCalls == setPlaylistBefore,
              "audio shuffle does not rebuild playlist");
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  !harness.engine->paused(),
              "audio shuffle keeps playing");
        Check(harness.engine->positionValue == 42.0,
              "audio shuffle preserves playback position");
        SendEngine(*harness.session, AudioEngineEvent::Type::CommandReply,
                   harness.generation(), 0, 0, harness.engine->lastReorderCommandId);
        SendEngine(*harness.session, AudioEngineEvent::Type::StateChanged,
                   harness.generation());

        harness.session->TogglePlayPause();
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio pause before shuffle");
        const int reorderBefore = harness.engine->reorderCalls;
        harness.session->CyclePlayMode();  // Shuffle -> Single
        Check(harness.engine->reorderCalls == reorderBefore + 1 &&
                  harness.engine->setPlaylistCalls == setPlaylistBefore,
              "audio paused shuffle exit reorders in place");
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio shuffle while paused stays paused");
    }

    // 原地重排不可用时回退重建，但必须以暂停态建表并恢复原暂停状态。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->TogglePlayPause();
        harness.engine->reorderOk = false;
        const int setPlaylistBefore = harness.engine->setPlaylistCalls;
        harness.session->CyclePlayMode();
        Check(harness.engine->setPlaylistCalls == setPlaylistBefore + 1,
              "audio shuffle fallback rebuilds playlist");
        Check(!harness.engine->lastAutoplay, "audio shuffle fallback starts paused");
        Check(harness.engine->paused(), "audio shuffle fallback engine stays paused");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio shuffle fallback restores paused state");
    }

    // 重排回退重建同步失败时，错误提示不能被播放模式成功提示覆盖。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->reorderOk = false;
        harness.engine->setPlaylistOk = false;
        harness.session->CyclePlayMode();
        Check(harness.session->state() == AudioPlaybackState::Error,
              "audio play mode rebuild failure enters error");
        Check(harness.session->error_text() == L"播放列表初始化失败",
              "audio play mode rebuild failure keeps error text");
        Check(!harness.statuses.empty() &&
                  harness.statuses.back() == L"播放列表初始化失败",
              "audio play mode rebuild failure keeps error toast");
    }

    // 暂停态删除成功后重建必须保持暂停，不在 StartFile 前恢复出声。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->TogglePlayPause();
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(!harness.engine->lastAutoplay,
              "audio paused delete rebuilds without autoplay");
        Check(harness.engine->paused(),
              "audio paused delete keeps engine paused before start");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio paused delete restores paused state");
    }

    // 标签批次按路径身份匹配，删除导致下标前移后仍写到正确曲目。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->current_path() == L"C:\\Music\\c.flac",
              "audio tag shift setup advances current");
        auto* tags = new AudioTagBatch();
        tags->generation = harness.generation();
        tags->directory = L"C:\\Music";
        AudioTagUpdate update;
        update.index = 2;
        update.path = L"C:\\Music\\c.flac";
        update.tags.title = L"C 新标题";
        tags->updates.push_back(update);
        harness.session->HandleMessage(WM_APP_AUDIO_TAGS_BATCH, 0,
                                       reinterpret_cast<LPARAM>(tags));
        Check(harness.session->current_track() != nullptr &&
                  harness.session->current_track()->tags.title == L"C 新标题",
              "audio tag update resolves shifted path");
        auto* stale = new AudioTagBatch();
        stale->generation = harness.generation();
        stale->directory = L"C:\\Music";
        AudioTagUpdate deletedUpdate;
        deletedUpdate.index = 1;
        deletedUpdate.path = L"C:\\Music\\b.flac";
        deletedUpdate.tags.title = L"B 旧标题";
        stale->updates.push_back(deletedUpdate);
        harness.session->HandleMessage(WM_APP_AUDIO_TAGS_BATCH, 0,
                                       reinterpret_cast<LPARAM>(stale));
        Check(harness.session->current_track() != nullptr &&
                  harness.session->current_track()->tags.title == L"C 新标题",
              "audio deleted path tag ignored");
    }

    // 成功加载后清零连续失败计数，三次分散失败不触发停播错误。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness, L"C:\\Music\\a.flac");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        for (int cycle = 0; cycle < 3; ++cycle) {
            SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                       harness.generation(), 4);
            if (cycle == 2) {
                Check(harness.session->state() != AudioPlaybackState::Error,
                      "audio scattered failures do not trigger error");
                Check(harness.session->error_text() != L"连续 3 首无法播放",
                      "audio scattered failures keep continuous text absent");
            }
            SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                       harness.generation());
            SendEngine(*harness.session, AudioEngineEvent::Type::FileLoaded,
                       harness.generation());
            SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                       harness.generation(), 0);
            SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                       harness.generation());
            SendEngine(*harness.session, AudioEngineEvent::Type::FileLoaded,
                       harness.generation());
            SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                       harness.generation(), 0);
        }
    }

    // 错误态下随机命令不触发重建，保持错误态等待用户重试。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->SetOutputProbe([] { return false; });
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 4);
        Check(harness.session->state() == AudioPlaybackState::OutputUnavailable,
              "audio error state setup");
        const int setPlaylistBefore = harness.engine->setPlaylistCalls;
        const AudioPlayMode modeBefore = harness.session->play_mode();
        harness.session->CyclePlayMode();
        Check(harness.engine->setPlaylistCalls == setPlaylistBefore &&
                  harness.session->state() == AudioPlaybackState::OutputUnavailable &&
                  harness.session->play_mode() == modeBefore,
              "audio error state ignores play mode cycle");
    }

    // 打开不存在的单文件与扫描未命中目标都必须进入明确错误态。
    {
        Harness harness;
        harness.Build();
        wchar_t tempPath[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempPath);
        const std::wstring missing = std::wstring(tempPath) + L"MediaPeekMissing-" +
                                     std::to_wstring(GetCurrentProcessId()) + L".flac";
        harness.session->OpenPath(missing);
        Check(harness.session->state() == AudioPlaybackState::Error,
              "audio open missing file enters error");
        Check(harness.session->error_text().find(L"无法打开：") == 0,
              "audio open missing file text");
        Check(harness.session->visible_count() == 0,
              "audio open missing file keeps queue empty");
        Check(harness.scanRequests == 0,
              "audio open missing file skips directory scan");
    }
    {
        Harness harness;
        harness.Build();
        harness.session->OpenDirectory(L"C:\\Music", L"C:\\Music\\gone.flac");
        std::vector<AudioTrackInfo> tracks;
        tracks.push_back(MakeTrack(L"C:\\Music\\a.flac", 100.0, L"A"));
        tracks.push_back(MakeTrack(L"C:\\Music\\b.flac", 200.0, L"B"));
        SendScan(*harness.session, harness.generation(), L"C:\\Music",
                 L"C:\\Music\\gone.flac", std::move(tracks));
        Check(harness.session->state() == AudioPlaybackState::Error,
              "audio scan missing target enters error");
        Check(harness.session->error_text().find(L"gone.flac") != std::wstring::npos,
              "audio scan missing target text");
        Check(harness.session->visible_count() == 0,
              "audio scan missing target does not fallback first track");
    }

    // 暂停态切歌后必须显式解除引擎暂停，避免界面 Playing 但无声。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->TogglePlayPause();
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio paused next setup");
        harness.session->Next();
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio paused next enters loading");
        Check(!harness.engine->paused(),
              "audio paused next clears engine pause");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  !harness.engine->paused(),
              "audio paused next resumes playback");
    }

    // 暂停态重建进入 Loading 后按播放/切换播放意图，必须解除引擎暂停并恢复 Playing。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->TogglePlayPause();
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->state() == AudioPlaybackState::Loading &&
                  harness.engine->paused(),
              "audio paused loading setup");
        harness.session->Play();
        Check(!harness.engine->paused(), "audio play during loading clears engine pause");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  !harness.engine->paused(),
              "audio play during loading resumes playback");
    }
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->TogglePlayPause();
        harness.session->DeleteCurrent(false);
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 2);
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(harness.session->state() == AudioPlaybackState::Loading &&
                  harness.engine->paused(),
              "audio paused toggle loading setup");
        harness.session->TogglePlayPause();
        Check(!harness.engine->paused(),
              "audio toggle play during loading clears engine pause");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  !harness.engine->paused(),
              "audio toggle play during loading resumes playback");
    }

    // 删除选中非当前曲的永久确认分支不打断当前播放状态。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.events.clear();
        harness.session->DeleteQueuePosition(2, true);
        Sleep(270);
        harness.session->Tick();
        Check(harness.deleteRequests == 0 &&
                  harness.session->state() == AudioPlaybackState::Playing &&
                  harness.session->has_pending_delete(),
              "audio background permanent delete waits for confirm");
        const auto confirmCount = [&harness] {
            return static_cast<int>(std::count(
                harness.events.begin(), harness.events.end(),
                AudioSession::Event::DeleteConfirmRequested));
        };
        Check(confirmCount() == 1, "audio permanent delete requests confirm once");
        Sleep(2100);
        harness.session->Tick();
        harness.session->Tick();
        Check(confirmCount() == 1,
              "audio permanent delete does not repeat confirm while waiting");
        Check(harness.session->has_pending_delete() &&
                  harness.session->state() == AudioPlaybackState::Playing,
              "audio permanent delete survives unload timeout while confirming");
        harness.session->ConfirmPermanentDelete(true);
        Check(harness.deleteRequests == 1 &&
                  harness.session->state() == AudioPlaybackState::Playing,
              "audio background permanent confirm keeps playing");
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(!harness.session->has_pending_delete() &&
                  harness.session->queue().track_count() == 2 &&
                  harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio background permanent delete commits");
    }

    // 非当前曲后台删除的卸载阶段不能吞掉当前曲的结束事件。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->DeleteQueuePosition(0, false);
        Check(harness.session->has_pending_delete() &&
                  harness.session->current_path() == L"C:\\Music\\b.flac",
              "audio background endfile setup");
        SendEngine(*harness.session, AudioEngineEvent::Type::EndFile,
                   harness.generation(), 0);
        Check(harness.session->current_path() == L"C:\\Music\\c.flac" &&
                  harness.session->state() == AudioPlaybackState::Loading &&
                  harness.session->has_pending_delete(),
              "audio background delete does not swallow current endfile");
    }

    // 队列面板选择播放与停止后继续播放。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->PlayQueuePosition(2);
        Check(harness.session->state() == AudioPlaybackState::Loading,
              "audio queue play selected enters loading");
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        Check(harness.session->current_path() == L"C:\\Music\\c.flac" &&
                  harness.session->state() == AudioPlaybackState::Playing,
              "audio queue play selected starts track");
        harness.engine->positionValue = 30.0;
        harness.session->StopPlayback();
        Check(harness.session->state() == AudioPlaybackState::Idle &&
                  harness.engine->paused(),
              "audio stop playback enters idle paused");
        harness.session->Play();
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  !harness.engine->paused(),
              "audio play after stop resumes");
    }

    // 删除选中非当前曲不打断当前播放，结果成功提交/失败回滚均保持当前曲。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->DeleteQueuePosition(2, false);
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  harness.session->has_pending_delete() &&
                  harness.session->visible_count() == 2,
              "audio background delete starts without interrupting playback");
        Sleep(270);
        harness.session->Tick();
        Check(harness.deleteRequests == 1, "audio background delete requests service");
        SendDeleteResult(*harness.session, harness.deleteToken, S_OK);
        Check(!harness.session->has_pending_delete() &&
                  harness.session->state() == AudioPlaybackState::Playing &&
                  harness.session->current_path() == L"C:\\Music\\b.flac" &&
                  harness.session->queue().track_count() == 2,
              "audio background delete success keeps current track");
    }
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->positionValue = 37.5;
        harness.session->DeleteQueuePosition(2, false);
        Sleep(270);
        harness.session->Tick();
        Check(harness.deleteRequests == 1, "audio background rollback request");
        const int setPlaylistBefore = harness.engine->setPlaylistCalls;
        SendDeleteResult(*harness.session, harness.deleteToken, E_FAIL);
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  harness.session->current_path() == L"C:\\Music\\b.flac" &&
                  harness.session->visible_count() == 3 &&
                  harness.engine->setPlaylistCalls == setPlaylistBefore &&
                  harness.engine->insertCalls == 1 &&
                  harness.engine->lastInsertIndex == 2 &&
                  harness.engine->lastInsertPath == L"C:\\Music\\c.flac" &&
                  harness.engine->positionValue == 37.5,
              "audio background delete rollback restores queue without rebuild");
    }

    // 后台删除取消：不打断播放且保持用户等待期间手动暂停的状态。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->positionValue = 42.0;
        harness.session->DeleteQueuePosition(2, true);
        Sleep(270);
        harness.session->Tick();
        Check(harness.deleteRequests == 0 && harness.session->has_pending_delete() &&
                  harness.session->state() == AudioPlaybackState::Playing,
              "audio background cancel waits for confirm");
        const int setPlaylistBefore = harness.engine->setPlaylistCalls;
        harness.session->TogglePlayPause();
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused(),
              "audio background cancel uses live pause state");
        harness.session->ConfirmPermanentDelete(false);
        Check(harness.session->state() == AudioPlaybackState::Paused &&
                  harness.engine->paused() &&
                  harness.session->current_path() == L"C:\\Music\\b.flac" &&
                  harness.session->visible_count() == 3 &&
                  harness.engine->setPlaylistCalls == setPlaylistBefore &&
                  harness.engine->insertCalls == 1 &&
                  harness.engine->lastInsertPath == L"C:\\Music\\c.flac" &&
                  harness.engine->positionValue == 42.0,
              "audio background delete cancel keeps playback and restores queue");
    }

    // 等待后台删除期间切歌，失败回滚不得把旧曲目位置/暂停态套到新当前曲。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.session->DeleteQueuePosition(0, false);
        Sleep(270);
        harness.session->Tick();
        SendEngine(*harness.session, AudioEngineEvent::Type::StateChanged,
                   harness.generation());
        harness.session->Next();
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.engine->positionValue = 65.0;
        const int setPlaylistBefore = harness.engine->setPlaylistCalls;
        SendDeleteResult(*harness.session, harness.deleteToken, E_FAIL);
        Check(harness.session->state() == AudioPlaybackState::Playing &&
                  harness.session->current_path() == L"C:\\Music\\c.flac" &&
                  harness.session->visible_count() == 3 &&
                  harness.session->queue().current_position() == 2 &&
                  harness.engine->setPlaylistCalls == setPlaylistBefore &&
                  harness.engine->insertCalls == 1 &&
                  harness.engine->lastInsertIndex == 0 &&
                  harness.engine->lastInsertPath == L"C:\\Music\\a.flac" &&
                  harness.engine->playlistPosValue == 2 &&
                  harness.engine->positionValue == 65.0 &&
                  harness.engine->seeks.empty(),
              "audio background rollback keeps switched track and live position");
    }

    // 非当前曲标签批次应触发队列更新事件，避免暂停态队列面板停留在旧信息。
    {
        Harness harness;
        harness.Build();
        OpenThreeTracks(harness);
        SendEngine(*harness.session, AudioEngineEvent::Type::StartFile,
                   harness.generation());
        harness.events.clear();
        auto* batch = new AudioTagBatch();
        batch->generation = harness.generation();
        batch->directory = L"C:\\Music";
        AudioTagUpdate update;
        update.index = 0;
        update.path = L"C:\\Music\\a.flac";
        update.tags.title = L"A2";
        update.durationSeconds = 120.0;
        batch->updates.push_back(std::move(update));
        harness.session->HandleMessage(WM_APP_AUDIO_TAGS_BATCH, 0,
                                       reinterpret_cast<LPARAM>(batch));
        const bool queueChanged =
            std::find(harness.events.begin(), harness.events.end(),
                      AudioSession::Event::QueueChanged) != harness.events.end();
        const bool trackChanged =
            std::find(harness.events.begin(), harness.events.end(),
                      AudioSession::Event::TrackChanged) != harness.events.end();
        const AudioTrackInfo* updated = harness.session->queue().track_at(0);
        Check(queueChanged && !trackChanged && updated != nullptr &&
                  updated->tags.title == L"A2" && updated->durationSeconds == 120.0,
              "audio non-current tag batch notifies queue redraw");
    }

    if (failures == 0) {
        std::printf("Audio session tests passed\n");
    }
    return failures;
}
