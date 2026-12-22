#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "domain/audio/audio_track.h"

namespace mediapeek {

// 路径阶段结果：一次给出目录内全部音频路径，收到即可建立队列起播。
struct AudioScanBatch {
    uint64_t generation = 0;
    std::wstring directory;
    std::wstring targetPath;
    std::vector<AudioTrackInfo> tracks;
    bool truncated = false;
};

struct AudioTagUpdate {
    size_t index = 0;
    // 稳定路径用于队列删除后按身份定位曲目，避免使用已漂移的下标。
    std::wstring path;
    AudioTags tags;
    AudioCodecInfo codec;
    double durationSeconds = 0.0;
};

// 标签阶段结果：固定 32 条一批，界面渐进更新。
struct AudioTagBatch {
    uint64_t generation = 0;
    std::wstring directory;
    std::vector<AudioTagUpdate> updates;
    bool last = false;
};

struct AudioScanDone {
    uint64_t generation = 0;
    std::wstring directory;
};

// 独立音频目录扫描线程：非递归、跳过隐藏/系统文件、最多 5000 首。
// 路径阶段完成即回投；标签阶段在后台继续，按批次回投。
class AudioScan {
public:
    explicit AudioScan(HWND notifyWindow);
    ~AudioScan();

    AudioScan(const AudioScan&) = delete;
    AudioScan& operator=(const AudioScan&) = delete;

    void Request(const std::wstring& directory, const std::wstring& targetPath,
                 uint64_t generation);
    void Reset();
    // 有界等待线程退出；超时置 abandoned，调用方必须 release 所有权。
    bool Shutdown();
    bool abandoned() const { return abandoned_.load(); }

private:
    struct ScanRequest {
        uint64_t generation = 0;
        std::wstring directory;
        std::wstring targetPath;
    };

    void WorkerLoop(std::stop_token stopToken);
    void PostBatch(const ScanRequest& request, const std::vector<AudioTrackInfo>& tracks,
                   bool truncated);
    void PostTags(const ScanRequest& request, std::vector<AudioTagUpdate> updates, bool last);
    void PostDone(const ScanRequest& request);

    std::atomic<HWND> notifyWindow_{nullptr};
    std::jthread worker_;
    std::mutex mutex_;
    std::condition_variable_any condition_;
    std::optional<ScanRequest> pending_;
    std::atomic<uint64_t> latestGeneration_{0};
    std::mutex exitMutex_;
    std::condition_variable exitCondition_;
    bool exited_ = false;
    std::atomic<bool> abandoned_{false};
};

}  // namespace mediapeek
