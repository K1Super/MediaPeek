#include "ui/audio/audio_controller.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {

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
    queueHoverRow_ = -1;
    queuePressedRow_ = -1;
    queueSelected_ = session_.queue().current_position();
    queueScrollRemainder_ = 0;
    StartQueuePanelAnimation(true);
    RefreshLayout();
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
    queueScrollRemainder_ = 0;
    if (wasOpen) {
        StartQueuePanelAnimation(false);
    }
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
    queuePanelAnimStartMs_ = GetTickCount64();
    queuePanelAnimating_ = true;
}

void AudioController::UpdateQueuePanelAnimation() {
    if (!queuePanelAnimating_) {
        return;
    }
    const float duration = queuePanelAnimTo_ > queuePanelAnimFrom_
                               ? kAudioQueuePanelOpenMs
                               : kAudioQueuePanelCloseMs;
    const float t = std::clamp(
        static_cast<float>(GetTickCount64() - queuePanelAnimStartMs_) / duration, 0.0f, 1.0f);
    queuePanelAnim_ = queuePanelAnimFrom_ + (queuePanelAnimTo_ - queuePanelAnimFrom_) * t;
    if (t >= 1.0f) {
        queuePanelAnim_ = queuePanelAnimTo_;
        queuePanelAnimating_ = false;
    }
}

void AudioController::SetQueueScrollTarget(float target) {
    if (!queuePanelLayout_.visible) {
        queueScrollPx_ = 0.0f;
        queueScrollTargetPx_ = 0.0f;
        queueScrollAnimating_ = false;
        return;
    }
    const size_t count = session_.visible_count();
    target = ClampAudioQueueScroll(target, queuePanelLayout_, count);
    if (queueScrollAnimating_) {
        if (std::abs(target - queueScrollTargetPx_) < 0.01f) {
            return;
        }
    } else if (std::abs(target - queueScrollPx_) < 0.5f) {
        queueScrollPx_ = target;
        queueScrollTargetPx_ = target;
        return;
    }
    queueScrollAnimFrom_ = queueScrollPx_;
    queueScrollTargetPx_ = target;
    queueScrollAnimStartMs_ = GetTickCount64();
    queueScrollAnimating_ = true;
}

void AudioController::UpdateQueueScrollAnimation() {
    if (!queueScrollAnimating_) {
        return;
    }
    const float t = std::clamp(
        static_cast<float>(GetTickCount64() - queueScrollAnimStartMs_) / kAudioQueueScrollAnimMs,
        0.0f, 1.0f);
    const float eased = EaseAudioQueueMotion(t);
    queueScrollPx_ =
        queueScrollAnimFrom_ + (queueScrollTargetPx_ - queueScrollAnimFrom_) * eased;
    if (t >= 1.0f) {
        queueScrollPx_ = queueScrollTargetPx_;
        queueScrollAnimating_ = false;
    }
}

float AudioController::QueuePanelOffsetX() const {
    return (1.0f - EaseAudioQueueMotion(queuePanelAnim_)) * kAudioQueuePanelSlideDip * dpiScale_;
}

int AudioController::QueueRowAt(int x, int y) const {
    return HitTestAudioQueueRow(queuePanelLayout_,
                                static_cast<float>(x) - QueuePanelOffsetX(),
                                static_cast<float>(y), queueScrollPx_,
                                session_.visible_count());
}

void AudioController::EnsureQueueSelectionVisible() {
    if (!queuePanelLayout_.visible || queuePanelLayout_.rowHeight <= 0.0f) {
        queueScrollPx_ = 0.0f;
        queueScrollTargetPx_ = 0.0f;
        queueScrollAnimating_ = false;
        return;
    }
    const size_t count = session_.visible_count();
    if (count == 0) {
        queueSelected_ = 0;
        queueScrollPx_ = 0.0f;
        queueScrollTargetPx_ = 0.0f;
        queueScrollAnimating_ = false;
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
    const float base = queueScrollAnimating_ ? queueScrollTargetPx_ : queueScrollPx_;
    float target = base;
    if (rowTop < target) {
        target = rowTop;
    } else if (rowBottom > target + viewportHeight) {
        target = rowBottom - viewportHeight;
    }
    SetQueueScrollTarget(target);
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
    queueScrollRemainder_ += static_cast<int>(delta);
    const int steps = queueScrollRemainder_ / 120;
    queueScrollRemainder_ %= 120;
    if (steps == 0) {
        return;
    }
    const float stepPixels = 24.0f * std::max(1.0f, queuePanelLayout_.scale);
    const float base = queueScrollAnimating_ ? queueScrollTargetPx_ : queueScrollPx_;
    SetQueueScrollTarget(base - static_cast<float>(steps) * stepPixels);
    queueHoverRow_ = QueueHoverRowFromCursor();
    if (renderCallback_) {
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

}  // namespace mediapeek
