#include "domain/audio/audio_queue.h"

#include <algorithm>
#include <cwchar>
#include <random>

#include "foundation/diagnostics/perf.h"
#include "foundation/diagnostics/perf_log.h"

namespace mediapeek {
namespace {

// Windows 路径大小写不敏感：打开目标与扫描结果的盘符/目录大小写可能不同。
bool SamePath(const std::wstring& left, const std::wstring& right) {
    return _wcsicmp(left.c_str(), right.c_str()) == 0;
}

}  // namespace

void AudioQueue::SetTracks(std::vector<AudioTrackInfo> tracks, const std::wstring& targetPath) {
    tracks_ = std::move(tracks);
    hidden_.assign(tracks_.size(), 0);
    pendingDeletes_.clear();
    nextDeleteToken_ = 1;
    current_ = 0;
    if (!targetPath.empty()) {
        const auto found = std::find_if(tracks_.begin(), tracks_.end(),
                                        [&targetPath](const AudioTrackInfo& track) {
                                            return SamePath(track.path, targetPath);
                                        });
        if (found != tracks_.end()) {
            current_ = static_cast<size_t>(found - tracks_.begin());
        }
    }
    RebuildOrderInternal();
}

void AudioQueue::Clear() {
    tracks_.clear();
    hidden_.clear();
    playbackOrder_.clear();
    pendingDeletes_.clear();
    nextDeleteToken_ = 1;
    current_ = 0;
}

const AudioTrackInfo* AudioQueue::current() const {
    if (tracks_.empty() || current_ >= tracks_.size() || hidden_[current_] != 0) {
        return nullptr;
    }
    return &tracks_[current_];
}

const AudioTrackInfo* AudioQueue::current_display() const {
    if (tracks_.empty() || current_ >= tracks_.size()) {
        return nullptr;
    }
    return &tracks_[current_];
}

const AudioTrackInfo* AudioQueue::track_at(size_t index) const {
    if (index >= tracks_.size()) {
        return nullptr;
    }
    return &tracks_[index];
}

bool AudioQueue::hidden(size_t index) const {
    return index < hidden_.size() && hidden_[index] != 0;
}

size_t AudioQueue::IndexOfPath(const std::wstring& path) const {
    for (size_t index = 0; index < tracks_.size(); ++index) {
        if (SamePath(tracks_[index].path, path)) {
            return index;
        }
    }
    return tracks_.size();
}

size_t AudioQueue::current_position() const {
    for (size_t position = 0; position < playbackOrder_.size(); ++position) {
        if (playbackOrder_[position] == current_) {
            return position;
        }
    }
    return 0;
}

size_t AudioQueue::visible_ordinal() const {
    if (playbackOrder_.empty() || current_ >= hidden_.size() || hidden_[current_] != 0) {
        return 0;
    }
    size_t ordinal = 0;
    for (const size_t index : playbackOrder_) {
        ++ordinal;
        if (index == current_) {
            return ordinal;
        }
    }
    return 0;
}

bool AudioQueue::SetCurrentPath(const std::wstring& path) {
    for (size_t index = 0; index < tracks_.size(); ++index) {
        if (SamePath(tracks_[index].path, path) && hidden_[index] == 0) {
            current_ = index;
            return true;
        }
    }
    return false;
}

bool AudioQueue::SetCurrentIndex(size_t index) {
    if (index >= tracks_.size() || hidden_[index] != 0) {
        return false;
    }
    current_ = index;
    return true;
}

bool AudioQueue::NextManual() {
    if (playbackOrder_.empty()) {
        return false;
    }
    const size_t position = current_position();
    if (position + 1 < playbackOrder_.size()) {
        current_ = playbackOrder_[position + 1];
        return true;
    }
    current_ = playbackOrder_.front();
    return true;
}

bool AudioQueue::PreviousManual() {
    if (playbackOrder_.empty()) {
        return false;
    }
    const size_t position = current_position();
    if (position > 0) {
        current_ = playbackOrder_[position - 1];
        return true;
    }
    current_ = playbackOrder_.back();
    return true;
}

AudioAutoAdvance AudioQueue::OnTrackEnded() {
    if (playbackOrder_.empty()) {
        return AudioAutoAdvance::Stop;
    }
    if (playMode_ == AudioPlayMode::Single) {
        return AudioAutoAdvance::RepeatCurrent;
    }
    const size_t position = current_position();
    if (position + 1 < playbackOrder_.size()) {
        current_ = playbackOrder_[position + 1];
        return AudioAutoAdvance::PlayNext;
    }
    if (playMode_ == AudioPlayMode::Loop) {
        current_ = playbackOrder_.front();
        return AudioAutoAdvance::PlayNext;
    }
    // 一轮随机播放结束：重新洗牌，并保证新首曲不是上一轮末曲。
    const size_t previousLast = current_;
    ++shuffleSeed_;
    RebuildOrderInternal();
    if (playbackOrder_.size() > 1 && playbackOrder_.front() == previousLast) {
        std::swap(playbackOrder_.front(), playbackOrder_.back());
    }
    current_ = playbackOrder_.front();
    return AudioAutoAdvance::ReshuffleAndRestart;
}

void AudioQueue::SetPlayMode(AudioPlayMode mode) {
    if (playMode_ == mode) {
        return;
    }
    const bool wasShuffle = playMode_ == AudioPlayMode::Shuffle;
    playMode_ = mode;
    if (mode == AudioPlayMode::Shuffle) {
        ++shuffleSeed_;
    }
    // 进出随机播放都需要重建播放顺序；顺序循环与单曲循环共用文件名顺序。
    if (wasShuffle || mode == AudioPlayMode::Shuffle) {
        RebuildOrder();
    }
}

void AudioQueue::RebuildOrder() {
    RebuildOrderInternal();
}

void AudioQueue::RebuildOrderInternal() {
    const Stopwatch orderStopwatch;
    playbackOrder_.clear();
    playbackOrder_.reserve(tracks_.size());
    for (size_t index = 0; index < tracks_.size(); ++index) {
        if (hidden_[index] == 0) {
            playbackOrder_.push_back(index);
        }
    }
    if (playbackOrder_.empty()) {
        current_ = 0;
    } else {
        if (playMode_ == AudioPlayMode::Shuffle) {
            // 当前曲目固定在顺序首位，保证切换随机时正在播放的曲目不中断。
            const auto currentIt =
                std::find(playbackOrder_.begin(), playbackOrder_.end(), current_);
            if (currentIt != playbackOrder_.end()) {
                std::rotate(playbackOrder_.begin(), currentIt, currentIt + 1);
            }
            std::vector<size_t> rest(playbackOrder_.begin() + 1, playbackOrder_.end());
            ShuffleRemaining(rest);
            std::copy(rest.begin(), rest.end(), playbackOrder_.begin() + 1);
        }
        if (current_ >= hidden_.size() || hidden_[current_] != 0) {
            current_ = playbackOrder_.front();
        }
    }
    const double elapsedMs = orderStopwatch.ElapsedMs();
    PerfLogEvent("audio_queue_build_ms", elapsedMs);
    PerfRecordSample("audio_queue_build_ms", elapsedMs);
}

void AudioQueue::ShuffleRemaining(std::vector<size_t>& order) {
    std::mt19937_64 generator(shuffleSeed_);
    std::shuffle(order.begin(), order.end(), generator);
}

uint64_t AudioQueue::MarkCurrentPendingDelete() { return MarkPendingDeleteAt(current_); }

uint64_t AudioQueue::MarkPendingDeleteAt(size_t trackIndex) {
    if (tracks_.empty() || trackIndex >= tracks_.size() || hidden_[trackIndex] != 0) {
        return 0;
    }
    const auto orderIt =
        std::find(playbackOrder_.begin(), playbackOrder_.end(), trackIndex);
    if (orderIt == playbackOrder_.end()) {
        return 0;
    }
    const size_t orderPosition = static_cast<size_t>(orderIt - playbackOrder_.begin());
    PendingDeleteRecord record;
    record.trackIndex = trackIndex;
    record.orderPosition = orderPosition;
    if (trackIndex == current_) {
        if (orderPosition + 1 < playbackOrder_.size()) {
            record.successorIndex = playbackOrder_[orderPosition + 1];
            record.hasSuccessor = true;
        } else if (orderPosition > 0) {
            record.successorIndex = playbackOrder_[orderPosition - 1];
            record.hasSuccessor = true;
        }
    }
    const uint64_t token = nextDeleteToken_++;
    pendingDeletes_[token] = record;
    hidden_[trackIndex] = 1;
    // 仅从播放顺序中移除待删项，保留其余顺序，避免随机模式删除触发重洗。
    playbackOrder_.erase(orderIt);
    return token;
}

void AudioQueue::CommitDelete(uint64_t token) {
    const auto found = pendingDeletes_.find(token);
    if (found == pendingDeletes_.end()) {
        return;
    }
    const PendingDeleteRecord record = found->second;
    pendingDeletes_.erase(found);
    const size_t index = record.trackIndex;
    if (index >= tracks_.size()) {
        RebuildOrderInternal();
        return;
    }
    tracks_.erase(tracks_.begin() + static_cast<ptrdiff_t>(index));
    hidden_.erase(hidden_.begin() + static_cast<ptrdiff_t>(index));
    for (auto& entry : pendingDeletes_) {
        if (entry.second.trackIndex > index) {
            --entry.second.trackIndex;
        }
        if (entry.second.hasSuccessor && entry.second.successorIndex > index) {
            --entry.second.successorIndex;
        }
    }
    for (size_t& value : playbackOrder_) {
        if (value > index) {
            --value;
        }
    }
    if (tracks_.empty() || playbackOrder_.empty()) {
        current_ = 0;
        return;
    }
    if (index < current_) {
        --current_;
    } else if (index == current_) {
        size_t chosen = playbackOrder_.front();
        if (record.hasSuccessor) {
            const size_t candidate =
                record.successorIndex > index ? record.successorIndex - 1 : record.successorIndex;
            if (candidate < hidden_.size() && hidden_[candidate] == 0 &&
                std::find(playbackOrder_.begin(), playbackOrder_.end(), candidate) !=
                    playbackOrder_.end()) {
                chosen = candidate;
            }
        }
        current_ = chosen;
    }
    // 删除后当前位置必须落在可见项上。
    if (current_ >= hidden_.size() || hidden_[current_] != 0) {
        current_ = playbackOrder_.front();
    }
}

size_t AudioQueue::RollbackDelete(uint64_t token) {
    const auto found = pendingDeletes_.find(token);
    if (found == pendingDeletes_.end()) {
        return 0;
    }
    const PendingDeleteRecord record = found->second;
    pendingDeletes_.erase(found);
    const size_t index = record.trackIndex;
    if (index < hidden_.size()) {
        hidden_[index] = 0;
    }
    if (std::find(playbackOrder_.begin(), playbackOrder_.end(), index) ==
        playbackOrder_.end()) {
        const size_t position = std::min(record.orderPosition, playbackOrder_.size());
        playbackOrder_.insert(playbackOrder_.begin() + static_cast<ptrdiff_t>(position),
                              index);
    }
    return index;
}

bool AudioQueue::IsPendingDelete(uint64_t token) const {
    return pendingDeletes_.find(token) != pendingDeletes_.end();
}

void AudioQueue::UpdateTrackInfo(size_t index, AudioTags tags, AudioCodecInfo codec,
                                 double durationSeconds) {
    if (index >= tracks_.size()) {
        return;
    }
    tracks_[index].tags = std::move(tags);
    tracks_[index].codec = codec;
    if (durationSeconds > 0.0) {
        tracks_[index].durationSeconds = durationSeconds;
    }
    tracks_[index].metadataResolved = true;
}

}  // namespace mediapeek
