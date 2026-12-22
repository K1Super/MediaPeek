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

#include "domain/image/image_data.h"

namespace mediapeek {

struct ImageLoadResult {
    uint64_t generation = 0;
    std::wstring path;
    std::unique_ptr<ImageData> image;
    std::wstring error;
    double totalMs = 0.0;
};

// 单一后台解码线程。新请求会覆盖尚未开始的旧请求，已开始的旧请求完成后按 generation 丢弃。
class ImageLoader {
public:
    ImageLoader(HWND notifyWindow, UINT readyMessage);
    ~ImageLoader();

    ImageLoader(const ImageLoader&) = delete;
    ImageLoader& operator=(const ImageLoader&) = delete;

    uint64_t Load(const std::wstring& path);
    // 使在途与排队解码失效：迟到的结果因 generation 不匹配被丢弃。
    void Cancel();
    // 有界等待 worker 退出；超时则置 abandoned 并 detach。
    // 返回 false 时调用方必须 release 所有权，不能析构本对象。
    bool Shutdown();
    bool abandoned() const { return abandoned_.load(); }

private:
    struct Request {
        uint64_t generation = 0;
        std::wstring path;
    };

    void WorkerLoop(std::stop_token stopToken);

    std::atomic<HWND> notifyWindow_{nullptr};
    UINT readyMessage_ = 0;
    std::jthread worker_;
    std::mutex mutex_;
    std::condition_variable_any condition_;
    std::optional<Request> pending_;
    std::atomic<uint64_t> generation_{0};
    std::atomic<bool> shuttingDown_{false};
    std::mutex exitMutex_;
    std::condition_variable exitCondition_;
    bool exited_ = false;
    std::atomic<bool> abandoned_{false};
};

}  // namespace mediapeek
