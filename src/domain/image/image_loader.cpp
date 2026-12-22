#include "domain/image/image_loader.h"

#include <objbase.h>

#include <chrono>
#include <utility>

#include "foundation/diagnostics/perf.h"
#include "domain/image/wic_decoder.h"

namespace mediapeek {
namespace {

constexpr auto kShutdownJoinTimeout = std::chrono::milliseconds(250);

}  // namespace

ImageLoader::ImageLoader(HWND notifyWindow, UINT readyMessage)
    : notifyWindow_(notifyWindow), readyMessage_(readyMessage) {
    worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
}

ImageLoader::~ImageLoader() {
    Shutdown();
}

uint64_t ImageLoader::Load(const std::wstring& path) {
    const uint64_t generation = generation_.fetch_add(1) + 1;
    {
        std::lock_guard lock(mutex_);
        pending_ = Request{generation, path};
    }
    condition_.notify_one();
    return generation;
}

void ImageLoader::Cancel() {
    generation_.fetch_add(1);
    {
        std::lock_guard lock(mutex_);
        pending_.reset();
    }
    condition_.notify_one();
}

bool ImageLoader::Shutdown() {
    if (shuttingDown_.exchange(true)) {
        return !abandoned_.load();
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
    // WIC 解码不可取消：为避免窗口线程长时间阻塞，放弃所有权并泄漏对象。
    abandoned_ = true;
    worker_.detach();
    return false;
}

void ImageLoader::WorkerLoop(std::stop_token stopToken) {
    const auto markExited = [this] {
        {
            std::lock_guard lock(exitMutex_);
            exited_ = true;
        }
        exitCondition_.notify_all();
    };
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(comResult)) {
        markExited();
        return;
    }
    for (;;) {
        Request request;
        {
            std::unique_lock lock(mutex_);
            condition_.wait(lock, stopToken, [this] { return pending_.has_value(); });
            if (stopToken.stop_requested()) {
                break;
            }
            request = std::move(*pending_);
            pending_.reset();
        }

        Stopwatch stopwatch;
        auto result = std::make_unique<ImageLoadResult>();
        result->generation = request.generation;
        result->path = request.path;
        result->image = std::make_unique<ImageData>();
        if (!DecodeImageWithWic(request.path, *result->image, result->error)) {
            result->image.reset();
        }
        result->totalMs = stopwatch.ElapsedMs();

        if (stopToken.stop_requested()) {
            break;
        }
        if (request.generation != generation_.load()) {
            continue;
        }
        const HWND notifyWindow = notifyWindow_.load();
        if (notifyWindow == nullptr) {
            continue;
        }
        if (PostMessageW(notifyWindow, readyMessage_, 0,
                         reinterpret_cast<LPARAM>(result.get()))) {
            result.release();
        }
    }
    CoUninitialize();
    markExited();
}

}  // namespace mediapeek
