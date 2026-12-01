#pragma once

#include <windows.h>

#include <d3d11.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "video/mpv_api.h"

namespace mediapeek {

// 自定义事件：mpv 的 END_FILE 只携带原因，加载失败需要额外的显式事件通知界面。
constexpr int kVideoLoadErrorEvent = 1000;

// 一个可复用的 libmpv 实例：通过 D3D11 render API 把视频画到调用方提供的纹理，
// 与图片、UI 共用同一个 D3D11 设备，不使用子窗口或 airspace 叠加。
class MpvVideoEngine {
public:
    MpvVideoEngine(HWND notifyWindow, UINT frameMessage, UINT eventMessage);
    ~MpvVideoEngine();

    MpvVideoEngine(const MpvVideoEngine&) = delete;
    MpvVideoEngine& operator=(const MpvVideoEngine&) = delete;

    bool Initialize(ID3D11Device* device, std::wstring& error);
    bool Open(const std::wstring& path, std::wstring& error);
    void Stop();

    void RenderFrame(ID3D11Texture2D* texture, bool force);
    void ReportSwap();
    void ConsumeFrameNotification();
    bool IsActive() const { return active_; }
    bool IsPaused() const { return paused_; }
    bool IsEofReached() const;
    bool HasRenderedFrame() const { return renderedFrame_; }
    bool ConsumeLoadError(std::wstring& error);

    void TogglePause();
    void SeekRelative(double seconds);
    void SeekAbsolute(double seconds, bool exact);
    void ChangeVolume(double delta);
    void ToggleMute();

    double PositionSeconds() const;
    double DurationSeconds() const;
    std::wstring StatusText() const;
    static std::wstring FormatTimeText(double position, double duration);
    const std::wstring& LastError() const { return lastError_; }

private:
    static void RenderUpdateCallback(void* context);
    void EventLoop(std::stop_token stopToken);
    void PostEvent(int eventId) const;
    bool GetDoubleProperty(const char* name, double& value) const;
    bool GetFlagProperty(const char* name, bool& value) const;
    void SetFlagProperty(const char* name, bool value);

    HWND notifyWindow_ = nullptr;
    UINT frameMessage_ = 0;
    UINT eventMessage_ = 0;

    MpvApi api_;
    mpv_handle* mpv_ = nullptr;
    mpv_render_context* renderContext_ = nullptr;
    std::jthread eventThread_;

    std::atomic<bool> framePending_{false};
    std::atomic<bool> active_{false};
    std::atomic<bool> paused_{true};
    std::atomic<bool> ended_{false};
    std::atomic<bool> eofNotified_{false};
    std::atomic<bool> renderedFrame_{false};
    std::atomic<int64_t> currentEntryId_{-1};
    std::atomic<bool> loadFailed_{false};
    std::atomic<int> loadErrorCode_{0};
    std::wstring lastError_;
};

}  // namespace mediapeek
