#include "presentation/interaction/video_input.h"

namespace mediapeek {
namespace {

bool InRect(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

}  // namespace

VideoBarHit HitTestVideoBar(int x, int y, uint32_t clientWidth, uint32_t clientHeight,
                            float dpiScale, bool volumePopup, float slideOffset,
                            bool speedPopup) {
    VideoBarLayout layout = ComputeVideoBarLayout(
        static_cast<float>(clientWidth), static_cast<float>(clientHeight), dpiScale,
        volumePopup, speedPopup);
    TranslateVideoBarLayout(layout, slideOffset);
    const float px = static_cast<float>(x);
    const float py = static_cast<float>(y);
    if (volumePopup) {
        if (InRect(layout.volumePopup, px, py)) {
            const D2D1_RECT_F sliderArea =
                D2D1::RectF(layout.volumePopup.left, layout.volumeTrack.top,
                            layout.volumePopup.right, layout.volumeTrack.bottom);
            if (InRect(sliderArea, px, py)) {
                return VideoBarHit::VolumeSlider;
            }
            return VideoBarHit::None;
        }
    }
    if (speedPopup && HitTestVideoSpeedOption(layout, x, y) >= 0) {
        return VideoBarHit::SpeedOption;
    }
    if (!InRect(layout.panel, px, py)) {
        return VideoBarHit::None;
    }
    if (InRect(layout.previous, px, py)) {
        return VideoBarHit::Previous;
    }
    if (InRect(layout.rewind, px, py)) {
        return VideoBarHit::Rewind;
    }
    if (InRect(layout.play, px, py)) {
        return VideoBarHit::PlayButton;
    }
    if (InRect(layout.forward, px, py)) {
        return VideoBarHit::Forward;
    }
    if (InRect(layout.next, px, py)) {
        return VideoBarHit::Next;
    }
    if (InRect(layout.seek, px, py)) {
        return VideoBarHit::SeekBar;
    }
    if (InRect(layout.volume, px, py)) {
        return VideoBarHit::Volume;
    }
    if (InRect(layout.repeat, px, py)) {
        return VideoBarHit::Repeat;
    }
    if (InRect(layout.speed, px, py)) {
        return VideoBarHit::Speed;
    }
    return VideoBarHit::None;
}

int HitTestVideoSpeedOption(const VideoBarLayout& layout, int x, int y) {
    const float px = static_cast<float>(x);
    const float py = static_cast<float>(y);
    for (int index = 0; index < kVideoSpeedPresetCount; ++index) {
        if (InRect(layout.speedOptions[index], px, py)) {
            return index;
        }
    }
    return -1;
}

bool IsOverVideoContent(int y, uint32_t clientHeight, float dpiScale) {
    return static_cast<float>(y) <
           static_cast<float>(clientHeight) - (kVideoBarHeightDip + kVideoBarBottomDip) * dpiScale;
}

}  // namespace mediapeek
