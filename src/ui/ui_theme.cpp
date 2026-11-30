#include "ui/ui_theme.h"

#include <d2d1helper.h>

#include <algorithm>

namespace mediapeek {
namespace {

bool Contains(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

}  // namespace

ChromeLayout ComputeChromeLayout(float width, float height, float dpiScale) {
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

    const float deleteSize = kDeleteButtonSizeDip * scale;
    layout.deleteButton = D2D1::RectF(layout.minimizeButton.left - 12.0f * scale - deleteSize,
                                      (barHeight - deleteSize) * 0.5f,
                                      layout.minimizeButton.left - 12.0f * scale,
                                      (barHeight + deleteSize) * 0.5f);

    const float padding = kTitlePaddingDip * scale;
    const float logoSize = kLogoSizeDip * scale;
    layout.logo = D2D1::RectF(padding, (barHeight - logoSize) * 0.5f, padding + logoSize,
                             (barHeight + logoSize) * 0.5f);

    const float metaRight = layout.deleteButton.left - 18.0f * scale;
    const float metaLeft = std::min(width * 0.5f, metaRight);
    layout.meta = D2D1::RectF(metaLeft, 0.0f, metaRight, barHeight);
    layout.title = D2D1::RectF(layout.logo.right + 12.0f * scale, 0.0f,
                               std::max(layout.logo.right + 12.0f * scale,
                                        metaLeft - 16.0f * scale),
                               barHeight);
    return layout;
}

ChromeButton HitTestChromeButton(const ChromeLayout& layout, float x, float y) {
    if (Contains(layout.closeButton, x, y)) {
        return ChromeButton::Close;
    }
    if (Contains(layout.maximizeButton, x, y)) {
        return ChromeButton::Maximize;
    }
    if (Contains(layout.minimizeButton, x, y)) {
        return ChromeButton::Minimize;
    }
    if (Contains(layout.deleteButton, x, y)) {
        return ChromeButton::Delete;
    }
    return ChromeButton::None;
}

}  // namespace mediapeek
