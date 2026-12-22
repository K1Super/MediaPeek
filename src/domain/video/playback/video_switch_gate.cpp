#include "domain/video/playback/video_switch_gate.h"

#include <utility>

namespace mediapeek {

void VideoSwitchGate::BeginRequest(VideoRequestId requestId, std::wstring path) {
    currentRequestId_ = requestId;
    requestedPath_ = std::move(path);
    awaitingFirstFrame_ = true;
}

void VideoSwitchGate::BeginResume(VideoRequestId requestId, std::wstring path) {
    currentRequestId_ = requestId;
    requestedPath_ = std::move(path);
    // 与普通切换不同，恢复时 displayedPath_ 可能与目标相同；仍必须等待新首帧。
    awaitingFirstFrame_ = true;
}

void VideoSwitchGate::MarkFirstFrame() {
    awaitingFirstFrame_ = false;
    displayedPath_ = requestedPath_;
}

void VideoSwitchGate::ClearDisplayed() {
    displayedPath_.clear();
    awaitingFirstFrame_ = true;
}

void VideoSwitchGate::Reset() {
    currentRequestId_ = kInvalidVideoRequestId;
    requestedPath_.clear();
    displayedPath_.clear();
    awaitingFirstFrame_ = false;
}

bool VideoSwitchGate::Accepts(VideoRequestId requestId) const {
    return requestId != kInvalidVideoRequestId && requestId == currentRequestId_;
}

bool VideoSwitchGate::Switching() const {
    return currentRequestId_ != kInvalidVideoRequestId &&
           (awaitingFirstFrame_ || displayedPath_ != requestedPath_);
}

}  // namespace mediapeek
