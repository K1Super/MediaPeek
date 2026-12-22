#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "domain/image/image_data.h"

namespace mediapeek {

struct CoverResult {
    uint64_t serial = 0;
    std::wstring path;
    std::unique_ptr<ImageData> image;
    // 编码字节保留给图形设备恢复后的重解码；解码失败时为空。
    std::vector<uint8_t> encoded;
    std::wstring error;
};

// 封面解码：嵌入封面优先，其次同目录固定名封面；WIC 解码到最长边 ≤1024。
// 独立 MTA 线程串行处理，结果按 serial 丢弃过期请求。
class CoverCache {
public:
    CoverCache(HWND notifyWindow, UINT readyMessage);
    ~CoverCache();

    CoverCache(const CoverCache&) = delete;
    CoverCache& operator=(const CoverCache&) = delete;

    void RequestFile(const std::wstring& path, uint64_t serial);
    // 设备恢复后从保留的编码字节重解码，不再读取文件。
    void RequestBytes(std::vector<uint8_t> bytes, const std::wstring& path, uint64_t serial);
    void Reset();
    // 有界等待线程退出；超时置 abandoned，调用方必须 release 所有权。
    bool Shutdown();
    bool abandoned() const { return abandoned_.load(); }

private:
    struct Request {
        uint64_t serial = 0;
        std::wstring path;
        std::vector<uint8_t> bytes;
        bool fromBytes = false;
    };

    void WorkerLoop(std::stop_token stopToken);
    void PostResult(std::unique_ptr<CoverResult> result) const;

    std::atomic<HWND> notifyWindow_{nullptr};
    UINT readyMessage_ = 0;
    std::jthread worker_;
    std::mutex mutex_;
    std::condition_variable_any condition_;
    std::optional<Request> pending_;
    std::atomic<uint64_t> latestSerial_{0};
    std::mutex exitMutex_;
    std::condition_variable exitCondition_;
    bool exited_ = false;
    std::atomic<bool> abandoned_{false};
};

}  // namespace mediapeek
