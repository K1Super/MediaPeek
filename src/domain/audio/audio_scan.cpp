#include "domain/audio/audio_scan.h"

#include <objbase.h>
#include <shlwapi.h>

#include <algorithm>
#include <chrono>
#include <utility>

#include "foundation/diagnostics/perf.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/messages/app_messages.h"
#include "domain/audio/tags/tag_reader.h"
#include "foundation/platform/path_utils.h"

namespace mediapeek {
namespace {

constexpr auto kShutdownJoinTimeout = std::chrono::milliseconds(250);
constexpr size_t kMaxTracks = 5000;
constexpr size_t kTagBatchSize = 32;

std::wstring JoinPath(const std::wstring& directory, const wchar_t* name) {
    std::wstring result = directory;
    if (!result.empty() && result.back() != L'\\' && result.back() != L'/') {
        result.push_back(L'\\');
    }
    result.append(name);
    return result;
}

AudioFormat FormatFromExtension(const std::wstring& path) {
    const std::wstring extension = GetExtension(path);
    if (extension == L".flac") {
        return AudioFormat::Flac;
    }
    if (extension == L".mp3") {
        return AudioFormat::Mp3;
    }
    if (extension == L".m4a") {
        return AudioFormat::M4a;
    }
    if (extension == L".ogg") {
        return AudioFormat::Ogg;
    }
    if (extension == L".opus") {
        return AudioFormat::Opus;
    }
    if (extension == L".wav") {
        return AudioFormat::Wav;
    }
    if (extension == L".wma") {
        return AudioFormat::Wma;
    }
    return AudioFormat::Unknown;
}

}  // namespace

AudioScan::AudioScan(HWND notifyWindow) : notifyWindow_(notifyWindow) {
    worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
}

AudioScan::~AudioScan() { Shutdown(); }

bool AudioScan::Shutdown() {
    if (abandoned_.load()) {
        return false;
    }
    notifyWindow_.store(nullptr);
    condition_.notify_all();
    worker_.request_stop();
    if (!worker_.joinable()) {
        return true;
    }
    bool exited = false;
    {
        std::unique_lock lock(exitMutex_);
        exited = exitCondition_.wait_for(lock, kShutdownJoinTimeout,
                                         [this] { return exited_; });
    }
    if (exited) {
        worker_.join();
        return true;
    }
    abandoned_ = true;
    worker_.detach();
    return false;
}

void AudioScan::Request(const std::wstring& directory, const std::wstring& targetPath,
                        uint64_t generation) {
    // 新请求同时成为回投过滤基线；否则首次请求的 generation 会被旧基线永久丢弃。
    latestGeneration_.store(generation);
    ScanRequest request;
    request.generation = generation;
    request.directory = directory;
    request.targetPath = targetPath;
    {
        std::lock_guard lock(mutex_);
        pending_ = std::move(request);
    }
    condition_.notify_one();
}

void AudioScan::Reset() {
    ++latestGeneration_;
    {
        std::lock_guard lock(mutex_);
        pending_.reset();
    }
    condition_.notify_all();
}

void AudioScan::PostBatch(const ScanRequest& request,
                          const std::vector<AudioTrackInfo>& tracks, bool truncated) {
    if (request.generation != latestGeneration_) {
        return;
    }
    const HWND window = notifyWindow_.load();
    if (window == nullptr) {
        return;
    }
    auto result = std::make_unique<AudioScanBatch>();
    result->generation = request.generation;
    result->directory = request.directory;
    result->targetPath = request.targetPath;
    result->tracks = tracks;
    result->truncated = truncated;
    if (PostMessageW(window, WM_APP_AUDIO_SCAN_BATCH, 0,
                     reinterpret_cast<LPARAM>(result.get()))) {
        result.release();
    }
}

void AudioScan::PostTags(const ScanRequest& request, std::vector<AudioTagUpdate> updates,
                         bool last) {
    if (request.generation != latestGeneration_) {
        return;
    }
    const HWND window = notifyWindow_.load();
    if (window == nullptr) {
        return;
    }
    auto result = std::make_unique<AudioTagBatch>();
    result->generation = request.generation;
    result->directory = request.directory;
    result->updates = std::move(updates);
    result->last = last;
    if (PostMessageW(window, WM_APP_AUDIO_TAGS_BATCH, 0,
                     reinterpret_cast<LPARAM>(result.get()))) {
        result.release();
    }
}

void AudioScan::PostDone(const ScanRequest& request) {
    if (request.generation != latestGeneration_) {
        return;
    }
    const HWND window = notifyWindow_.load();
    if (window == nullptr) {
        return;
    }
    auto result = std::make_unique<AudioScanDone>();
    result->generation = request.generation;
    result->directory = request.directory;
    if (PostMessageW(window, WM_APP_AUDIO_SCAN_DONE, 0,
                     reinterpret_cast<LPARAM>(result.get()))) {
        result.release();
    }
}

void AudioScan::WorkerLoop(std::stop_token stopToken) {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto markExited = [this] {
        {
            std::lock_guard lock(exitMutex_);
            exited_ = true;
        }
        exitCondition_.notify_all();
    };
    for (;;) {
        ScanRequest request;
        {
            std::unique_lock lock(mutex_);
            condition_.wait(lock, stopToken, [this] { return pending_.has_value(); });
            if (stopToken.stop_requested()) {
                break;
            }
            request = std::move(*pending_);
            pending_.reset();
        }

        const Stopwatch pathStopwatch;
        std::wstring pattern = request.directory;
        if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') {
            pattern.push_back(L'\\');
        }
        pattern.push_back(L'*');

        std::vector<AudioTrackInfo> tracks;
        bool truncated = false;
        WIN32_FIND_DATAW data{};
        HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                        FindExSearchNameMatch, nullptr,
                                        FIND_FIRST_EX_LARGE_FETCH);
        if (handle != INVALID_HANDLE_VALUE) {
            for (;;) {
                if (stopToken.stop_requested() ||
                    request.generation != latestGeneration_) {
                    break;
                }
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                    (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) ==
                        0 &&
                    ClassifyMediaExtension(data.cFileName) == MediaKind::Audio) {
                    if (tracks.size() >= kMaxTracks) {
                        truncated = true;
                        break;
                    }
                    AudioTrackInfo track;
                    track.path = JoinPath(request.directory, data.cFileName);
                    track.fileName = data.cFileName;
                    track.format = FormatFromExtension(track.path);
                    tracks.push_back(std::move(track));
                }
                if (!FindNextFileW(handle, &data)) {
                    break;
                }
            }
            FindClose(handle);
        }
        if (stopToken.stop_requested()) {
            break;
        }
        std::sort(tracks.begin(), tracks.end(),
                  [](const AudioTrackInfo& left, const AudioTrackInfo& right) {
                      return StrCmpLogicalW(left.fileName.c_str(),
                                            right.fileName.c_str()) < 0;
                  });
        PostBatch(request, tracks, truncated);
        const double pathElapsedMs = pathStopwatch.ElapsedMs();
        PerfLogEvent("audio_scan_ms", pathElapsedMs);
        PerfLogInteger("audio_scan_tracks", static_cast<long long>(tracks.size()));
        if (request.generation != latestGeneration_) {
            continue;
        }

        // 标签阶段在路径阶段之后串行执行：单曲读取有上限，按批回投。
        const Stopwatch tagStopwatch;
        std::vector<AudioTagUpdate> updates;
        for (size_t index = 0; index < tracks.size(); ++index) {
            if (stopToken.stop_requested() ||
                request.generation != latestGeneration_) {
                break;
            }
            const TagReadResult tags = ReadAudioTags(tracks[index].path);
            if (tags.ok) {
                AudioTagUpdate update;
                update.index = index;
                update.path = tracks[index].path;
                update.tags = tags.tags;
                update.codec = tags.codec;
                update.durationSeconds = tags.durationSeconds;
                updates.push_back(std::move(update));
            }
            const bool last = index + 1 == tracks.size();
            if (updates.size() >= kTagBatchSize || (last && !updates.empty())) {
                PostTags(request, std::move(updates), last);
                updates.clear();
                if (request.generation != latestGeneration_) {
                    break;
                }
            }
        }
        PostDone(request);
        const double tagElapsedMs = tagStopwatch.ElapsedMs();
        PerfLogEvent("audio_tags_ms", tagElapsedMs);
        PerfLogEvent("audio_scan_total_ms", pathElapsedMs + tagElapsedMs);
    }
    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    markExited();
}

}  // namespace mediapeek
