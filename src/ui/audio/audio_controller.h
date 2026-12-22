#pragma once

#include <windows.h>

#include <functional>

#include "domain/audio/audio_session.h"
#include "presentation/design/audio_layout.h"
#include "ui/widgets/hover_hint.h"
#include "presentation/interaction/navigation_coalescer.h"

namespace mediapeek {

// 音频手势定时器：滚轮切歌合并 120ms。全窗口唯一。
constexpr UINT_PTR kAudioWheelTimerId = 10;
constexpr UINT kAudioWheelSettleMs = 120;

// 音频界面输入路由：命中、悬停、按压、进度/音量拖拽、快捷键与滚轮合并。
// 只在 Audio 模式下由 MainWindow 调用；绘制由 AudioRenderer 完成。
class AudioController {
public:
    using RenderCallback = std::function<void()>;
    using OpenFolderCallback = std::function<void()>;
    using FullscreenCallback = std::function<void()>;
    using DefaultPlayerCallback = std::function<void()>;

    AudioController(HWND hwnd, AudioSession& session);

    void Initialize(RenderCallback renderCallback, OpenFolderCallback openFolder,
                    FullscreenCallback toggleFullscreen,
                    DefaultPlayerCallback openDefaultPlayerSettings);

    // 每帧或输入前刷新：使用最近一次窗口尺寸与当前曲目重新计算布局。
    void BeginFrame(float width, float height, float topBar, float dpiScale, float margin,
                    bool hasCover = true);
    const AudioLayout& layout() const { return layout_; }

    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandleTimer(UINT_PTR timerId);
    bool UpdateCursor();
    void CancelDrag();
    void ClearHover();

    AudioHit hover() const { return hover_; }
    AudioHit pressed() const { return pressed_; }
    bool seeking() const { return seeking_; }
    float seek_preview() const { return seekPreview_; }
    bool volume_popup() const { return volumePopup_; }
    // 弹层可见状态包含展开与收起过渡帧，绘制使用该状态；命中仍以 volume_popup() 为准。
    bool volume_popup_visible() const {
        return volumePopup_ || volumePopupAnimating_ || volumePopupAnim_ > 0.001f;
    }
    float volume_popup_anim() const { return volumePopupAnim_; }
    bool volume_popup_animating() const { return volumePopupAnimating_; }
    bool volume_dragging() const { return volumeDragging_; }
    int hint_target() const { return hintTarget_; }
    bool hint_visible() const { return hintGate_.Visible(); }
    float play_mode_anim() const { return playModeAnim_; }
    bool play_mode_animating() const { return playModeAnimating_; }
    bool queue_panel_open() const { return queuePanelOpen_; }
    float queue_panel_anim() const { return queuePanelAnim_; }
    bool queue_animating() const { return queuePanelAnimating_ || queueScrollAnimating_; }
    size_t queue_selected() const { return queueSelected_; }
    float queue_scroll_px() const { return queueScrollPx_; }
    int queue_hover_row() const { return queueHoverRow_; }
    int queue_pressed_row() const { return queuePressedRow_; }
    bool default_player_prompt_visible() const {
        return layout_.defaultPlayerLine.right > layout_.defaultPlayerLine.left;
    }
    void SetDefaultPlayerPrompt(bool show);
    // 曲目或状态变化后收起失效的弹层与拖拽。
    void OnSessionChanged();
    // 离开音频模式：撤销滚轮合并、弹层与拖拽，避免回到图片/视频后误触发。
    void LeaveAudioMode();

private:
    void RefreshLayout();
    void Activate(AudioHit hit, int x, int y);
    void SetHover(AudioHit hit);
    void SyncHintTarget();
    int HintKeyFor(AudioHit hit) const;
    bool InteractiveHit(AudioHit hit) const;
    bool ControlEnabled(AudioHit hit) const;
    bool CanShowQueueButton() const;
    void ToggleQueuePanel();
    void CloseQueuePanel();
    void CancelQueuePress();
    void StartQueuePanelAnimation(bool open);
    void UpdateQueuePanelAnimation();
    void SetQueueScrollTarget(float target);
    void UpdateQueueScrollAnimation();
    float QueuePanelOffsetX() const;
    int QueueRowAt(int x, int y) const;
    void EnsureQueueSelectionVisible();
    int QueueHoverRowFromCursor() const;
    void MoveQueueSelection(int delta);
    void PageQueueSelection(int direction);
    void ScrollQueue(short delta);
    void PlayQueueSelected();
    void DeleteQueueSelected(bool permanent);
    bool PointInPanel(int x, int y) const;
    void HandleWheel(short delta);
    void ApplyPendingWheel();
    void CloseVolumePopup();
    void SetVolumePopupOpen(bool open);
    void StartVolumePopupAnimation(bool open);
    void UpdateVolumePopupAnimation();
    void StartPlayModeAnimation();
    void UpdatePlayModeAnimation();

    HWND hwnd_ = nullptr;
    AudioSession& session_;
    RenderCallback renderCallback_;
    OpenFolderCallback openFolderCallback_;
    FullscreenCallback fullscreenCallback_;
    DefaultPlayerCallback defaultPlayerCallback_;

    float width_ = 0.0f;
    float height_ = 0.0f;
    float topBar_ = 0.0f;
    float dpiScale_ = 1.0f;
    float margin_ = 0.0f;
    bool hasCover_ = false;

    AudioLayout layout_;
    AudioHit hover_ = AudioHit::None;
    AudioHit pressed_ = AudioHit::None;
    bool seeking_ = false;
    float seekPreview_ = 0.0f;
    bool volumePopup_ = false;
    bool volumeDragging_ = false;
    bool volumePopupAnimating_ = false;
    float volumePopupAnim_ = 0.0f;
    float volumePopupAnimFrom_ = 0.0f;
    float volumePopupAnimTo_ = 0.0f;
    ULONGLONG volumePopupAnimStartMs_ = 0;
    bool defaultPlayerPrompt_ = false;
    bool queuePanelOpen_ = false;
    bool queuePanelAnimating_ = false;
    float queuePanelAnim_ = 0.0f;
    float queuePanelAnimFrom_ = 0.0f;
    float queuePanelAnimTo_ = 0.0f;
    ULONGLONG queuePanelAnimStartMs_ = 0;
    size_t queueSelected_ = 0;
    float queueScrollPx_ = 0.0f;
    float queueScrollTargetPx_ = 0.0f;
    bool queueScrollAnimating_ = false;
    float queueScrollAnimFrom_ = 0.0f;
    ULONGLONG queueScrollAnimStartMs_ = 0;
    int queueHoverRow_ = -1;
    int queuePressedRow_ = -1;
    int queueScrollRemainder_ = 0;
    AudioQueuePanelLayout queuePanelLayout_;
    int hintTarget_ = -1;
    HoverHintGate hintGate_;
    NavigationCoalescer wheel_;
    bool playModeAnimating_ = false;
    ULONGLONG playModeAnimStartMs_ = 0;
    float playModeAnim_ = 1.0f;
};

}  // namespace mediapeek
