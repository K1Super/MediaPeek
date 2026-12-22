#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "domain/audio/audio_format.h"
#include "domain/audio/audio_queue.h"
#include "foundation/platform/path_utils.h"

namespace {

using mediapeek::AudioAutoAdvance;
using mediapeek::AudioDurationText;
using mediapeek::AudioPlayMode;
using mediapeek::AudioQueue;
using mediapeek::AudioTrackInfo;
using mediapeek::GetFileName;
using mediapeek::NextAudioPlayMode;

int failures = 0;

void Check(bool condition, const char* name) {
    if (!condition) {
        std::printf("FAIL: %s\n", name);
        ++failures;
    }
}

AudioTrackInfo MakeTrack(const wchar_t* path) {
    AudioTrackInfo track;
    track.path = path;
    track.fileName = GetFileName(path);
    track.format = mediapeek::AudioFormat::Mp3;
    return track;
}

}  // namespace

int RunAudioQueueTests() {
    AudioQueue queue;
    std::vector<AudioTrackInfo> tracks;
    tracks.push_back(MakeTrack(L"C:\\Music\\a.mp3"));
    tracks.push_back(MakeTrack(L"C:\\Music\\b.mp3"));
    tracks.push_back(MakeTrack(L"C:\\Music\\c.mp3"));
    queue.SetTracks(std::move(tracks), L"C:\\Music\\b.mp3");
    Check(queue.visible_count() == 3, "queue visible count");
    Check(queue.current() != nullptr &&
              queue.current()->path == L"C:\\Music\\b.mp3",
          "queue target current");
    Check(queue.visible_ordinal() == 2, "queue visible ordinal");
    Check(queue.playback_order().size() == 3 && queue.playback_order()[0] == 0,
          "queue sequential order");

    Check(queue.play_mode() == AudioPlayMode::Loop, "queue default loop mode");
    Check(NextAudioPlayMode(AudioPlayMode::Loop) == AudioPlayMode::Shuffle &&
              NextAudioPlayMode(AudioPlayMode::Shuffle) == AudioPlayMode::Single &&
              NextAudioPlayMode(AudioPlayMode::Single) == AudioPlayMode::Loop,
          "queue play mode cycle order");

    Check(queue.NextManual() && queue.current()->path == L"C:\\Music\\c.mp3",
          "queue next");
    Check(queue.NextManual() && queue.current()->path == L"C:\\Music\\a.mp3",
          "queue loop wraps next");
    Check(queue.PreviousManual() && queue.current()->path == L"C:\\Music\\c.mp3",
          "queue loop wraps previous");
    Check(queue.PreviousManual() && queue.current()->path == L"C:\\Music\\b.mp3",
          "queue previous");
    Check(queue.OnTrackEnded() == AudioAutoAdvance::PlayNext &&
              queue.current()->path == L"C:\\Music\\c.mp3",
          "queue loop auto advance");
    const AudioAutoAdvance wrapped = queue.OnTrackEnded();
    Check(wrapped == AudioAutoAdvance::PlayNext, "queue auto wrap");
    Check(queue.current()->path == L"C:\\Music\\a.mp3", "queue auto wrap first");

    queue.SetCurrentIndex(1);
    queue.SetPlayMode(AudioPlayMode::Single);
    Check(queue.NextManual() && queue.current()->path == L"C:\\Music\\c.mp3",
          "queue manual next in single advances");
    queue.SetCurrentIndex(1);
    Check(queue.OnTrackEnded() == AudioAutoAdvance::RepeatCurrent,
          "queue auto repeat current");
    Check(queue.current()->path == L"C:\\Music\\b.mp3",
          "queue repeat current keeps track");

    // 随机顺序可复现，且当前曲目固定在新顺序首位。
    AudioQueue shuffled;
    std::vector<AudioTrackInfo> many;
    for (int index = 0; index < 6; ++index) {
        const std::wstring path =
            L"C:\\Music\\t" + std::to_wstring(index) + L".mp3";
        many.push_back(MakeTrack(path.c_str()));
    }
    shuffled.SetTracks(std::move(many), L"C:\\Music\\t3.mp3");
    shuffled.SetShuffleSeed(1234);
    shuffled.SetPlayMode(AudioPlayMode::Shuffle);
    Check(shuffled.playback_order().size() == 6, "queue shuffle size");
    Check(shuffled.playback_order().front() == shuffled.current_index(),
          "queue shuffle keeps current first");
    const std::vector<size_t> firstOrder = shuffled.playback_order();
    shuffled.SetPlayMode(AudioPlayMode::Loop);
    Check(shuffled.playback_order()[0] == 0 && shuffled.playback_order()[5] == 5,
          "queue shuffle off restores order");
    shuffled.SetShuffleSeed(1234);
    shuffled.SetPlayMode(AudioPlayMode::Shuffle);
    Check(shuffled.playback_order() == firstOrder, "queue shuffle reproducible");

    // 随机模式一轮结束重洗，新首曲不同于上一轮末曲。
    size_t last = 0;
    for (int index = 0; index < 6; ++index) {
        last = shuffled.current_index();
        const AudioAutoAdvance advance = shuffled.OnTrackEnded();
        if (index < 5) {
            Check(advance == AudioAutoAdvance::PlayNext, "queue shuffle advance");
        } else {
            Check(advance == AudioAutoAdvance::ReshuffleAndRestart,
                  "queue shuffle restart");
        }
    }
    Check(shuffled.current_index() != last, "queue shuffle restart rotates");

    // 删除事务：隐藏 -> 提交移除；回滚恢复。
    AudioQueue deletable;
    std::vector<AudioTrackInfo> deleteTracks;
    deleteTracks.push_back(MakeTrack(L"C:\\Music\\a.mp3"));
    deleteTracks.push_back(MakeTrack(L"C:\\Music\\b.mp3"));
    deleteTracks.push_back(MakeTrack(L"C:\\Music\\c.mp3"));
    deletable.SetTracks(std::move(deleteTracks), L"C:\\Music\\b.mp3");
    const uint64_t token = deletable.MarkCurrentPendingDelete();
    Check(token != 0, "queue delete token");
    Check(deletable.hidden(1), "queue delete hidden");
    Check(deletable.visible_count() == 2, "queue delete visible count");
    deletable.CommitDelete(token);
    Check(deletable.track_count() == 2, "queue delete committed");
    Check(deletable.current() != nullptr && deletable.current()->path == L"C:\\Music\\c.mp3",
          "queue delete chooses next");
    Check(deletable.visible_ordinal() == 2, "queue delete ordinal");

    AudioQueue rollback;
    std::vector<AudioTrackInfo> rollbackTracks;
    rollbackTracks.push_back(MakeTrack(L"C:\\Music\\a.mp3"));
    rollbackTracks.push_back(MakeTrack(L"C:\\Music\\b.mp3"));
    rollback.SetTracks(std::move(rollbackTracks), L"C:\\Music\\a.mp3");
    const uint64_t rollbackToken = rollback.MarkCurrentPendingDelete();
    Check(rollback.visible_count() == 1, "queue rollback hidden");
    const size_t restored = rollback.RollbackDelete(rollbackToken);
    Check(restored == 0, "queue rollback index");
    Check(rollback.visible_count() == 2, "queue rollback visible");
    Check(rollback.current() != nullptr &&
              rollback.current()->path == L"C:\\Music\\a.mp3",
          "queue rollback current");

    // 标签更新与展示文本回退。
    AudioQueue metadata;
    std::vector<AudioTrackInfo> metadataTracks;
    metadataTracks.push_back(MakeTrack(L"C:\\Music\\Song.NAME.mp3"));
    metadata.SetTracks(std::move(metadataTracks), {});
    Check(mediapeek::AudioDisplayTitle(*metadata.current()) == L"Song.NAME",
          "audio display title falls back to file stem");
    mediapeek::AudioTags tags;
    tags.title = L"标题";
    tags.artist = L"艺人";
    tags.album = L"专辑";
    tags.year = L"2024";
    metadata.UpdateTrackInfo(0, tags, mediapeek::AudioCodecInfo{}, 125.0);
    Check(metadata.current()->metadataResolved, "audio metadata resolved");
    Check(mediapeek::AudioDisplayTitle(*metadata.current()) == L"标题",
          "audio display title uses tag");
    Check(mediapeek::AudioAlbumLine(*metadata.current()) == L"专辑 · 2024",
          "audio album line");
    Check(AudioDurationText(125.0) == L"2:05", "audio duration minutes");
    Check(AudioDurationText(3725.0) == L"1:02:05", "audio duration hours");
    Check(AudioDurationText(-1.0).empty(), "audio duration invalid");

    // 随机模式下删除当前曲：保留剩余顺序并按随机顺序选择后继；回滚恢复原顺序。
    {
        AudioQueue shuffledDelete;
        std::vector<AudioTrackInfo> deleteShuffleTracks;
        for (int index = 0; index < 5; ++index) {
            const std::wstring path =
                L"C:\\Music\\s" + std::to_wstring(index) + L".mp3";
            deleteShuffleTracks.push_back(MakeTrack(path.c_str()));
        }
        shuffledDelete.SetTracks(std::move(deleteShuffleTracks), L"C:\\Music\\s2.mp3");
        shuffledDelete.SetShuffleSeed(99);
        shuffledDelete.SetPlayMode(AudioPlayMode::Shuffle);
        const std::vector<size_t> beforeOrder = shuffledDelete.playback_order();
        const size_t currentPosition = shuffledDelete.current_position();
        const size_t currentIndex = shuffledDelete.current_index();
        const size_t expectedSuccessor = beforeOrder.size() > 1
                                             ? beforeOrder[currentPosition + 1 <
                                                                    beforeOrder.size()
                                                                ? currentPosition + 1
                                                                : currentPosition - 1]
                                             : currentIndex;
        const uint64_t shuffleToken = shuffledDelete.MarkCurrentPendingDelete();
        Check(shuffleToken != 0, "queue shuffle delete token");
        std::vector<size_t> expectedOrder = beforeOrder;
        expectedOrder.erase(expectedOrder.begin() + static_cast<ptrdiff_t>(currentPosition));
        Check(shuffledDelete.playback_order() == expectedOrder,
              "queue shuffle mark preserves remaining order");
        shuffledDelete.CommitDelete(shuffleToken);
        size_t shiftedSuccessor = expectedSuccessor;
        if (shiftedSuccessor > currentIndex) {
            --shiftedSuccessor;
        }
        Check(shuffledDelete.current_index() == shiftedSuccessor,
              "queue shuffle delete chooses playback-order successor");
        Check(shuffledDelete.IndexOfPath(L"C:\\Music\\s4.mp3") == 3,
              "queue index of path finds track after delete");

        AudioQueue rollbackShuffle;
        std::vector<AudioTrackInfo> rollbackShuffleTracks;
        for (int index = 0; index < 4; ++index) {
            const std::wstring path =
                L"C:\\Music\\r" + std::to_wstring(index) + L".mp3";
            rollbackShuffleTracks.push_back(MakeTrack(path.c_str()));
        }
        rollbackShuffle.SetTracks(std::move(rollbackShuffleTracks), L"C:\\Music\\r1.mp3");
        rollbackShuffle.SetShuffleSeed(7);
        rollbackShuffle.SetPlayMode(AudioPlayMode::Shuffle);
        const std::vector<size_t> rollbackOrder = rollbackShuffle.playback_order();
        const uint64_t shuffleRollbackToken = rollbackShuffle.MarkCurrentPendingDelete();
        Check(rollbackShuffle.playback_order().size() == rollbackOrder.size() - 1,
              "queue shuffle rollback candidate shorter");
        rollbackShuffle.RollbackDelete(shuffleRollbackToken);
        Check(rollbackShuffle.playback_order() == rollbackOrder,
              "queue shuffle rollback restores order");
        Check(rollbackShuffle.current_index() == 1,
              "queue shuffle rollback restores current");
    }

    // 非当前曲删除：隐藏不改变当前曲，提交后当前曲索引与顺序同步前移，回滚恢复行。
    {
        AudioQueue tailQueue;
        std::vector<AudioTrackInfo> tailTracks;
        for (int index = 0; index < 4; ++index) {
            const std::wstring path =
                L"C:\\Music\\q" + std::to_wstring(index) + L".mp3";
            tailTracks.push_back(MakeTrack(path.c_str()));
        }
        tailQueue.SetTracks(std::move(tailTracks), L"C:\\Music\\q1.mp3");
        const uint64_t tailToken = tailQueue.MarkPendingDeleteAt(3);
        Check(tailToken != 0, "queue non-current tail mark");
        Check(tailQueue.hidden(3) && tailQueue.visible_count() == 3 &&
                  tailQueue.current_index() == 1,
              "queue non-current tail hides without moving current");
        tailQueue.CommitDelete(tailToken);
        Check(tailQueue.track_count() == 3 && tailQueue.current_index() == 1 &&
                  tailQueue.current() != nullptr &&
                  tailQueue.current()->path == L"C:\\Music\\q1.mp3",
              "queue non-current tail commit keeps current");

        AudioQueue frontQueue;
        std::vector<AudioTrackInfo> frontTracks;
        for (int index = 0; index < 4; ++index) {
            const std::wstring path =
                L"C:\\Music\\f" + std::to_wstring(index) + L".mp3";
            frontTracks.push_back(MakeTrack(path.c_str()));
        }
        frontQueue.SetTracks(std::move(frontTracks), L"C:\\Music\\f2.mp3");
        Check(frontQueue.current_position() == 2, "queue non-current setup position");
        const uint64_t frontToken = frontQueue.MarkPendingDeleteAt(0);
        Check(frontToken != 0 && frontQueue.current_position() == 1,
              "queue non-current front mark shifts position");
        frontQueue.CommitDelete(frontToken);
        Check(frontQueue.current_index() == 1 && frontQueue.current_position() == 1 &&
                  frontQueue.current() != nullptr &&
                  frontQueue.current()->path == L"C:\\Music\\f2.mp3",
              "queue non-current front commit keeps current track");

        AudioQueue rollbackQueue;
        std::vector<AudioTrackInfo> nonCurrentRollbackTracks;
        for (int index = 0; index < 3; ++index) {
            const std::wstring path =
                L"C:\\Music\\r" + std::to_wstring(index) + L".mp3";
            nonCurrentRollbackTracks.push_back(MakeTrack(path.c_str()));
        }
        rollbackQueue.SetTracks(std::move(nonCurrentRollbackTracks),
                                L"C:\\Music\\r1.mp3");
        const uint64_t nonCurrentRollbackToken = rollbackQueue.MarkPendingDeleteAt(0);
        Check(nonCurrentRollbackToken != 0 && rollbackQueue.visible_count() == 2,
              "queue non-current rollback mark");
        rollbackQueue.RollbackDelete(nonCurrentRollbackToken);
        Check(rollbackQueue.visible_count() == 3 && !rollbackQueue.hidden(0) &&
                  rollbackQueue.current_index() == 1 &&
                  rollbackQueue.playback_order().front() == 0,
              "queue non-current rollback restores row and order");
    }

    if (failures == 0) {
        std::printf("Audio queue tests passed\n");
    }
    return failures;
}
