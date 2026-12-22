#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "domain/audio/audio_format.h"
#include "domain/audio/audio_track.h"

namespace mediapeek {

enum class AudioRepeatMode {
    Off,
    All,
    One,
};

// 曲目自然结束后的推进结论；队列在返回前已按结论更新 current。
enum class AudioAutoAdvance {
    Stop,                 // 播完停在当前曲（Idle）
    PlayNext,             // 前进到顺序中的下一项
    RepeatCurrent,        // 单曲循环：seek 0 继续
    ReshuffleAndRestart,  // 随机 + 列表循环一轮结束：重洗并从头播放
};

// 队列是播放顺序与当前曲目的唯一真源：mpv 播放列表只是它派生出的副本。
// 纯逻辑、无窗口依赖；所有方法在 UI 线程调用。
class AudioQueue {
public:
    void SetTracks(std::vector<AudioTrackInfo> tracks, const std::wstring& targetPath);
    void Clear();

    bool empty() const { return playbackOrder_.empty(); }
    size_t track_count() const { return tracks_.size(); }
    size_t visible_count() const { return playbackOrder_.size(); }
    size_t current_index() const { return current_; }
    const AudioTrackInfo* current() const;
    // 删除待定期间仍返回当前曲目快照，供界面保持曲名与处理中状态。
    const AudioTrackInfo* current_display() const;
    const AudioTrackInfo* track_at(size_t index) const;
    bool hidden(size_t index) const;
    size_t IndexOfPath(const std::wstring& path) const;
    const std::vector<AudioTrackInfo>& tracks() const { return tracks_; }
    const std::vector<size_t>& playback_order() const { return playbackOrder_; }

    // 当前曲目在播放顺序中的位置；队列为空或当前项不可见时返回 0。
    size_t current_position() const;
    // 当前项在可见项中的序号（从 1 开始）；不可见时返回 0。
    size_t visible_ordinal() const;

    bool SetCurrentPath(const std::wstring& path);
    bool SetCurrentIndex(size_t index);

    // 手动上一首/下一首：Off 模式到边界返回 false，其余模式循环。
    bool NextManual();
    bool PreviousManual();

    // 自然结束：按循环与随机规则更新 current 并返回处置方式。
    AudioAutoAdvance OnTrackEnded();

    void SetRepeatMode(AudioRepeatMode mode) { repeatMode_ = mode; }
    AudioRepeatMode repeat_mode() const { return repeatMode_; }
    void SetShuffle(bool shuffle);
    bool shuffle() const { return shuffle_; }
    // 仅用于单测复现随机顺序；生产使用默认种子。
    void SetShuffleSeed(uint64_t seed) { shuffleSeed_ = seed; }
    void RebuildOrder();

    // 删除事务：标记后立即隐藏；提交后移除；回滚恢复原位置。
    uint64_t MarkCurrentPendingDelete();
    uint64_t MarkPendingDeleteAt(size_t trackIndex);
    void CommitDelete(uint64_t token);
    size_t RollbackDelete(uint64_t token);
    bool IsPendingDelete(uint64_t token) const;

    void UpdateTrackInfo(size_t index, AudioTags tags, AudioCodecInfo codec,
                         double durationSeconds);

private:
    struct PendingDeleteRecord {
        size_t trackIndex = 0;
        size_t orderPosition = 0;
        size_t successorIndex = 0;
        bool hasSuccessor = false;
    };

    void RebuildOrderInternal();
    void ShuffleRemaining(std::vector<size_t>& order);

    std::vector<AudioTrackInfo> tracks_;
    std::vector<uint8_t> hidden_;
    std::vector<size_t> playbackOrder_;
    size_t current_ = 0;
    uint64_t nextDeleteToken_ = 1;
    std::unordered_map<uint64_t, PendingDeleteRecord> pendingDeletes_;
    AudioRepeatMode repeatMode_ = AudioRepeatMode::Off;
    bool shuffle_ = false;
    uint64_t shuffleSeed_ = 0x9E3779B97F4A7C15ull;
};

}  // namespace mediapeek
