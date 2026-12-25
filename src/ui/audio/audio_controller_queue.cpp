#include "ui/audio/audio_controller.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

// 队列滚动动画使用高分辨率计时，避免系统毫秒节拍量化导致的速度抖动。
double QuerySeconds() {
    static const double frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return value.QuadPart > 0 ? static_cast<double>(value.QuadPart) : 1.0;
    }();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) / frequency;
}

}  // namespace

bool AudioController::CanShowQueueButton() const {
    if (!session_.has_track()) {
        return false;
    }
    const AudioPlaybackState state = session_.state();
    return state != AudioPlaybackState::Empty &&
           state != AudioPlaybackState::OutputUnavailable &&
           state != AudioPlaybackState::Deleting &&
           state != AudioPlaybackState::AwaitingDeleteConfirm;
}

void AudioController::ToggleQueuePanel() {
    if (queuePanelOpen_) {
        CloseQueuePanel();
        return;
    }
    if (!CanShowQueueButton()) {
        return;
    }
    if (volumePopup_) {
        SetVolumePopupOpen(false);
    }
    queuePanelOpen_ = true;
    hover_ = AudioHit::None;
    hintGate_.Reset();
    hintTarget_ = -1;
    queueHoverRow_ = -1;
    queuePressedRow_ = -1;
    queueSelected_ = session_.queue().current_position();
    queueScroll_.Reset();
    queueScrollLastFrameSeconds_ = 0.0;
    StartQueuePanelAnimation(true);
    RefreshLayout();
    // 面板展开时直接定位到当前曲目，避免长队列在展开过程中高速掠过。
    EnsureQueueSelectionVisible(true);
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::CloseQueuePanel() {
    if (!queuePanelOpen_ && !queuePanelAnimating_) {
        return;
    }
    const bool wasOpen = queuePanelOpen_;
    queuePanelOpen_ = false;
    CancelQueuePress();
    queueHoverRow_ = -1;
    queueScroll_.Stop();
    queueScrollLastFrameSeconds_ = 0.0;
    if (wasOpen) {
        StartQueuePanelAnimation(false);
    }
    hintGate_.Reset();
    hintTarget_ = -1;
    RefreshLayout();
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::CancelQueuePress() {
    if (queuePressedRow_ == -1) {
        return;
    }
    queuePressedRow_ = -1;
    if (hwnd_ != nullptr && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
}

void AudioController::StartQueuePanelAnimation(bool open) {
    const float target = open ? 1.0f : 0.0f;
    if (queuePanelAnimating_ && queuePanelAnimTo_ == target) {
        return;
    }
    if (!queuePanelAnimating_ && queuePanelAnim_ == target) {
        return;
    }
    queuePanelAnimFrom_ = queuePanelAnim_;
    queuePanelAnimTo_ = target;
    queuePanelAnimStartSeconds_ = QuerySeconds();
    queuePanelAnimating_ = true;
}

void AudioController::UpdateQueuePanelAnimation() {
    if (!queuePanelAnimating_) {
        return;
    }
    // 中途反向时按剩余行程缩短时长，避免快速连按产生发黏的完整时长动画。
    const float remaining = std::clamp(
        std::abs(queuePanelAnimTo_ - queuePanelAnimFrom_), 0.3f, 1.0f);
    const float durationMs =
        (queuePanelAnimTo_ > queuePanelAnimFrom_ ? kAudioQueuePanelOpenMs
                                                 : kAudioQueuePanelCloseMs) *
        remaining;
    const double elapsedMs = (QuerySeconds() - queuePanelAnimStartSeconds_) * 1000.0;
    const float t = std::clamp(static_cast<float>(elapsedMs) / durationMs, 0.0f, 1.0f);
    queuePanelAnim_ = queuePanelAnimFrom_ + (queuePanelAnimTo_ - queuePanelAnimFrom_) * t;
    if (t >= 1.0f) {
        queuePanelAnim_ = queuePanelAnimTo_;
        queuePanelAnimating_ = false;
    }
}

void AudioController::SetQueueScrollTarget(float target) {
    if (!queuePanelLayout_.visible) {
        queueScroll_.Reset();
        queueScrollLastFrameSeconds_ = 0.0;
        return;
    }
    const size_t count = session_.visible_count();
    const float clampedTarget = ClampAudioQueueScroll(target, queuePanelLayout_, count);
    // 列表缩短或视口拉高后位置可能越界：直接夹回边界，避免动画回弹期间底部露出空白。
    const float clampedPosition =
        ClampAudioQueueScroll(queueScroll_.position(), queuePanelLayout_, count);
    if (clampedPosition != queueScroll_.position()) {
        queueScroll_.SnapTo(clampedPosition);
    }
    const bool wasMoving = queueScroll_.moving();
    queueScroll_.SetTarget(clampedTarget);
    if (!wasMoving && queueScroll_.moving()) {
        queueScrollLastFrameSeconds_ = QuerySeconds();
    }
}

void AudioController::UpdateQueueScrollAnimation() {
    const double now = QuerySeconds();
    double elapsed = 0.0;
    if (queueScrollLastFrameSeconds_ > 0.0 && now > queueScrollLastFrameSeconds_) {
        elapsed = now - queueScrollLastFrameSeconds_;
    }
    queueScrollLastFrameSeconds_ = now;
    queueScroll_.Advance(elapsed);
}

float AudioController::QueuePanelOffsetX() const {
    return ComputeAudioQueuePanelOffsetX(queuePanelAnim_, dpiScale_);
}

int AudioController::QueueRowAt(int x, int y) const {
    return HitTestAudioQueueRow(queuePanelLayout_,
                                static_cast<float>(x) - QueuePanelOffsetX(),
                                static_cast<float>(y), queueScroll_.position(),
                                session_.visible_count());
}

void AudioController::EnsureQueueSelectionVisible(bool snap) {
    if (!queuePanelLayout_.visible || queuePanelLayout_.rowHeight <= 0.0f) {
        queueScroll_.Reset();
        queueScrollLastFrameSeconds_ = 0.0;
        return;
    }
    const size_t count = session_.visible_count();
    if (count == 0) {
        queueSelected_ = 0;
        queueScroll_.Reset();
        queueScrollLastFrameSeconds_ = 0.0;
        queueHoverRow_ = -1;
        return;
    }
    if (queueSelected_ >= count) {
        queueSelected_ = count - 1;
    }
    const float rowTop = static_cast<float>(queueSelected_) * queuePanelLayout_.rowHeight;
    const float rowBottom = rowTop + queuePanelLayout_.rowHeight;
    const float viewportHeight =
        queuePanelLayout_.list.bottom - queuePanelLayout_.list.top;
    const float base = queueScroll_.target();
    float target = base;
    if (rowTop < target) {
        target = rowTop;
    } else if (rowBottom > target + viewportHeight) {
        target = rowBottom - viewportHeight;
    }
    if (snap) {
        queueScroll_.SnapTo(ClampAudioQueueScroll(target, queuePanelLayout_, count));
        queueScrollLastFrameSeconds_ = 0.0;
    } else {
        SetQueueScrollTarget(target);
    }
    queueHoverRow_ = QueueHoverRowFromCursor();
}

int AudioController::QueueHoverRowFromCursor() const {
    if (!queuePanelOpen_ || hwnd_ == nullptr || !queuePanelLayout_.visible) {
        return -1;
    }
    POINT cursor{};
    if (!GetCursorPos(&cursor) || !ScreenToClient(hwnd_, &cursor)) {
        return -1;
    }
    return QueueRowAt(cursor.x, cursor.y);
}

void AudioController::MoveQueueSelection(int delta) {
    const size_t count = session_.visible_count();
    if (count == 0) {
        return;
    }
    if (delta < 0) {
        const size_t step = static_cast<size_t>(-delta);
        queueSelected_ = queueSelected_ > step ? queueSelected_ - step : 0;
    } else {
        queueSelected_ = std::min(count - 1, queueSelected_ + static_cast<size_t>(delta));
    }
    EnsureQueueSelectionVisible();
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::PageQueueSelection(int direction) {
    const size_t page = queuePanelLayout_.visibleRows > 1
                            ? queuePanelLayout_.visibleRows - 1
                            : 1;
    const int delta =
        direction < 0 ? -static_cast<int>(page) : static_cast<int>(page);
    MoveQueueSelection(delta);
}

void AudioController::ScrollQueue(short delta) {
    if (!queuePanelLayout_.visible || delta == 0) {
        return;
    }
    // 按真实滚轮增量连续换算目标，支持高分辨率滚轮与触控板的不足一格输入。
    const float notches = static_cast<float>(delta) / 120.0f;
    const float stepPixels = kAudioQueueWheelStepDip * std::max(1.0f, queuePanelLayout_.scale);
    const float previousTarget = queueScroll_.target();
    SetQueueScrollTarget(previousTarget - notches * stepPixels);
    queueHoverRow_ = QueueHoverRowFromCursor();
    if (renderCallback_ &&
        (queueScroll_.moving() ||
         std::abs(queueScroll_.target() - previousTarget) >= 0.001f)) {
        renderCallback_();
    }
}

void AudioController::PlayQueueSelected() {
    const size_t count = session_.visible_count();
    if (queueSelected_ >= count) {
        return;
    }
    session_.PlayQueuePosition(queueSelected_);
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::DeleteQueueSelected(bool permanent) {
    const size_t count = session_.visible_count();
    if (queueSelected_ >= count) {
        return;
    }
    session_.DeleteQueuePosition(queueSelected_, permanent);
    if (renderCallback_) {
        renderCallback_();
    }
}

bool AudioController::PointInPanel(int x, int y) const {
    if (!queuePanelLayout_.visible) {
        return false;
    }
    const float localX = static_cast<float>(x) - QueuePanelOffsetX();
    const D2D1_RECT_F& panel = queuePanelLayout_.panel;
    return localX >= panel.left && localX < panel.right &&
           static_cast<float>(y) >= panel.top && static_cast<float>(y) < panel.bottom;
}

bool AudioController::QueuePanelContains(int x, int y) const {
    return queuePanelOpen_ && PointInPanel(x, y);
}

}  // namespace mediapeek
