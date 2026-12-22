#pragma once

#include <string>

#include "domain/video/playback/video_request.h"

namespace mediapeek {

// 纯状态门禁：判断当前显式请求、占位画面与首帧就绪关系。
// 不依赖窗口、D3D 或 mpv，供 VideoPresenter 与单元测试共用。
class VideoSwitchGate {
public:
    void BeginRequest(VideoRequestId requestId, std::wstring path);
    // 导出恢复使用同一路径，但同样必须进入“等待首帧”状态。
    void BeginResume(VideoRequestId requestId, std::wstring path);
    void MarkFirstFrame();
    void ClearDisplayed();
    void Reset();

    bool Accepts(VideoRequestId requestId) const;
    bool Switching() const;
    bool HasDisplayedPath() const { return !displayedPath_.empty(); }
    VideoRequestId current_request_id() const { return currentRequestId_; }
    const std::wstring& requested_path() const { return requestedPath_; }
    const std::wstring& displayed_path() const { return displayedPath_; }

private:
    VideoRequestId currentRequestId_ = kInvalidVideoRequestId;
    std::wstring requestedPath_;
    std::wstring displayedPath_;
    bool awaitingFirstFrame_ = false;
};

}  // namespace mediapeek
