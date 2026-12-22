#include "playback/audio/cover_cache.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <utility>

#include "domain/audio/tags/tag_reader.h"
#include "foundation/diagnostics/perf.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/platform/path_utils.h"

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

constexpr auto kShutdownJoinTimeout = std::chrono::milliseconds(250);
constexpr size_t kMaxCoverBytes = 12u * 1024u * 1024u;
constexpr uint32_t kMaxCoverEdge = 1024;

const wchar_t* kSidecarNames[] = {L"cover", L"folder", L"front", L"album", L"albumart"};
const wchar_t* kSidecarExtensions[] = {L".jpg", L".jpeg", L".png", L".bmp"};

std::wstring JoinPath(const std::wstring& directory, const std::wstring& name) {
    std::wstring result = directory;
    if (!result.empty() && result.back() != L'\\' && result.back() != L'/') {
        result.push_back(L'\\');
    }
    result.append(name);
    return result;
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 ||
        static_cast<uint64_t>(size.QuadPart) > kMaxCoverBytes) {
        CloseHandle(file);
        return false;
    }
    bytes.resize(static_cast<size_t>(size.QuadPart));
    size_t offset = 0;
    while (offset < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(
            std::min<size_t>(bytes.size() - offset, 1u << 20));
        DWORD read = 0;
        if (!ReadFile(file, bytes.data() + offset, chunk, &read, nullptr) || read == 0) {
            CloseHandle(file);
            bytes.clear();
            return false;
        }
        offset += read;
    }
    CloseHandle(file);
    return true;
}

std::wstring FindSidecarCover(const std::wstring& directory) {
    for (const wchar_t* name : kSidecarNames) {
        for (const wchar_t* extension : kSidecarExtensions) {
            const std::wstring candidate =
                JoinPath(directory, std::wstring(name) + extension);
            const DWORD attributes = GetFileAttributesW(candidate.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES &&
                (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                return candidate;
            }
        }
    }
    return {};
}

bool DecodeCoverBytes(const std::vector<uint8_t>& bytes, ImageData& image) {
    if (bytes.empty() || bytes.size() > kMaxCoverBytes) {
        return false;
    }
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),
                                            static_cast<DWORD>(bytes.size())))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return false;
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0) {
        return false;
    }
    ComPtr<IWICBitmapSource> source = frame;
    if (std::max(width, height) > kMaxCoverEdge) {
        const double scale =
            static_cast<double>(kMaxCoverEdge) / static_cast<double>(std::max(width, height));
        const UINT targetWidth = std::max(1u, static_cast<UINT>(width * scale + 0.5));
        const UINT targetHeight = std::max(1u, static_cast<UINT>(height * scale + 0.5));
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(frame.Get(), targetWidth, targetHeight,
                                      WICBitmapInterpolationModeFant))) {
            return false;
        }
        source = scaler;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return false;
    }
    UINT pixelWidth = 0;
    UINT pixelHeight = 0;
    if (FAILED(converter->GetSize(&pixelWidth, &pixelHeight)) || pixelWidth == 0 ||
        pixelHeight == 0) {
        return false;
    }
    image.width = pixelWidth;
    image.height = pixelHeight;
    image.stride = pixelWidth * 4;
    image.pixels.resize(static_cast<size_t>(image.stride) * pixelHeight);
    return SUCCEEDED(converter->CopyPixels(nullptr, image.stride,
                                           static_cast<UINT>(image.pixels.size()),
                                           image.pixels.data()));
}

}  // namespace

CoverCache::CoverCache(HWND notifyWindow, UINT readyMessage)
    : notifyWindow_(notifyWindow), readyMessage_(readyMessage) {
    worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
}

CoverCache::~CoverCache() { Shutdown(); }

bool CoverCache::Shutdown() {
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

void CoverCache::RequestFile(const std::wstring& path, uint64_t serial) {
    latestSerial_ = serial;
    Request request;
    request.serial = serial;
    request.path = path;
    {
        std::lock_guard lock(mutex_);
        pending_ = std::move(request);
    }
    condition_.notify_one();
}

void CoverCache::RequestBytes(std::vector<uint8_t> bytes, const std::wstring& path,
                              uint64_t serial) {
    latestSerial_ = serial;
    Request request;
    request.serial = serial;
    request.path = path;
    request.bytes = std::move(bytes);
    request.fromBytes = true;
    {
        std::lock_guard lock(mutex_);
        pending_ = std::move(request);
    }
    condition_.notify_one();
}

void CoverCache::Reset() {
    ++latestSerial_;
    {
        std::lock_guard lock(mutex_);
        pending_.reset();
    }
    condition_.notify_all();
}

void CoverCache::PostResult(std::unique_ptr<CoverResult> result) const {
    const HWND window = notifyWindow_.load();
    if (window == nullptr || !result) {
        return;
    }
    if (PostMessageW(window, readyMessage_, 0, reinterpret_cast<LPARAM>(result.get()))) {
        result.release();
    }
}

void CoverCache::WorkerLoop(std::stop_token stopToken) {
    const auto markExited = [this] {
        {
            std::lock_guard lock(exitMutex_);
            exited_ = true;
        }
        exitCondition_.notify_all();
    };
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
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
        if (request.serial != latestSerial_) {
            continue;
        }
        std::vector<uint8_t> bytes = std::move(request.bytes);
        if (!request.fromBytes) {
            const TagReadResult tags = ReadAudioTags(request.path);
            if (tags.ok && !tags.coverBytes.empty() &&
                tags.coverBytes.size() <= kMaxCoverBytes) {
                bytes = tags.coverBytes;
            }
            if (bytes.empty()) {
                const std::wstring sidecar =
                    FindSidecarCover(GetParentDirectory(request.path));
                if (!sidecar.empty()) {
                    if (!ReadFileBytes(sidecar, bytes)) {
                        bytes.clear();
                    }
                }
            }
        }
        auto result = std::make_unique<CoverResult>();
        result->serial = request.serial;
        result->path = request.path;
        if (!bytes.empty() && request.serial == latestSerial_) {
            const Stopwatch coverStopwatch;
            auto image = std::make_unique<ImageData>();
            const bool decoded = DecodeCoverBytes(bytes, *image);
            const double coverMs = coverStopwatch.ElapsedMs();
            PerfLogEvent("audio_cover_ms", coverMs);
            PerfRecordSample("audio_cover_ms", coverMs);
            if (decoded) {
                result->image = std::move(image);
                result->encoded = std::move(bytes);
            } else {
                result->error = L"封面解码失败";
            }
        }
        if (request.serial != latestSerial_) {
            continue;
        }
        PostResult(std::move(result));
    }
    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    markExited();
}

}  // namespace mediapeek
