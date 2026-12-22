#include "ui/audio/audio_controller.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "domain/audio/audio_format.h"
#include "presentation/design/edit_icons.h"
#include "presentation/design/media_icons.h"

namespace mediapeek {
namespace {

bool DeletingState(AudioPlaybackState state) {
    return state == AudioPlaybackState::Deleting ||
           state == AudioPlaybackState::AwaitingDeleteConfirm;
}

bool ErrorState(AudioPlaybackState state) {
    return state == AudioPlaybackState::Error ||
           state == AudioPlaybackState::OutputUnavailable;
}

}  // namespace

AudioController::AudioController(HWND hwnd, AudioSession& session)
    : hwnd_(hwnd), session_(session) {}

void AudioController::Initialize(RenderCallback renderCallback,
                                 OpenFolderCallback openFolder,
                                 FullscreenCallback toggleFullscreen,
                                 DefaultPlayerCallback openDefaultPlayerSettings) {
    renderCallback_ = std::move(renderCallback);
    openFolderCallback_ = std::move(openFolder);
    fullscreenCallback_ = std::move(toggleFullscreen);
    defaultPlayerCallback_ = std::move(openDefaultPlayerSettings);
    hintGate_.Attach(hwnd_, kAudioHintTimerId, [this] {
        if (renderCallback_) {
            renderCallback_();
        }
    });
}

void AudioController::BeginFrame(float width, float height, float topBar, float dpiScale,
                                 float margin, bool hasCover) {
    width_ = width;
    height_ = height;
    topBar_ = topBar;
    dpiScale_ = std::max(1.0f, dpiScale);
    margin_ = margin;
    hasCover_ = hasCover;
    UpdatePlayModeAnimation();
    UpdateVolumePopupAnimation();
    UpdateQueuePanelAnimation();
    UpdateQueueScrollAnimation();
    RefreshLayout();
}

void AudioController::StartPlayModeAnimation() {
    playModeAnimStartMs_ = GetTickCount64();
    playModeAnim_ = 0.0f;
    playModeAnimating_ = true;
}

void AudioController::UpdatePlayModeAnimation() {
    if (!playModeAnimating_) {
        return;
    }
    const ULONGLONG elapsed = GetTickCount64() - playModeAnimStartMs_;
    if (elapsed >= media_icons::kPlayModeGlyphAnimMs) {
        playModeAnim_ = 1.0f;
        playModeAnimating_ = false;
        return;
    }
    playModeAnim_ = static_cast<float>(elapsed) / media_icons::kPlayModeGlyphAnimMs;
}

void AudioController::StartVolumePopupAnimation(bool open) {
    const float target = open ? 1.0f : 0.0f;
    if (volumePopupAnimating_ && volumePopupAnimTo_ == target) {
        return;
    }
    if (!volumePopupAnimating_ && volumePopupAnim_ == target) {
        return;
    }
    volumePopupAnimFrom_ = volumePopupAnim_;
    volumePopupAnimTo_ = target;
    volumePopupAnimStartMs_ = GetTickCount64();
    volumePopupAnimating_ = true;
}

void AudioController::UpdateVolumePopupAnimation() {
    if (!volumePopupAnimating_) {
        return;
    }
    const float duration = volumePopupAnimTo_ > volumePopupAnimFrom_
                               ? edit_icons::kVolumePopupOpenMs
                               : edit_icons::kVolumePopupCloseMs;
    const float t = std::clamp(
        static_cast<float>(GetTickCount64() - volumePopupAnimStartMs_) / duration, 0.0f, 1.0f);
    volumePopupAnim_ = volumePopupAnimFrom_ + (volumePopupAnimTo_ - volumePopupAnimFrom_) * t;
    if (t >= 1.0f) {
        volumePopupAnim_ = volumePopupAnimTo_;
        volumePopupAnimating_ = false;
    }
}

void AudioController::RefreshLayout() {
    const AudioPlaybackState state = session_.state();
    const AudioTrackInfo* track = session_.current_track();
    const bool hasTrack = track != nullptr;
    const bool hasArtist = hasTrack && !track->tags.artist.empty();
    const bool hasAlbum = hasTrack && !AudioAlbumLine(*track).empty();
    const bool hasFormat = hasTrack && !AudioCodecLine(*track).empty();
    if (DeletingState(state) || !hasTrack) {
        volumePopup_ = false;
        volumePopupAnimating_ = false;
        volumePopupAnim_ = 0.0f;
        seeking_ = false;
        volumeDragging_ = false;
    }
    if (!CanShowQueueButton()) {
        if (queuePanelOpen_ || queuePanelAnimating_ || queuePanelAnim_ > 0.001f) {
            StartQueuePanelAnimation(false);
        }
        queuePanelOpen_ = false;
        queueHoverRow_ = -1;
        CancelQueuePress();
        queueSelected_ = 0;
        queueScrollPx_ = 0.0f;
        queueScrollTargetPx_ = 0.0f;
        queueScrollAnimating_ = false;
        queueScrollRemainder_ = 0;
    } else {
        const size_t count = session_.visible_count();
        if (count == 0) {
            if (queuePanelOpen_ || queuePanelAnimating_ || queuePanelAnim_ > 0.001f) {
                StartQueuePanelAnimation(false);
            }
            queuePanelOpen_ = false;
            CancelQueuePress();
            queueSelected_ = 0;
            queueScrollPx_ = 0.0f;
            queueScrollTargetPx_ = 0.0f;
            queueScrollAnimating_ = false;
        } else if (queueSelected_ >= count) {
            queueSelected_ = count - 1;
        }
    }
    const bool showDefaultPrompt =
        defaultPlayerPrompt_ && !DeletingState(state);
    layout_ = ComputeAudioLayout(width_, height_, topBar_, dpiScale_, margin_, hasTrack,
                                 volume_popup_visible(), hasArtist, hasAlbum, hasFormat,
                                 hasCover_, ErrorState(state), session_.can_go_next(),
                                 showDefaultPrompt, !session_.error_text().empty());
    queuePanelLayout_ = ComputeAudioQueuePanelLayout(width_, height_, dpiScale_);
    if (queuePanelOpen_) {
        EnsureQueueSelectionVisible();
    }
    SyncHintTarget();
}

void AudioController::SetDefaultPlayerPrompt(bool show) {
    if (defaultPlayerPrompt_ == show) {
        return;
    }
    defaultPlayerPrompt_ = show;
    RefreshLayout();
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::OnSessionChanged() { RefreshLayout(); }

void AudioController::LeaveAudioMode() {
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kAudioWheelTimerId);
    }
    wheel_.Clear();
    seeking_ = false;
    pressed_ = AudioHit::None;
    volumePopup_ = false;
    volumeDragging_ = false;
    volumePopupAnimating_ = false;
    volumePopupAnim_ = 0.0f;
    queuePanelOpen_ = false;
    queuePanelAnimating_ = false;
    queuePanelAnim_ = 0.0f;
    queuePanelAnimFrom_ = 0.0f;
    queuePanelAnimTo_ = 0.0f;
    queueHoverRow_ = -1;
    queuePressedRow_ = -1;
    queueScrollPx_ = 0.0f;
    queueScrollTargetPx_ = 0.0f;
    queueScrollAnimating_ = false;
    queueScrollRemainder_ = 0;
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    hintTarget_ = -1;
    hintGate_.SetTarget(-1);
    hover_ = AudioHit::None;
    playModeAnimating_ = false;
    playModeAnim_ = 1.0f;
}

int AudioController::HintKeyFor(AudioHit hit) const {
    switch (hit) {
        case AudioHit::PlayPause:
        case AudioHit::Previous:
        case AudioHit::Next:
        case AudioHit::PlayMode:
        case AudioHit::Queue:
        case AudioHit::Volume:
        case AudioHit::DefaultPlayerLink:
        case AudioHit::EmptyOpenFolder:
        case AudioHit::Retry:
        case AudioHit::NextTrack:
            // 渲染端按 AudioHit 解释提示目标，直接复用枚举避免维护第二套编号。
            return static_cast<int>(hit);
        default:
            return -1;
    }
}

bool AudioController::InteractiveHit(AudioHit hit) const {
    switch (hit) {
        case AudioHit::PlayPause:
        case AudioHit::Previous:
        case AudioHit::Next:
        case AudioHit::PlayMode:
        case AudioHit::Queue:
        case AudioHit::Volume:
        case AudioHit::SeekBar:
        case AudioHit::VolumeSlider:
        case AudioHit::DefaultPlayerLink:
        case AudioHit::EmptyOpenFolder:
        case AudioHit::Retry:
        case AudioHit::NextTrack:
            return true;
        default:
            return false;
    }
}

bool AudioController::ControlEnabled(AudioHit hit) const {
    const AudioPlaybackState state = session_.state();
    const bool deleting = DeletingState(state);
    const bool errorState = ErrorState(state);
    const bool hasTrack = session_.has_track();
    switch (hit) {
        case AudioHit::PlayPause:
            return hasTrack && !deleting;
        case AudioHit::Previous:
            return hasTrack && !deleting && session_.can_go_previous();
        case AudioHit::Next:
            return hasTrack && !deleting && session_.can_go_next();
        case AudioHit::PlayMode:
            return hasTrack && !deleting && !errorState;
        case AudioHit::Queue:
            return CanShowQueueButton();
        case AudioHit::Volume:
        case AudioHit::VolumeSlider:
            return hasTrack && !deleting;
        case AudioHit::SeekBar:
            return hasTrack && !deleting && !errorState &&
                   (state == AudioPlaybackState::Playing ||
                    state == AudioPlaybackState::Paused ||
                    state == AudioPlaybackState::Idle);
        case AudioHit::DefaultPlayerLink:
            return layout_.defaultPlayerLine.right > layout_.defaultPlayerLine.left;
        case AudioHit::EmptyOpenFolder:
            return !hasTrack && !deleting;
        case AudioHit::Retry:
            return hasTrack && !deleting && errorState;
        case AudioHit::NextTrack:
            return hasTrack && !deleting && errorState && session_.can_go_next();
        default:
            return false;
    }
}


void AudioController::SyncHintTarget() {
    const bool enabled =
        hover_ != AudioHit::None && InteractiveHit(hover_) && ControlEnabled(hover_);
    const int next = enabled ? HintKeyFor(hover_) : -1;
    if (next == hintTarget_) {
        return;
    }
    hintTarget_ = next;
    hintGate_.SetTarget(next);
}

void AudioController::SetHover(AudioHit hit) {
    if (hover_ == hit) {
        SyncHintTarget();
        return;
    }
    hover_ = hit;
    SyncHintTarget();
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::ClearHover() {
    SetHover(AudioHit::None);
}

void AudioController::SetVolumePopupOpen(bool open) {
    if (volumePopup_ == open) {
        return;
    }
    volumePopup_ = open;
    if (!open && volumeDragging_) {
        volumeDragging_ = false;
        pressed_ = AudioHit::None;
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
    }
    StartVolumePopupAnimation(open);
    RefreshLayout();
}

void AudioController::CloseVolumePopup() {
    if (!volumePopup_ && !volumePopupAnimating_) {
        return;
    }
    SetVolumePopupOpen(false);
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::Activate(AudioHit hit, int x, int y) {
    if (InteractiveHit(hit) && !ControlEnabled(hit)) {
        return;
    }
    switch (hit) {
        case AudioHit::PlayPause:
            session_.TogglePlayPause();
            break;
        case AudioHit::Previous:
            session_.Previous();
            break;
        case AudioHit::Next:
        case AudioHit::NextTrack:
            session_.Next();
            break;
        case AudioHit::PlayMode:
            session_.CyclePlayMode();
            StartPlayModeAnimation();
            break;
        case AudioHit::Queue:
            ToggleQueuePanel();
            break;
        case AudioHit::Volume:
            SetVolumePopupOpen(!volumePopup_);
            break;
        case AudioHit::DefaultPlayerLink:
            if (defaultPlayerCallback_) {
                defaultPlayerCallback_();
            }
            break;
        case AudioHit::Retry:
            session_.Retry();
            break;
        case AudioHit::EmptyOpenFolder:
            if (openFolderCallback_) {
                openFolderCallback_();
            }
            break;
        case AudioHit::SeekBar:
            seeking_ = true;
            pressed_ = AudioHit::SeekBar;
            seekPreview_ = ComputeAudioSeekRatio(layout_, static_cast<float>(x));
            SetCapture(hwnd_);
            break;
        case AudioHit::VolumeSlider:
            SetVolumePopupOpen(true);
            volumeDragging_ = true;
            pressed_ = AudioHit::VolumeSlider;
            session_.SetVolume(
                static_cast<double>(ComputeAudioVolumeRatio(layout_, static_cast<float>(y))) *
                100.0);
            SetCapture(hwnd_);
            break;
        default:
            break;
    }
    if (renderCallback_) {
        renderCallback_();
    }
}

bool AudioController::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const int x = GET_X_LPARAM(lParam);
    const int y = GET_Y_LPARAM(lParam);
    switch (message) {
        case WM_MOUSEMOVE: {
            if (queuePanelOpen_) {
                const int row = QueueRowAt(x, y);
                if (row != queueHoverRow_) {
                    queueHoverRow_ = row;
                    if (renderCallback_) {
                        renderCallback_();
                    }
                }
                if (hover_ != AudioHit::None) {
                    hover_ = AudioHit::None;
                    SyncHintTarget();
                }
                return true;
            }
            if (seeking_) {
                seekPreview_ = ComputeAudioSeekRatio(layout_, static_cast<float>(x));
                if (renderCallback_) {
                    renderCallback_();
                }
                return true;
            }
            if (volumeDragging_) {
                session_.SetVolume(static_cast<double>(ComputeAudioVolumeRatio(
                                       layout_, static_cast<float>(y))) *
                                   100.0);
                return true;
            }
            const AudioHit hit =
                HitTestAudioLayout(layout_, static_cast<float>(x), static_cast<float>(y),
                                   volumePopup_);
            SetHover(hit);
            return true;
        }
        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            if (queuePanelOpen_) {
                const int row = QueueRowAt(x, y);
                if (row >= 0) {
                    queueSelected_ = static_cast<size_t>(row);
                    queueScrollRemainder_ = 0;
                    queuePressedRow_ = row;
                    SetCapture(hwnd_);
                    session_.PlayQueuePosition(queueSelected_);
                    queueHoverRow_ = row;
                    EnsureQueueSelectionVisible();
                } else if (!PointInPanel(x, y)) {
                    CloseQueuePanel();
                    return true;
                }
                if (renderCallback_) {
                    renderCallback_();
                }
                return true;
            }
            const AudioHit hit =
                HitTestAudioLayout(layout_, static_cast<float>(x), static_cast<float>(y),
                                   volumePopup_);
            if (volumePopup_ && hit != AudioHit::Volume &&
                hit != AudioHit::VolumeSlider) {
                CloseVolumePopup();
                return true;
            }
            if (DeletingState(session_.state())) {
                return true;
            }
            Activate(hit, x, y);
            if (InteractiveHit(hit) && ControlEnabled(hit) && hit != AudioHit::SeekBar &&
                hit != AudioHit::VolumeSlider && hit != AudioHit::Volume) {
                pressed_ = hit;
                SetCapture(hwnd_);
            }
            hover_ = hit;
            SyncHintTarget();
            return true;
        }
        case WM_LBUTTONUP: {
            if (queuePanelOpen_) {
                if (queuePressedRow_ != -1) {
                    CancelQueuePress();
                    if (renderCallback_) {
                        renderCallback_();
                    }
                }
                return true;
            }
            if (seeking_) {
                const float ratio =
                    ComputeAudioSeekRatio(layout_, static_cast<float>(x));
                seeking_ = false;
                pressed_ = AudioHit::None;
                if (GetCapture() == hwnd_) {
                    ReleaseCapture();
                }
                session_.SeekToFraction(ratio);
                if (renderCallback_) {
                    renderCallback_();
                }
                return true;
            }
            if (volumeDragging_) {
                volumeDragging_ = false;
                pressed_ = AudioHit::None;
                if (GetCapture() == hwnd_) {
                    ReleaseCapture();
                }
                if (renderCallback_) {
                    renderCallback_();
                }
                return true;
            }
            if (pressed_ != AudioHit::None) {
                pressed_ = AudioHit::None;
                if (GetCapture() == hwnd_) {
                    ReleaseCapture();
                }
                const AudioHit hit =
                    HitTestAudioLayout(layout_, static_cast<float>(x), static_cast<float>(y),
                                       volumePopup_);
                SetHover(hit);
                if (renderCallback_) {
                    renderCallback_();
                }
                return true;
            }
            return true;
        }
        case WM_LBUTTONDBLCLK: {
            if (queuePanelOpen_) {
                if (!PointInPanel(x, y)) {
                    CloseQueuePanel();
                }
                return true;
            }
            const AudioHit hit =
                HitTestAudioLayout(layout_, static_cast<float>(x), static_cast<float>(y),
                                   volumePopup_);
            if (hit == AudioHit::Content || hit == AudioHit::None) {
                if (fullscreenCallback_) {
                    fullscreenCallback_();
                }
                return true;
            }
            if (!DeletingState(session_.state())) {
                Activate(hit, x, y);
            }
            return true;
        }
        case WM_MOUSEWHEEL: {
            const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta == 0 || DeletingState(session_.state())) {
                return true;
            }
            if (queuePanelOpen_ && (GetKeyState(VK_CONTROL) & 0x8000) == 0) {
                ScrollQueue(delta);
                return true;
            }
            HandleWheel(delta);
            return true;
        }
        case WM_MOUSELEAVE:
            ClearHover();
            if (queueHoverRow_ != -1) {
                queueHoverRow_ = -1;
                if (renderCallback_) {
                    renderCallback_();
                }
            }
            return false;
        case WM_CAPTURECHANGED:
            seeking_ = false;
            volumeDragging_ = false;
            pressed_ = AudioHit::None;
            queuePressedRow_ = -1;
            if (renderCallback_) {
                renderCallback_();
            }
            return true;
        case WM_KEYDOWN: {
            if (DeletingState(session_.state()) && wParam != VK_ESCAPE) {
                return true;
            }
            switch (wParam) {
                case VK_SPACE:
                    if ((lParam & (1LL << 30)) == 0) {
                        session_.TogglePlayPause();
                    }
                    return true;
                case VK_LEFT:
                    if (ControlEnabled(AudioHit::SeekBar)) {
                        session_.SeekRelative(-5.0);
                    }
                    return true;
                case VK_RIGHT:
                    if (ControlEnabled(AudioHit::SeekBar)) {
                        session_.SeekRelative(5.0);
                    }
                    return true;
                case VK_UP:
                    if (queuePanelOpen_) {
                        MoveQueueSelection(-1);
                        return true;
                    }
                    if (ControlEnabled(AudioHit::Volume)) {
                        session_.AdjustVolume(5.0);
                    }
                    return true;
                case VK_DOWN:
                    if (queuePanelOpen_) {
                        MoveQueueSelection(1);
                        return true;
                    }
                    if (ControlEnabled(AudioHit::Volume)) {
                        session_.AdjustVolume(-5.0);
                    }
                    return true;
                case 'M':
                    if (ControlEnabled(AudioHit::Volume)) {
                        session_.ToggleMute();
                    }
                    return true;
                case 'R':
                    if (ControlEnabled(AudioHit::PlayMode)) {
                        session_.CyclePlayMode();
                        StartPlayModeAnimation();
                    }
                    return true;
                case VK_PRIOR:
                    if (queuePanelOpen_) {
                        PageQueueSelection(-1);
                        return true;
                    }
                    if (ControlEnabled(AudioHit::Previous)) {
                        session_.Previous();
                    }
                    return true;
                case VK_NEXT:
                    if (queuePanelOpen_) {
                        PageQueueSelection(1);
                        return true;
                    }
                    if (ControlEnabled(AudioHit::Next)) {
                        session_.Next();
                    }
                    return true;
                case VK_RETURN:
                    if (queuePanelOpen_) {
                        PlayQueueSelected();
                        return true;
                    }
                    return false;
                case 'Q':
                    if (queuePanelOpen_) {
                        CloseQueuePanel();
                    } else {
                        ToggleQueuePanel();
                    }
                    return true;
                case VK_DELETE:
                    if (queuePanelOpen_) {
                        DeleteQueueSelected((GetKeyState(VK_SHIFT) & 0x8000) != 0);
                    } else {
                        session_.DeleteCurrent((GetKeyState(VK_SHIFT) & 0x8000) != 0);
                    }
                    return true;
                case VK_ESCAPE:
                    if (volumePopup_) {
                        CloseVolumePopup();
                        return true;
                    }
                    if (queuePanelOpen_) {
                        CloseQueuePanel();
                        return true;
                    }
                    return false;
                default:
                    return false;
            }
        }
        default:
            return false;
    }
}

bool AudioController::HandleTimer(UINT_PTR timerId) {
    if (timerId == kAudioWheelTimerId) {
        ApplyPendingWheel();
        return true;
    }
    if (timerId == kAudioHintTimerId) {
        return hintGate_.OnTimer(timerId);
    }
    return false;
}

bool AudioController::UpdateCursor() {
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd_, &cursor);
    if (queuePanelOpen_) {
        const int row = QueueRowAt(cursor.x, cursor.y);
        SetCursor(LoadCursorW(nullptr, row >= 0 ? IDC_HAND : IDC_ARROW));
        return true;
    }
    if (seeking_ || volumeDragging_) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return true;
    }
    const AudioHit hit = HitTestAudioLayout(layout_, static_cast<float>(cursor.x),
                                            static_cast<float>(cursor.y), volumePopup_);
    if (!InteractiveHit(hit)) {
        return false;
    }
    const bool enabled = ControlEnabled(hit);
    SetCursor(LoadCursorW(nullptr, enabled ? IDC_HAND : IDC_NO));
    return true;
}

void AudioController::CancelDrag() {
    seeking_ = false;
    volumeDragging_ = false;
    pressed_ = AudioHit::None;
    if (renderCallback_) {
        renderCallback_();
    }
}

void AudioController::HandleWheel(short delta) {
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        if (ControlEnabled(AudioHit::Volume)) {
            session_.AdjustVolume(static_cast<double>(delta) / 120.0 * 5.0);
        }
        return;
    }
    const int steps = wheel_.AddWheelDelta(static_cast<int>(delta));
    if (steps == 0) {
        return;
    }
    SetTimer(hwnd_, kAudioWheelTimerId, kAudioWheelSettleMs, nullptr);
}

void AudioController::ApplyPendingWheel() {
    KillTimer(hwnd_, kAudioWheelTimerId);
    const int steps = wheel_.TakePendingSteps();
    if (steps == 0) {
        return;
    }
    session_.Skip(steps);
}

}  // namespace mediapeek
