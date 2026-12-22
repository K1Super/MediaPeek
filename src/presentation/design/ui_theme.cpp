#include "presentation/design/ui_theme.h"

#include <d2d1helper.h>

#include <algorithm>

namespace mediapeek {
namespace {

bool Contains(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

}  // namespace

ChromeLayout ComputeChromeLayout(float width, float height, float dpiScale,
                                 float nowPlayingWidth) {
    const float scale = std::max(1.0f, dpiScale);
    ChromeLayout layout;
    layout.titleBar = D2D1::RectF(0.0f, 0.0f, width, std::min(height, kTitleBarHeightDip * scale));

    const float captionWidth = kCaptionButtonWidthDip * scale;
    const float barHeight = layout.titleBar.bottom;
    layout.closeButton = D2D1::RectF(width - captionWidth, 0.0f, width, barHeight);
    layout.maximizeButton =
        D2D1::RectF(width - captionWidth * 2.0f, 0.0f, width - captionWidth, barHeight);
    layout.minimizeButton =
        D2D1::RectF(width - captionWidth * 3.0f, 0.0f, width - captionWidth * 2.0f, barHeight);

    const float padding = kTitlePaddingDip * scale;
    const float logoSize = kLogoSizeDip * scale;
    layout.logo = D2D1::RectF(padding, (barHeight - logoSize) * 0.5f, padding + logoSize,
                             (barHeight + logoSize) * 0.5f);

    float metaRight = layout.minimizeButton.left - 14.0f * scale;
    if (nowPlayingWidth > 0.0f) {
        metaRight -= nowPlayingWidth + kNowPlayingChipGapDip * scale;
    }
    layout.title = D2D1::RectF(layout.logo.right + 12.0f * scale, 0.0f,
                               std::max(layout.logo.right + 12.0f * scale, metaRight),
                               barHeight);
    return layout;
}

D2D1_RECT_F ComputeNowPlayingChipRect(float clientWidth, float dpiScale, bool compact) {
    const float scale = std::max(1.0f, dpiScale);
    const float chipWidth =
        (compact ? kNowPlayingChipCompactWidthDip : kNowPlayingChipWidthDip) * scale;
    const float chipHeight = kNowPlayingChipHeightDip * scale;
    const float right =
        clientWidth - kCaptionButtonWidthDip * 3.0f * scale - kNowPlayingChipGapDip * scale;
    const float top = (kTitleBarHeightDip * scale - chipHeight) * 0.5f;
    return D2D1::RectF(right - chipWidth, top, right, top + chipHeight);
}

ChromeButton HitTestChromeButton(const ChromeLayout& layout, float x, float y,
                                 const D2D1_RECT_F* nowPlaying) {
    if (Contains(layout.closeButton, x, y)) {
        return ChromeButton::Close;
    }
    if (Contains(layout.maximizeButton, x, y)) {
        return ChromeButton::Maximize;
    }
    if (Contains(layout.minimizeButton, x, y)) {
        return ChromeButton::Minimize;
    }
    if (nowPlaying != nullptr && Contains(*nowPlaying, x, y)) {
        return ChromeButton::NowPlaying;
    }
    return ChromeButton::None;
}

}  // namespace mediapeek
