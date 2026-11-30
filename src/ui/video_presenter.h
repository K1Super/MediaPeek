#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "diagnostics/perf.h"
#include "render/d3d_context.h"
#include "video/mpv_video_engine.h"

namespace mediapeek {

// 视频呈现层：管理 libmpv 实例、视频纹理与播放控制，不负责窗口创建与图片逻辑。
class VideoPresenter {
public:
    using StatusCallback = std::function<void(std::wstring, bool)>;
    using RenderCallback = std::function<void()>;

    VideoPresenter(HWND notifyWindow, D3DContext& renderer, StatusCallback statusCallback,
                   RenderCallback renderCallback);
    ~VideoPresenter();

    VideoPresenter(const VideoPresenter&) = delete;
    VideoPresenter& operator=(const VideoPresenter&) = delete;

    bool Open(const std::wstring& path);
    void Stop();
    void ResetForDeviceLost();
    bool ReopenAfterDeviceLost();

    struct PlaybackState {
        bool paused = true;
        double position = 0.0;
        double duration = 0.0;
        std::wstring timeText;
    };

    bool Active() const { return active_; }
    bool Paused() const;
    bool Seeking() const { return seeking_; }
    double Position() const;
    double Duration() const;
    std::wstring StatusText() const;
    PlaybackState GetPlaybackState() const;
    const std::wstring& CurrentPath() const { return currentPath_; }

    void PrepareFrame(uint32_t width, uint32_t height, uint32_t topBarHeight);
    void Draw(D3DContext& renderer, float topBarHeight) const;
    void ReportSwap();

    void OnFrameMessage();
    void OnEventMessage(int eventId);

    void TogglePause();
    void SeekRelative(double seconds);
    void ChangeVolume(double delta);
    void ToggleMute();
    void BeginSeek(float clientX, uint32_t clientWidth, float dpiScale);
    void UpdateSeek(float clientX, uint32_t clientWidth, float dpiScale, bool exact);
    void EndSeek(float clientX, uint32_t clientWidth, float dpiScale);
    void CancelSeek();

private:
    bool EnsureEngine(std::wstring& error);
    void SeekAt(float clientX, uint32_t clientWidth, float dpiScale, bool exact);

    HWND notifyWindow_ = nullptr;
    D3DContext& renderer_;
    StatusCallback statusCallback_;
    RenderCallback renderCallback_;

    std::unique_ptr<MpvVideoEngine> engine_;
    std::unique_ptr<ImageBitmap> bitmap_;
    std::unique_ptr<ImageBitmap> spareBitmap_;
    std::wstring currentPath_;
    bool active_ = false;
    bool seeking_ = false;
    bool awaitingFirstFrame_ = false;
    bool bitmapErrorReported_ = false;
    bool firstFrameLogged_ = false;
    Stopwatch openStopwatch_;
};

}  // namespace mediapeek
