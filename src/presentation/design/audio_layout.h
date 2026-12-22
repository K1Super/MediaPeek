#pragma once

#include <cstddef>
#include <d2d1.h>

namespace mediapeek {

enum class AudioHit {
    None,
    PlayPause,
    Previous,
    Next,
    PlayMode,
    Queue,
    Volume,
    SeekBar,
    VolumeSlider,
    DefaultPlayerLink,
    EmptyOpenFolder,
    Retry,
    NextTrack,
    Content,
};

// 音频界面布局：宽/窄两套、全部命中矩形与进度/音量换算共用同一几何。
struct AudioLayout {
    bool visible = false;
    bool narrow = false;
    bool hasTrack = false;
    float scale = 1.0f;
    float coverSize = 0.0f;
    D2D1_RECT_F content{};
    D2D1_RECT_F cover{};
    D2D1_RECT_F title{};
    D2D1_RECT_F artist{};
    D2D1_RECT_F album{};
    D2D1_RECT_F format{};
    // 进度轨命中区（含上下留白），以及居中的可视细线。
    D2D1_RECT_F progressTrack{};
    D2D1_RECT_F progressLine{};
    D2D1_RECT_F positionText{};
    D2D1_RECT_F durationText{};
    D2D1_RECT_F play{};
    D2D1_RECT_F previous{};
    D2D1_RECT_F next{};
    D2D1_RECT_F playMode{};
    D2D1_RECT_F queue{};
    D2D1_RECT_F volume{};
    D2D1_RECT_F volumePopup{};
    D2D1_RECT_F volumeTrack{};
    D2D1_RECT_F defaultPlayerLine{};
    D2D1_RECT_F emptyTitle{};
    D2D1_RECT_F emptySubtitle{};
    D2D1_RECT_F emptyError{};
    D2D1_RECT_F emptyAction{};
    D2D1_RECT_F errorReason{};
    D2D1_RECT_F retry{};
    D2D1_RECT_F nextTrack{};
};

AudioLayout ComputeAudioLayout(float width, float height, float topBar, float dpiScale,
                               float margin, bool hasTrack, bool volumePopup,
                               bool hasArtist = false, bool hasAlbum = false,
                               bool hasFormat = false, bool hasCover = true,
                               bool errorState = false, bool showNextTrack = true,
                               bool showDefaultPlayerPrompt = false,
                               bool showEmptyError = false);

AudioHit HitTestAudioLayout(const AudioLayout& layout, float x, float y, bool volumePopup);
// 进度轨与音量胶囊的比例换算：结果夹在 0..1。
float ComputeAudioSeekRatio(const AudioLayout& layout, float x);
float ComputeAudioVolumeRatio(const AudioLayout& layout, float y);

// 队列面板展开/收起与滚动动效：时长（毫秒）、右侧滑入距离与共用的缓出曲线。
constexpr float kAudioQueuePanelOpenMs = 200.0f;
constexpr float kAudioQueuePanelCloseMs = 160.0f;
constexpr float kAudioQueuePanelSlideDip = 24.0f;
constexpr float kAudioQueueScrollAnimMs = 150.0f;
inline float EaseAudioQueueMotion(float progress) {
    const float clamped = progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
    const float inverse = 1.0f - clamped;
    return 1.0f - inverse * inverse * inverse;
}

// 右侧浮层队列面板几何：宽 380、右 16、上 54、下 16，行高 44 DIP。
struct AudioQueuePanelLayout {
    bool visible = false;
    float scale = 1.0f;
    D2D1_RECT_F panel{};
    D2D1_RECT_F list{};
    float rowHeight = 0.0f;
    size_t visibleRows = 0;
};

AudioQueuePanelLayout ComputeAudioQueuePanelLayout(float width, float height, float dpiScale);
// 返回面板内命中的可见行下标；未命中或超出 rowCount 返回 -1。
int HitTestAudioQueueRow(const AudioQueuePanelLayout& layout, float x, float y,
                         float scrollPixels, size_t rowCount);
// 将滚动偏移限制在 [0, 总内容高度 - 可视区高度]。
float ClampAudioQueueScroll(float scrollPixels, const AudioQueuePanelLayout& layout,
                            size_t rowCount);

}  // namespace mediapeek
