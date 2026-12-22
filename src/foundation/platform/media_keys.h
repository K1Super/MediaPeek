#pragma once

#include <windows.h>

#include <memory>
#include <string>

namespace mediapeek {

enum class MediaKeyCommand {
    None = 0,
    PlayPause = 1,
    Play = 2,
    Pause = 3,
    Next = 4,
    Previous = 5,
    Stop = 6,
};

// 尽力接入系统媒体传输控件；初始化或更新失败时自动关闭该子项，不影响播放。
class SystemMediaControls {
public:
    SystemMediaControls();
    ~SystemMediaControls();
    SystemMediaControls(const SystemMediaControls&) = delete;
    SystemMediaControls& operator=(const SystemMediaControls&) = delete;

    bool Initialize(HWND window, UINT buttonMessage);
    void Shutdown();
    bool available() const;
    void Update(const std::wstring& title, const std::wstring& artist,
                const std::wstring& album, double durationSeconds, double positionSeconds,
                bool playing, bool paused);
    void Clear();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mediapeek
