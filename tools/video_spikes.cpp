// 开发期 libmpv/D3D11 能力验证工具：只读取本地测试夹具，不进入应用发布产物。
// 所有 mpv 调用都在本工具的单一主线程执行；渲染使用独立离屏纹理，不创建窗口。

#include <windows.h>

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "foundation/diagnostics/perf.h"
#include "foundation/mpv/mpv_api.h"

namespace mediapeek {
MpvApi g_api;
}

namespace {

using Microsoft::WRL::ComPtr;
using mediapeek::g_api;

using GetPropertyFn = int (*)(mpv_handle*, const char*, mpv_format, void*);

constexpr int kRenderWidth = 1280;
constexpr int kRenderHeight = 720;

std::atomic<uint64_t> g_commandToken{1};

struct EngineConfig {
    std::string hwdec = "auto-safe";
    std::string cache = "yes";
    std::string vo = "libmpv";
    bool stopBeforeSwitch = false;
};

EngineConfig g_engineConfig;

uint64_t NowMs() {
    LARGE_INTEGER frequency{};
    LARGE_INTEGER counter{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return static_cast<uint64_t>(
        static_cast<double>(counter.QuadPart) * 1000.0 /
        static_cast<double>(frequency.QuadPart));
}

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                           static_cast<int>(text.size()), nullptr, 0,
                                           nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring FromUtf8(const char* text) {
    if (text == nullptr || *text == '\0') {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1) {
        return {};
    }
    std::wstring result(static_cast<size_t>(length - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length);
    return result;
}

struct D3DDevice {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;

    bool Initialize() {
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                       static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                       &device, &level, &context);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                   &device, &level, &context);
        }
        return SUCCEEDED(hr) && device != nullptr && context != nullptr;
    }

    ComPtr<ID3D11Texture2D> CreateTexture() {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = kRenderWidth;
        description.Height = kRenderHeight;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(device->CreateTexture2D(&description, nullptr, &texture))) {
            return nullptr;
        }
        return texture;
    }
};

struct LoadStages {
    uint64_t commandReplyMs = 0;
    uint64_t startFileMs = 0;
    uint64_t fileLoadedMs = 0;
    bool sawStartFile = false;
};

struct Engine {
    mpv_handle* handle = nullptr;
    mpv_render_context* render = nullptr;
    ComPtr<ID3D11Texture2D> texture;
    GetPropertyFn getProperty = nullptr;

    bool Create(D3DDevice& gpu, bool audioEnabled, const char* aid = nullptr,
                bool muted = false) {
        handle = g_api.create();
        if (handle == nullptr) {
            return false;
        }
        const auto option = [this](const char* name, const char* value) {
            g_api.set_option_string(handle, name, value);
        };
        option("vo", g_engineConfig.vo.c_str());
        option("gpu-api", "d3d11");
        option("hwdec", g_engineConfig.hwdec.c_str());
        option("cache", g_engineConfig.cache.c_str());
        option("keep-open", "yes");
        option("idle", "yes");
        option("pause", "yes");
        option("config", "no");
        option("osc", "no");
        option("osd-level", "0");
        option("input-default-bindings", "no");
        option("input-vo-keyboard", "no");
        option("force-window", "no");
        option("terminal", "no");
        option("audio-client-name", "MediaPeekSpike");
        option("audio", audioEnabled ? "yes" : "no");
        option("volume", "0");
        option("keepaspect", "yes");
        option("video-rotate", "0");
        if (aid != nullptr) {
            option("aid", aid);
        }
        if (muted) {
            option("mute", "yes");
        }
        if (g_api.initialize(handle) < 0) {
            g_api.terminate_destroy(handle);
            handle = nullptr;
            return false;
        }
        mpv_d3d11_init_params initParameters{};
        initParameters.device = gpu.device.Get();
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_D3D11)},
            {MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &initParameters},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        if (g_api.render_context_create(&render, handle, params) < 0) {
            g_api.terminate_destroy(handle);
            handle = nullptr;
            return false;
        }
        texture = gpu.CreateTexture();
        getProperty = reinterpret_cast<GetPropertyFn>(
            GetProcAddress(g_api.module, "mpv_get_property"));
        return texture != nullptr && getProperty != nullptr;
    }

    void Destroy() {
        if (render != nullptr) {
            g_api.render_context_free(render);
            render = nullptr;
        }
        if (handle != nullptr) {
            g_api.terminate_destroy(handle);
            handle = nullptr;
        }
        texture.Reset();
    }

    bool RunCommand(const std::vector<std::string>& args, std::wstring& error,
                    uint64_t timeoutMs) {
        std::vector<const char*> argv;
        argv.reserve(args.size() + 1);
        for (const std::string& arg : args) {
            argv.push_back(arg.c_str());
        }
        argv.push_back(nullptr);
        const uint64_t token = g_commandToken.fetch_add(1);
        if (g_api.command_async(handle, token, argv.data()) < 0) {
            error = L"command_async 入队失败";
            return false;
        }
        const uint64_t deadline = NowMs() + timeoutMs;
        while (NowMs() < deadline) {
            mpv_event* event = g_api.wait_event(handle, 0.02);
            if (event == nullptr) {
                continue;
            }
            if (event->event_id == MPV_EVENT_COMMAND_REPLY && event->reply_userdata == token) {
                if (event->error < 0) {
                    error = L"命令失败：" + FromUtf8(g_api.error_string(event->error));
                    return false;
                }
                return true;
            }
        }
        error = L"命令回复超时";
        return false;
    }

    bool LoadAndWait(const std::wstring& path, uint64_t timeoutMs, std::wstring& error,
                     LoadStages* stages = nullptr) {
        const std::string utf8Path = ToUtf8(path);
        const char* argv[] = {"loadfile", utf8Path.c_str(), "replace", nullptr};
        const uint64_t token = g_commandToken.fetch_add(1);
        const uint64_t started = NowMs();
        if (stages != nullptr) {
            *stages = {};
        }
        if (g_api.command_async(handle, token, argv) < 0) {
            error = L"loadfile 入队失败";
            return false;
        }
        bool replied = false;
        bool loaded = false;
        const uint64_t deadline = started + timeoutMs;
        while (NowMs() < deadline) {
            mpv_event* event = g_api.wait_event(handle, 0.02);
            if (event == nullptr) {
                continue;
            }
            if (event->event_id == MPV_EVENT_COMMAND_REPLY && event->reply_userdata == token) {
                replied = true;
                if (stages != nullptr) {
                    stages->commandReplyMs = NowMs() - started;
                }
                if (event->error < 0) {
                    error = L"loadfile 失败：" + FromUtf8(g_api.error_string(event->error));
                    return false;
                }
            } else if (event->event_id == MPV_EVENT_START_FILE) {
                if (stages != nullptr) {
                    stages->startFileMs = NowMs() - started;
                    stages->sawStartFile = true;
                }
            } else if (event->event_id == MPV_EVENT_FILE_LOADED) {
                loaded = true;
                if (stages != nullptr) {
                    stages->fileLoadedMs = NowMs() - started;
                }
            } else if (event->event_id == MPV_EVENT_END_FILE) {
                const auto* end = static_cast<const mpv_event_end_file*>(event->data);
                if (end != nullptr && end->reason == MPV_END_FILE_REASON_ERROR) {
                    error = L"END_FILE 错误：" + std::to_wstring(end->error);
                    return false;
                }
            }
            if (replied && loaded) {
                return true;
            }
        }
        error = L"文件加载超时";
        return false;
    }

    bool RenderFirstFrame(uint64_t timeoutMs) {
        const uint64_t deadline = NowMs() + timeoutMs;
        while (NowMs() < deadline) {
            const uint64_t flags = g_api.render_context_update(render);
            if ((flags & MPV_RENDER_UPDATE_FRAME) != 0) {
                mpv_d3d11_fbo fbo{};
                fbo.tex = texture.Get();
                int blockForTargetTime = 0;
                mpv_render_param params[] = {
                    {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
                    {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTargetTime},
                    {MPV_RENDER_PARAM_INVALID, nullptr},
                };
                if (g_api.render_context_render(render, params) >= 0) {
                    g_api.render_context_report_swap(render);
                    return true;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    }

    double GetDouble(const char* name, double fallback = 0.0) const {
        double value = fallback;
        if (getProperty == nullptr ||
            getProperty(handle, name, MPV_FORMAT_DOUBLE, &value) < 0) {
            return fallback;
        }
        return value;
    }

    int64_t GetInt64(const char* name, int64_t fallback = 0) const {
        int64_t value = fallback;
        if (getProperty == nullptr ||
            getProperty(handle, name, MPV_FORMAT_INT64, &value) < 0) {
            return fallback;
        }
        return value;
    }

    std::string GetString(const char* name) const {
        char* value = nullptr;
        if (getProperty == nullptr ||
            getProperty(handle, name, MPV_FORMAT_STRING, &value) < 0 || value == nullptr) {
            return {};
        }
        std::string result(value);
        g_api.free(value);
        return result;
    }
};

struct SpikeOptions {
    std::wstring spike;
    std::wstring media;
    std::wstring second;
    std::wstring third;
    std::wstring rotated;
    std::wstring audio;
    std::wstring hwdec;
    std::wstring cache;
    std::wstring vo;
    bool stopBeforeSwitch = false;
    int cycles = 5;
    int count = 2;
    int seconds = 10;
};

void ApplyEngineOptions(const SpikeOptions& options) {
    if (!options.hwdec.empty()) {
        g_engineConfig.hwdec = ToUtf8(options.hwdec);
    }
    if (!options.cache.empty()) {
        g_engineConfig.cache = ToUtf8(options.cache);
    }
    if (!options.vo.empty()) {
        g_engineConfig.vo = ToUtf8(options.vo);
    }
    g_engineConfig.stopBeforeSwitch = options.stopBeforeSwitch;
}

bool ParseOptions(int argc, wchar_t** argv, SpikeOptions& options) {
    for (int index = 1; index < argc; ++index) {
        const std::wstring arg = argv[index];
        const auto next = [&](const wchar_t* name, std::wstring& value) {
            if (index + 1 >= argc) {
                std::fwprintf(stderr, L"缺少参数值：%s\n", name);
                return false;
            }
            value = argv[++index];
            return true;
        };
        std::wstring value;
        if (arg == L"--spike") {
            if (!next(L"--spike", options.spike)) {
                return false;
            }
        } else if (arg == L"--media") {
            if (!next(L"--media", options.media)) {
                return false;
            }
        } else if (arg == L"--second") {
            if (!next(L"--second", options.second)) {
                return false;
            }
        } else if (arg == L"--third") {
            if (!next(L"--third", options.third)) {
                return false;
            }
        } else if (arg == L"--rotated") {
            if (!next(L"--rotated", options.rotated)) {
                return false;
            }
        } else if (arg == L"--audio") {
            if (!next(L"--audio", options.audio)) {
                return false;
            }
        } else if (arg == L"--hwdec") {
            if (!next(L"--hwdec", options.hwdec)) {
                return false;
            }
        } else if (arg == L"--cache") {
            if (!next(L"--cache", options.cache)) {
                return false;
            }
        } else if (arg == L"--vo") {
            if (!next(L"--vo", options.vo)) {
                return false;
            }
        } else if (arg == L"--stop-before-switch") {
            options.stopBeforeSwitch = true;
        } else if (arg == L"--cycles") {
            if (!next(L"--cycles", value)) {
                return false;
            }
            options.cycles = _wtoi(value.c_str());
        } else if (arg == L"--count") {
            if (!next(L"--count", value)) {
                return false;
            }
            options.count = _wtoi(value.c_str());
        } else if (arg == L"--seconds") {
            if (!next(L"--seconds", value)) {
                return false;
            }
            options.seconds = _wtoi(value.c_str());
        } else {
            std::fwprintf(stderr, L"未知参数：%s\n", arg.c_str());
            return false;
        }
    }
    return !options.spike.empty();
}

void PrintUsage() {
    std::printf(
        "用法: MediaPeekVideoSpikes --spike <s0|preload|s1|s2|s3|s4|s5|s6|s7|s10|s12|all> "
        "[--media <file>] [--second <file>] [--third <file>] [--rotated <file>] "
        "[--audio <file>] "
        "[--hwdec auto-safe|no|d3d11va] [--cache yes|no] [--vo libmpv] "
        "[--stop-before-switch] [--cycles 5] [--count 2] [--seconds 10]\n");
}

bool CreateEngine(D3DDevice& gpu, bool audio, Engine& engine) {
    if (!engine.Create(gpu, audio)) {
        return false;
    }
    return true;
}

int RunMultiContext(const SpikeOptions& options, bool rebuildDevice) {
    if (options.media.empty()) {
        std::printf("FAIL: 缺少 --media\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    int failures = 0;
    uint64_t maxCycleMs = 0;
    for (int cycle = 0; cycle < options.cycles; ++cycle) {
        const uint64_t started = NowMs();
        std::vector<Engine> engines(static_cast<size_t>(std::max(1, options.count)));
        for (Engine& engine : engines) {
            if (!engine.Create(gpu, false)) {
                ++failures;
                break;
            }
            std::wstring error;
            if (!engine.LoadAndWait(options.media, 3000, error) ||
                !engine.RenderFirstFrame(2000)) {
                ++failures;
            }
        }
        for (auto it = engines.rbegin(); it != engines.rend(); ++it) {
            it->Destroy();
        }
        if (rebuildDevice) {
            gpu.device.Reset();
            gpu.context.Reset();
            if (!gpu.Initialize()) {
                ++failures;
                break;
            }
        }
        maxCycleMs = std::max(maxCycleMs, NowMs() - started);
    }
    std::printf("%s: contexts=%d cycles=%d failures=%d max_cycle_ms=%llu\n",
                failures == 0 ? "PASS" : "FAIL", options.count, options.cycles, failures,
                static_cast<unsigned long long>(maxCycleMs));
    return failures == 0 ? 0 : 1;
}

int RunAudioPromotion(const SpikeOptions& options) {
    if (options.audio.empty()) {
        std::printf("FAIL: 缺少 --audio\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine engine;
    // 预载阶段禁用音轨并静音，模拟隐藏 Slot；提升时再启用音轨。
    if (!engine.Create(gpu, true, "no", true)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    std::wstring error;
    bool ok = engine.LoadAndWait(options.audio, 3000, error) &&
              engine.RenderFirstFrame(2000);
    const uint64_t started = NowMs();
    ok = ok && engine.RunCommand({"set", "aid", "auto"}, error, 1000) &&
         engine.RunCommand({"set", "mute", "no"}, error, 1000) &&
         engine.RunCommand({"set", "pause", "no"}, error, 1000);
    uint64_t videoReadyMs = 0;
    uint64_t audioReadyMs = 0;
    const uint64_t deadline = started + 1500;
    while (ok && NowMs() < deadline && (videoReadyMs == 0 || audioReadyMs == 0)) {
        const uint64_t flags = g_api.render_context_update(engine.render);
        if ((flags & MPV_RENDER_UPDATE_FRAME) != 0) {
            mpv_d3d11_fbo fbo{};
            fbo.tex = engine.texture.Get();
            int block = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            g_api.render_context_render(engine.render, params);
            g_api.render_context_report_swap(engine.render);
        }
        while (mpv_event* event = g_api.wait_event(engine.handle, 0)) {
            if (event->event_id == MPV_EVENT_NONE) {
                break;
            }
        }
        if (videoReadyMs == 0 && engine.GetDouble("time-pos", 0.0) > 0.05) {
            videoReadyMs = NowMs() - started;
        }
        if (audioReadyMs == 0 && engine.GetDouble("audio-pts", -1.0) > 0.05) {
            audioReadyMs = NowMs() - started;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    engine.Destroy();
    const bool pass = ok && videoReadyMs > 0 && videoReadyMs <= 300 && audioReadyMs > 0;
    std::printf("%s: video_ready_ms=%llu audio_ready_ms=%llu\n",
                pass ? "PASS" : "FAIL",
                static_cast<unsigned long long>(videoReadyMs),
                static_cast<unsigned long long>(audioReadyMs));
    return pass ? 0 : 1;
}

int RunDecoderSessions(const SpikeOptions& options) {
    if (options.media.empty() || options.second.empty()) {
        std::printf("FAIL: 缺少 --media 或 --second\n");
        return 1;
    }
    const std::wstring& third = options.third.empty() ? options.second : options.third;
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine active;
    Engine preload1;
    Engine preload2;
    if (!CreateEngine(gpu, false, active) || !CreateEngine(gpu, false, preload1) ||
        !CreateEngine(gpu, false, preload2)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    std::wstring error;
    bool ok = preload1.LoadAndWait(options.second, 5000, error) &&
              preload1.RenderFirstFrame(3000) &&
              preload2.LoadAndWait(third, 5000, error) &&
              preload2.RenderFirstFrame(3000) &&
              active.LoadAndWait(options.media, 5000, error) &&
              active.RenderFirstFrame(3000) &&
              active.RunCommand({"set", "pause", "no"}, error, 1000);
    int64_t maxDrops = 0;
    int64_t maxMistimed = 0;
    const uint64_t deadline = NowMs() + 5000;
    uint64_t nextSample = 0;
    while (ok && NowMs() < deadline) {
        const uint64_t flags = g_api.render_context_update(active.render);
        if ((flags & MPV_RENDER_UPDATE_FRAME) != 0) {
            mpv_d3d11_fbo fbo{};
            fbo.tex = active.texture.Get();
            int block = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            g_api.render_context_render(active.render, params);
            g_api.render_context_report_swap(active.render);
        }
        while (mpv_event* event = g_api.wait_event(active.handle, 0)) {
            if (event->event_id == MPV_EVENT_NONE) {
                break;
            }
        }
        const uint64_t now = NowMs();
        if (now >= nextSample) {
            maxDrops = std::max(maxDrops, active.GetInt64("decoder-frame-drop-count", 0));
            maxMistimed = std::max(maxMistimed, active.GetInt64("mistimed-frame-count", 0));
            nextSample = now + 200;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const std::string activeHwdec = active.GetString("hwdec-current");
    const std::string preload1Hwdec = preload1.GetString("hwdec-current");
    const std::string preload2Hwdec = preload2.GetString("hwdec-current");
    active.Destroy();
    preload1.Destroy();
    preload2.Destroy();
    const bool pass = ok && maxDrops == 0 && !activeHwdec.empty() &&
                      !preload1Hwdec.empty() && !preload2Hwdec.empty();
    std::printf("%s: active_drops=%lld active_mistimed=%lld hwdec=%s/%s/%s\n",
                pass ? "PASS" : "FAIL", static_cast<long long>(maxDrops),
                static_cast<long long>(maxMistimed), activeHwdec.c_str(),
                preload1Hwdec.c_str(), preload2Hwdec.c_str());
    return pass ? 0 : 1;
}

int RunPreload(const SpikeOptions& options) {
    if (options.media.empty() || options.second.empty()) {
        std::printf("FAIL: 缺少 --media 或 --second\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine active;
    Engine standby;
    if (!CreateEngine(gpu, false, active) || !CreateEngine(gpu, false, standby)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    std::wstring error;
    bool ok = active.LoadAndWait(options.media, 5000, error) &&
              active.RenderFirstFrame(3000) &&
              active.RunCommand({"set", "pause", "no"}, error, 1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const uint64_t preloadStart = NowMs();
    ok = ok && standby.LoadAndWait(options.second, 5000, error) &&
         standby.RenderFirstFrame(3000);
    const uint64_t preloadMs = NowMs() - preloadStart;
    const std::string hwdec = standby.GetString("hwdec-current");
    const uint64_t promoteStart = NowMs();
    const bool promoted = standby.RunCommand({"set", "pause", "no"}, error, 1000);
    const uint64_t promoteMs = NowMs() - promoteStart;
    active.Destroy();
    standby.Destroy();
    const bool pass = ok && promoted;
    std::printf("%s: preload_ready_ms=%llu hwdec=%s promote_command_ms=%llu\n",
                pass ? "PASS" : "FAIL",
                static_cast<unsigned long long>(preloadMs), hwdec.c_str(),
                static_cast<unsigned long long>(promoteMs));
    return pass ? 0 : 1;
}

int RunLoadBreakdown(const SpikeOptions& options) {
    if (options.media.empty()) {
        std::printf("FAIL: 缺少 --media\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine engine;
    if (!CreateEngine(gpu, false, engine)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    LoadStages stages;
    std::wstring error;
    const bool loaded = engine.LoadAndWait(options.media, 5000, error, &stages);
    const bool rendered = loaded && engine.RenderFirstFrame(3000);
    const std::string firstHwdec = engine.GetString("hwdec-current");
    std::printf("first: cmd_reply_ms=%llu start_file_ms=%llu file_loaded_ms=%llu "
                "first_render=%d hwdec=%s\n",
                static_cast<unsigned long long>(stages.commandReplyMs),
                static_cast<unsigned long long>(stages.startFileMs),
                static_cast<unsigned long long>(stages.fileLoadedMs), rendered ? 1 : 0,
                firstHwdec.c_str());
    bool switched = true;
    LoadStages switchStages;
    if (loaded && rendered && !options.second.empty()) {
        engine.RunCommand({"set", "pause", "no"}, error, 1000);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (options.stopBeforeSwitch) {
            engine.RunCommand({"stop"}, error, 3000);
        }
        switched = engine.LoadAndWait(options.second, 5000, error, &switchStages) &&
                   engine.RenderFirstFrame(3000);
        const std::string switchHwdec = engine.GetString("hwdec-current");
        std::printf("switch: cmd_reply_ms=%llu start_file_ms=%llu file_loaded_ms=%llu "
                    "first_render=%d hwdec=%s\n",
                    static_cast<unsigned long long>(switchStages.commandReplyMs),
                    static_cast<unsigned long long>(switchStages.startFileMs),
                    static_cast<unsigned long long>(switchStages.fileLoadedMs),
                    switched ? 1 : 0, switchHwdec.c_str());
    }
    engine.Destroy();
    const bool pass = loaded && rendered && switched;
    std::printf("%s: load_breakdown\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}

int RunRotation(const SpikeOptions& options) {
    if (options.rotated.empty()) {
        std::printf("FAIL: 缺少 --rotated\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine engine;
    if (!CreateEngine(gpu, false, engine)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    std::wstring error;
    const bool ok = engine.LoadAndWait(options.rotated, 3000, error) &&
                    engine.RenderFirstFrame(2000);
    const int64_t width = engine.GetInt64("dwidth", -1);
    const int64_t height = engine.GetInt64("dheight", -1);
    const int64_t codedWidth = engine.GetInt64("width", -1);
    const int64_t codedHeight = engine.GetInt64("height", -1);
    const int64_t rotate = engine.GetInt64("video-params/rotate", -999);
    const double aspect = engine.GetDouble("video-params/aspect", 0.0);
    int64_t derivedWidth = codedWidth;
    int64_t derivedHeight = codedHeight;
    if (rotate == 90 || rotate == 270) {
        std::swap(derivedWidth, derivedHeight);
    }
    engine.Destroy();
    // mpv 的 dwidth/dheight 不随容器旋转交换，显示尺寸必须由 coded size + rotate 推导。
    const bool pass = ok && derivedWidth == 1080 && derivedHeight == 1920;
    std::printf("%s: dwidth=%lld dheight=%lld width=%lld height=%lld rotate=%lld "
                "derived=%lldx%lld aspect=%.4f\n",
                pass ? "PASS" : "FAIL", static_cast<long long>(width),
                static_cast<long long>(height), static_cast<long long>(codedWidth),
                static_cast<long long>(codedHeight), static_cast<long long>(rotate),
                static_cast<long long>(derivedWidth), static_cast<long long>(derivedHeight),
                aspect);
    return pass ? 0 : 1;
}

int RunPausedFirstFrame(const SpikeOptions& options) {
    if (options.media.empty()) {
        std::printf("FAIL: 缺少 --media\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine engine;
    if (!CreateEngine(gpu, false, engine)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    std::wstring error;
    const uint64_t started = NowMs();
    const bool pass = engine.LoadAndWait(options.media, 3000, error) &&
                      engine.RenderFirstFrame(1000);
    const uint64_t elapsed = NowMs() - started;
    engine.Destroy();
    std::printf("%s: paused_first_frame_ms=%llu\n", pass ? "PASS" : "FAIL",
                static_cast<unsigned long long>(elapsed));
    return pass ? 0 : 1;
}

int RunExitTiming(const SpikeOptions& options) {
    if (options.media.empty()) {
        std::printf("FAIL: 缺少 --media\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    std::vector<Engine> engines(static_cast<size_t>(std::max(1, options.count)));
    for (Engine& engine : engines) {
        if (!engine.Create(gpu, false)) {
            std::printf("FAIL: 引擎创建失败\n");
            return 1;
        }
        std::wstring error;
        engine.LoadAndWait(options.media, 3000, error);
        engine.RenderFirstFrame(1000);
    }
    const uint64_t started = NowMs();
    for (auto it = engines.rbegin(); it != engines.rend(); ++it) {
        it->Destroy();
    }
    const uint64_t elapsed = NowMs() - started;
    const bool pass = elapsed <= 4000;
    std::printf("%s: destroy_total_ms=%llu\n", pass ? "PASS" : "FAIL",
                static_cast<unsigned long long>(elapsed));
    return pass ? 0 : 1;
}

int RunAsyncTimeout(const SpikeOptions& options) {
    if (options.media.empty()) {
        std::printf("FAIL: 缺少 --media\n");
        return 1;
    }
    wchar_t tempPath[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempPath);
    const std::wstring corruptPath = std::wstring(tempPath) + L"mediapeek_spike_corrupt.mp4";
    {
        HANDLE file = CreateFileW(corruptPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            const char text[] = "not a video";
            DWORD written = 0;
            WriteFile(file, text, sizeof(text) - 1, &written, nullptr);
            CloseHandle(file);
        }
    }
    HANDLE lock = CreateFileW(options.media.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine engine;
    if (!CreateEngine(gpu, false, engine)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    const auto runCase = [&](const std::wstring& path, const char* name) {
        const std::string utf8Path = ToUtf8(path);
        const char* argv[] = {"loadfile", utf8Path.c_str(), "replace", nullptr};
        const uint64_t token = g_commandToken.fetch_add(1);
        const uint64_t started = NowMs();
        if (g_api.command_async(engine.handle, token, argv) < 0) {
            std::printf("FAIL: path=%s command_async_rejected\n", name);
            return false;
        }
        bool replied = false;
        bool loaded = false;
        bool failed = false;
        int replyError = 0;
        const uint64_t deadline = started + 3000;
        while (NowMs() < deadline && !(replied && (loaded || failed))) {
            mpv_event* event = g_api.wait_event(engine.handle, 0.02);
            if (event == nullptr) {
                continue;
            }
            if (event->event_id == MPV_EVENT_COMMAND_REPLY && event->reply_userdata == token) {
                replied = true;
                replyError = event->error;
                failed = event->error < 0;
            } else if (event->event_id == MPV_EVENT_FILE_LOADED) {
                loaded = true;
            } else if (event->event_id == MPV_EVENT_END_FILE) {
                const auto* end = static_cast<const mpv_event_end_file*>(event->data);
                if (end != nullptr && end->reason == MPV_END_FILE_REASON_ERROR) {
                    failed = true;
                    replyError = end->error;
                }
            }
        }
        const uint64_t elapsed = NowMs() - started;
        const bool resolved = (replied && (loaded || failed)) || (loaded && !replied);
        std::printf("%s: path=%s replied=%d loaded=%d failed=%d error=%d elapsed_ms=%llu\n",
                    resolved ? "PASS" : "FAIL", name, replied ? 1 : 0, loaded ? 1 : 0,
                    failed ? 1 : 0, replyError,
                    static_cast<unsigned long long>(elapsed));
        return resolved;
    };
    bool pass = true;
    pass = runCase(options.media, "locked") && pass;
    pass = runCase(corruptPath, "corrupt") && pass;
    engine.Destroy();
    if (lock != INVALID_HANDLE_VALUE) {
        CloseHandle(lock);
    }
    DeleteFileW(corruptPath.c_str());
    std::printf("%s: async_timeout_cases_completed\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}

int RunAudioSync(const SpikeOptions& options) {
    if (options.audio.empty()) {
        std::printf("FAIL: 缺少 --audio\n");
        return 1;
    }
    D3DDevice gpu;
    if (!gpu.Initialize()) {
        std::printf("FAIL: D3D11 设备创建失败\n");
        return 1;
    }
    Engine engine;
    if (!CreateEngine(gpu, true, engine)) {
        std::printf("FAIL: 引擎创建失败\n");
        return 1;
    }
    std::wstring error;
    if (!engine.LoadAndWait(options.audio, 3000, error) ||
        !engine.RunCommand({"set", "pause", "no"}, error, 1000)) {
        std::printf("FAIL: 音频夹具加载失败\n");
        engine.Destroy();
        return 1;
    }
    double maxAvsync = 0.0;
    int64_t maxDecoderDrops = 0;
    int64_t maxMistimed = 0;
    const uint64_t deadline = NowMs() + static_cast<uint64_t>(options.seconds) * 1000;
    uint64_t nextSample = 0;
    while (NowMs() < deadline) {
        const uint64_t flags = g_api.render_context_update(engine.render);
        if ((flags & MPV_RENDER_UPDATE_FRAME) != 0) {
            mpv_d3d11_fbo fbo{};
            fbo.tex = engine.texture.Get();
            int block = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_D3D11_FBO, &fbo},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            g_api.render_context_render(engine.render, params);
            g_api.render_context_report_swap(engine.render);
        }
        while (mpv_event* event = g_api.wait_event(engine.handle, 0)) {
            if (event->event_id == MPV_EVENT_NONE) {
                break;
            }
        }
        const uint64_t now = NowMs();
        if (now >= nextSample) {
            maxAvsync = std::max(maxAvsync, std::abs(engine.GetDouble("avsync", 0.0)));
            maxDecoderDrops = std::max(maxDecoderDrops,
                                       engine.GetInt64("decoder-frame-drop-count", 0));
            maxMistimed = std::max(maxMistimed, engine.GetInt64("mistimed-frame-count", 0));
            nextSample = now + 100;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    engine.Destroy();
    const bool pass = maxAvsync <= 0.040;
    std::printf("%s: max_avsync=%.4f max_decoder_drops=%lld max_mistimed=%lld\n",
                pass ? "PASS" : "FAIL", maxAvsync,
                static_cast<long long>(maxDecoderDrops),
                static_cast<long long>(maxMistimed));
    return pass ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SpikeOptions options;
    if (!ParseOptions(argc, argv, options)) {
        PrintUsage();
        return 2;
    }
    ApplyEngineOptions(options);
    std::wstring error;
    if (!mediapeek::g_api.Load(error)) {
        std::fwprintf(stderr, L"libmpv 加载失败：%s\n", error.c_str());
        return 3;
    }
    const bool all = options.spike == L"all";
    const auto selected = [&](const wchar_t* name) {
        return all || options.spike == name;
    };
    int result = 0;
    if (selected(L"s0") && (all ? !options.media.empty() : true)) {
        result |= RunLoadBreakdown(options);
    }
    if (selected(L"preload") && (all ? !options.media.empty() && !options.second.empty() : true)) {
        result |= RunPreload(options);
    }
    if (selected(L"s3") && (all ? !options.audio.empty() : true)) {
        result |= RunAudioPromotion(options);
    }
    if (selected(L"s6") && (all ? !options.media.empty() && !options.second.empty() : true)) {
        result |= RunDecoderSessions(options);
    }
    if (selected(L"s1") && (all ? !options.media.empty() : true)) {
        result |= RunMultiContext(options, false);
    }
    if (selected(L"s2") && (all ? !options.media.empty() : true)) {
        result |= RunMultiContext(options, true);
    }
    if (selected(L"s4") && (all ? !options.rotated.empty() : true)) {
        result |= RunRotation(options);
    }
    if (selected(L"s5") && (all ? !options.audio.empty() : true)) {
        result |= RunAudioSync(options);
    }
    if (selected(L"s7") && (all ? !options.media.empty() : true)) {
        result |= RunPausedFirstFrame(options);
    }
    if (selected(L"s10") && (all ? !options.media.empty() : true)) {
        result |= RunExitTiming(options);
    }
    if (selected(L"s12") && (all ? !options.media.empty() : true)) {
        result |= RunAsyncTimeout(options);
    }
    mediapeek::g_api.Unload();
    return result;
}
