#pragma once

#include <windows.h>

#include <functional>

#include "ui/session/media_session.h"
#include "presentation/interaction/view_state.h"

namespace mediapeek {

// 浏览态图片视口输入：滚轮导航、Ctrl 或左键长按 + 滚轮缩放、拖动平移、双击适配、缩放与旋转快捷键。
// 编辑态由 EditController 优先拦截，不会进入这里。
class ImageViewportInput {
public:
    ImageViewportInput(HWND hwnd, MediaSession& session, ViewState& viewState,
                       std::function<void()> requestRender);

    bool HandleWheel(short delta, LPARAM lParam);
    bool HandleLButtonDown(int x, int y);
    bool HandleMouseMove(int x, int y);
    bool HandleLButtonUp();
    bool HandleDoubleClick();
    bool HandleKeyDown(WPARAM key);
    bool UpdateCursor() const;
    void CancelDrag();

    bool Dragging() const { return dragging_; }

private:
    void ZoomBy(float factor);

    HWND hwnd_ = nullptr;
    MediaSession& session_;
    ViewState& viewState_;
    std::function<void()> requestRender_;
    bool dragging_ = false;
    POINT lastMouse_{};
    int wheelAccumulator_ = 0;
};

}  // namespace mediapeek
