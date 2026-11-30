#include "image/image_loader.h"

#include <objbase.h>

#include <utility>

#include "diagnostics/perf.h"
#include "image/wic_decoder.h"

namespace mediapeek {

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

void ImageLoader::Shutdown() {
    if (shuttingDown_.exchange(true)) {
        return;
    }
    worker_.request_stop();
    condition_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void ImageLoader::WorkerLoop(std::stop_token stopToken) {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(comResult)) {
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

        if (request.generation != generation_.load()) {
            continue;
        }
        if (PostMessageW(notifyWindow_, readyMessage_, 0,
                         reinterpret_cast<LPARAM>(result.get()))) {
            result.release();
        }
    }
    CoUninitialize();
}

}  // namespace mediapeek
