#include "ui/video_input.h"

#include "ui/video_layout.h"

namespace mediapeek {

VideoBarHit HitTestVideoBar(int x, int y, uint32_t clientWidth, uint32_t clientHeight,
                            float dpiScale) {
    if (IsOverVideoContent(y, clientHeight, dpiScale)) {
        return VideoBarHit::None;
    }
    if (static_cast<float>(x) >= kVideoPlayLeftDip * dpiScale &&
        static_cast<float>(x) <= kVideoPlayRightDip * dpiScale) {
        return VideoBarHit::PlayButton;
    }
    const float seekLeft = kVideoSeekLeftDip * dpiScale;
    const float seekRight =
        static_cast<float>(clientWidth) - kVideoSeekRightPaddingDip * dpiScale;
    if (static_cast<float>(x) >= seekLeft && static_cast<float>(x) <= seekRight) {
        return VideoBarHit::SeekBar;
    }
    return VideoBarHit::None;
}

bool IsOverVideoContent(int y, uint32_t clientHeight, float dpiScale) {
    return static_cast<float>(y) <
           static_cast<float>(clientHeight) - kVideoBarHeightDip * dpiScale;
}

}  // namespace mediapeek
