#include "ui/audio/audio_controller.h"

#include <algorithm>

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
    queuePanelOpen_ = true;
    volumePopup_ = false;
    hover_ = AudioHit::None;
    queueHoverRow_ = -1;
    queueSelected_ = session_.queue().current_position();
    queueScrollRemainder_ = 0;
    RefreshLayout();
    EnsureQueueSelectionVisible();
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::CloseQueuePanel() {
    if (!queuePanelOpen_) {
        return;
    }
    queuePanelOpen_ = false;
    queueHoverRow_ = -1;
    queueScrollRemainder_ = 0;
    RefreshLayout();
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::EnsureQueueSelectionVisible() {
    if (!queuePanelLayout_.visible || queuePanelLayout_.rowHeight <= 0.0f) {
        return;
    }
    const size_t count = session_.visible_count();
    if (count == 0) {
        queueSelected_ = 0;
        queueScrollPx_ = 0.0f;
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
    if (rowTop < queueScrollPx_) {
        queueScrollPx_ = rowTop;
    } else if (rowBottom > queueScrollPx_ + viewportHeight) {
        queueScrollPx_ = rowBottom - viewportHeight;
    }
    queueScrollPx_ =
        ClampAudioQueueScroll(queueScrollPx_, queuePanelLayout_, count);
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
    return HitTestAudioQueueRow(queuePanelLayout_, static_cast<float>(cursor.x),
                                static_cast<float>(cursor.y), queueScrollPx_,
                                session_.visible_count());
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
    queueScrollPx_ -= static_cast<float>(steps) * stepPixels;
    queueScrollPx_ = ClampAudioQueueScroll(queueScrollPx_, queuePanelLayout_,
                                           session_.visible_count());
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
    const D2D1_RECT_F& panel = queuePanelLayout_.panel;
    return static_cast<float>(x) >= panel.left && static_cast<float>(x) < panel.right &&
           static_cast<float>(y) >= panel.top && static_cast<float>(y) < panel.bottom;
}

}  // namespace mediapeek
