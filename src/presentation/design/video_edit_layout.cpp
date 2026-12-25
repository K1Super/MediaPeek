#include "presentation/design/video_edit_layout.h"

#include <algorithm>
#include <cmath>

#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

D2D1_RECT_F MakeRect(float left, float top, float right, float bottom) {
    return D2D1::RectF(left, top, right, bottom);
}

D2D1_RECT_F LerpRect(const D2D1_RECT_F& from, const D2D1_RECT_F& to, float progress) {
    const float t = std::clamp(progress, 0.0f, 1.0f);
    return MakeRect(from.left + (to.left - from.left) * t, from.top + (to.top - from.top) * t,
                    from.right + (to.right - from.right) * t,
                    from.bottom + (to.bottom - from.bottom) * t);
}

uint32_t LerpColor(uint32_t from, uint32_t to, float progress) {
    const float t = std::clamp(progress, 0.0f, 1.0f);
    const auto channel = [t](uint32_t start, uint32_t end) {
        const float value =
            static_cast<float>(start) + (static_cast<float>(end) - static_cast<float>(start)) * t;
        return static_cast<uint32_t>(std::clamp(std::lround(value), 0L, 255L));
    };
    return (channel((from >> 16) & 0xFF, (to >> 16) & 0xFF) << 16) |
           (channel((from >> 8) & 0xFF, (to >> 8) & 0xFF) << 8) |
           channel(from & 0xFF, to & 0xFF);
}

}  // namespace

VideoEditLayout ComputeVideoEditLayout(float contentWidth, float contentHeight, float topBar,
                                       float dpiScale) {
    VideoEditLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    layout.content = MakeRect(0.0f, topBar, std::max(0.0f, contentWidth),
                              std::max(0.0f, contentHeight));
    const float dockLeft = std::max(
        0.0f, contentWidth - kDockWidthDip * scale - kDockRightMarginDip * scale);
    const float totalHeight =
        (kDockPaddingDip * 2.0f + kDockButtonSizeDip * 5.0f + kDockButtonGapDip * 4.0f) *
        scale;
    const float areaHeight = std::max(0.0f, contentHeight - topBar);
    const float dockTop = topBar + std::max(kDockMinTopDip * scale,
                                            (areaHeight - totalHeight) * 0.5f);
    layout.dock = MakeRect(dockLeft, dockTop, dockLeft + kDockWidthDip * scale,
                           dockTop + totalHeight);
    float cursor = layout.dock.top + kDockPaddingDip * scale;
    for (int index = 0; index < 5; ++index) {
        layout.dockItems[index] =
            MakeRect(layout.dock.left + kDockPaddingDip * scale, cursor,
                     layout.dock.left + kDockPaddingDip * scale + kDockButtonSizeDip * scale,
                     cursor + kDockButtonSizeDip * scale);
        cursor += kDockButtonSizeDip * scale;
        if (index < 4) {
            cursor += kDockButtonGapDip * scale;
        }
    }
    return layout;
}

bool IsInsideVideoDock(const VideoEditLayout& layout, float x, float y) {
    return x >= layout.dock.left && x < layout.dock.right && y >= layout.dock.top &&
           y < layout.dock.bottom;
}

VideoDockAction HitTestVideoDock(const VideoEditLayout& layout, float x, float y) {
    if (!IsInsideVideoDock(layout, x, y)) {
        return VideoDockAction::None;
    }
    constexpr VideoDockAction actions[5] = {
        VideoDockAction::Edit, VideoDockAction::Reset, VideoDockAction::Save,
        VideoDockAction::SaveAs, VideoDockAction::Delete,
    };
    for (int index = 0; index < 5; ++index) {
        const D2D1_RECT_F& rect = layout.dockItems[index];
        if (x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom) {
            return actions[index];
        }
    }
    return VideoDockAction::None;
}

namespace {

constexpr float kCropBarHeightDip = 38.0f;
constexpr float kCropBarBottomDip = 22.0f;
constexpr float kCropBarPaddingDip = 10.0f;
const float kRatioWidths[6] = {40.0f, 44.0f, 36.0f, 40.0f, 40.0f, 48.0f};
constexpr float kRatioGapDip = 4.0f;
constexpr float kCropReadoutWidthDip = 88.0f;
constexpr float kCropLengthWidthDip = 64.0f;

}  // namespace

VideoCropLayout ComputeVideoCropLayout(float width, float height, float dpiScale) {
    VideoCropLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    float total = kCropBarPaddingDip * 2.0f;
    for (int index = 0; index < 6; ++index) {
        total += kRatioWidths[index];
        if (index < 5) {
            total += kRatioGapDip;
        }
    }
    total += 12.0f + kCropLengthWidthDip + 10.0f + kCropReadoutWidthDip + 10.0f + 52.0f +
             6.0f + 56.0f;
    total *= scale;
    const float left = std::max(8.0f * scale, (width - total) * 0.5f);
    const float top = std::max(0.0f, height - kCropBarBottomDip * scale -
                                        kCropBarHeightDip * scale);
    layout.bar = D2D1::RectF(left, top, left + total,
                             top + kCropBarHeightDip * scale);
    float cursor = layout.bar.left + kCropBarPaddingDip * scale;
    for (int index = 0; index < 6; ++index) {
        layout.ratios[index] =
            D2D1::RectF(cursor, layout.bar.top + 6.0f * scale,
                        cursor + kRatioWidths[index] * scale,
                        layout.bar.bottom - 6.0f * scale);
        cursor += kRatioWidths[index] * scale;
        if (index < 5) {
            cursor += kRatioGapDip * scale;
        }
    }
    cursor += 12.0f * scale;
    layout.lengthChip = D2D1::RectF(cursor, layout.bar.top + 6.0f * scale,
                                    cursor + kCropLengthWidthDip * scale,
                                    layout.bar.bottom - 6.0f * scale);
    cursor += (kCropLengthWidthDip + 10.0f) * scale;
    layout.readout = D2D1::RectF(cursor, layout.bar.top + 6.0f * scale,
                                 cursor + kCropReadoutWidthDip * scale,
                                 layout.bar.bottom - 6.0f * scale);
    cursor += (kCropReadoutWidthDip + 10.0f) * scale;
    layout.cancel = D2D1::RectF(cursor, layout.bar.top + 6.0f * scale,
                                cursor + 52.0f * scale, layout.bar.bottom - 6.0f * scale);
    cursor += 58.0f * scale;
    layout.apply = D2D1::RectF(cursor, layout.bar.top + 6.0f * scale,
                               cursor + 56.0f * scale, layout.bar.bottom - 6.0f * scale);
    return layout;
}

float VideoCropReservedPixels(float dpiScale) {
    return (kCropBarHeightDip + kCropBarBottomDip) * std::max(1.0f, dpiScale);
}

VideoTrimLayout ComputeVideoTrimLayout(float width, float height, float dpiScale) {
    VideoTrimLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    const float barHeight = 64.0f * scale;
    const float barTop = std::max(0.0f, height - barHeight);
    layout.bar = D2D1::RectF(0.0f, barTop, width, height);
    const float centerY = barTop + barHeight * 0.5f;
    layout.play = D2D1::RectF(12.0f * scale, centerY - 20.0f * scale,
                              60.0f * scale, centerY + 20.0f * scale);
    layout.readout = D2D1::RectF(68.0f * scale, barTop,
                                 236.0f * scale, height);
    layout.cropTool = D2D1::RectF(width - 250.0f * scale, centerY - 15.0f * scale,
                                   width - 190.0f * scale, centerY + 15.0f * scale);
    layout.cancel = D2D1::RectF(width - 182.0f * scale, centerY - 15.0f * scale,
                                width - 126.0f * scale, centerY + 15.0f * scale);
    layout.apply = D2D1::RectF(width - 120.0f * scale, centerY - 15.0f * scale,
                               width - 64.0f * scale, centerY + 15.0f * scale);
    const float trackLeft = 250.0f * scale;
    const float trackRight = std::max(trackLeft, width - 258.0f * scale);
    layout.track = D2D1::RectF(trackLeft, centerY - 10.0f * scale, trackRight,
                               centerY + 10.0f * scale);
    return layout;
}

VideoExportLayout ComputeVideoExportLayout(float width, float height, float topBar,
                                           float dpiScale) {
    VideoExportLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    const float panelWidth = kDockWidthDip * scale;
    const float panelHeight = 116.0f * scale;
    const float left = std::max(0.0f, width - panelWidth - kDockRightMarginDip * scale);
    const float areaHeight = std::max(0.0f, height - topBar);
    const float top = topBar + std::max(kDockMinTopDip * scale,
                                        (areaHeight - panelHeight) * 0.5f);
    layout.panel = D2D1::RectF(left, top, left + panelWidth, top + panelHeight);
    layout.cancel = D2D1::RectF(layout.panel.left + 6.0f * scale,
                                layout.panel.bottom - 42.0f * scale,
                                layout.panel.right - 6.0f * scale,
                                layout.panel.bottom - 6.0f * scale);
    return layout;
}

VideoConfirmLayout ComputeVideoConfirmLayout(float width, float height, float topBar,
                                             float dpiScale) {
    VideoConfirmLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    const float popupWidth = 360.0f * scale;
    const float popupHeight = 132.0f * scale;
    const float left = std::max(8.0f * scale, (width - popupWidth) * 0.5f);
    const float areaHeight = std::max(0.0f, height - topBar);
    const float top = topBar + std::max(8.0f * scale, (areaHeight - popupHeight) * 0.5f);
    layout.popup =
        D2D1::RectF(left, top, left + popupWidth, top + popupHeight);
    layout.primary = D2D1::RectF(left + 14.0f * scale, top + 92.0f * scale,
                                 left + 92.0f * scale, top + 120.0f * scale);
    layout.cancel = D2D1::RectF(left + popupWidth - 80.0f * scale, top + 92.0f * scale,
                                left + popupWidth - 14.0f * scale, top + 120.0f * scale);
    return layout;
}

D2D1_RECT_F ComputeVideoContentRect(float width, float height, float topBar,
                                    float bottomInset, int displayWidth,
                                    int displayHeight) {
    const float contentHeight = std::max(0.0f, height - topBar - bottomInset);
    if (width <= 0.0f || contentHeight <= 0.0f || displayWidth <= 0 || displayHeight <= 0) {
        return D2D1::RectF();
    }
    const float aspect =
        static_cast<float>(displayWidth) / static_cast<float>(displayHeight);
    float videoWidth = width;
    float videoHeight = width / aspect;
    if (videoHeight > contentHeight) {
        videoHeight = contentHeight;
        videoWidth = contentHeight * aspect;
    }
    const float left = (width - videoWidth) * 0.5f;
    const float top = topBar + (contentHeight - videoHeight) * 0.5f;
    return D2D1::RectF(left, top, left + videoWidth, top + videoHeight);
}

VideoCanvasFrame ComputeVideoBrowseFrame(float width, float height, float topBar,
                                         int displayWidth, int displayHeight,
                                         const VideoCropRect* crop) {
    VideoCanvasFrame frame;
    const float contentHeight = std::max(0.0f, height - topBar);
    if (width <= 0.0f || contentHeight <= 0.0f || displayWidth <= 0 || displayHeight <= 0) {
        return frame;
    }
    // 纹理尺寸与窗口内容区一致：整幅源矩形与视频内容矩形共用同一基准。
    const D2D1_RECT_F contentSource =
        ComputeVideoContentRect(width, contentHeight, 0.0f, 0.0f, displayWidth, displayHeight);
    const D2D1_RECT_F videoRect =
        ComputeVideoContentRect(width, height, topBar, 0.0f, displayWidth, displayHeight);
    if (contentSource.right <= contentSource.left || contentSource.bottom <= contentSource.top ||
        videoRect.right <= videoRect.left || videoRect.bottom <= videoRect.top) {
        return frame;
    }
    frame.contentSource = contentSource;
    if (crop == nullptr) {
        // 整幅铺满：画面之外的底色与纹理黑边同色，与整纹理绘制完全一致。
        frame.destination = videoRect;
        frame.source = contentSource;
        frame.backdropAlpha = 1.0f;
        frame.backdropColor = 0x000000;
        return frame;
    }
    const float fullWidth = contentSource.right - contentSource.left;
    const float fullHeight = contentSource.bottom - contentSource.top;
    const float left = std::clamp(crop->left, 0.0f, 1.0f);
    const float top = std::clamp(crop->top, 0.0f, 1.0f);
    const float right = std::clamp(crop->right, left + 0.0001f, 1.0f);
    const float bottom = std::clamp(crop->bottom, top + 0.0001f, 1.0f);
    frame.source =
        MakeRect(contentSource.left + left * fullWidth, contentSource.top + top * fullHeight,
                 contentSource.left + right * fullWidth, contentSource.top + bottom * fullHeight);
    const float cropWidth = frame.source.right - frame.source.left;
    const float cropHeight = frame.source.bottom - frame.source.top;
    const float scale = std::min(width / cropWidth, contentHeight / cropHeight);
    const float destinationWidth = cropWidth * scale;
    const float destinationHeight = cropHeight * scale;
    frame.destination = MakeRect((width - destinationWidth) * 0.5f,
                                 topBar + (contentHeight - destinationHeight) * 0.5f,
                                 (width + destinationWidth) * 0.5f,
                                 topBar + (contentHeight + destinationHeight) * 0.5f);
    // 裁剪预览的画面之外露出浏览态深空背景，过渡底色与之同色才能无缝收束。
    frame.backdropAlpha = 1.0f;
    frame.backdropColor = kDarkCanvasColor;
    return frame;
}

VideoCanvasFrame ComputeVideoEditFrame(float width, float height, float topBar,
                                       float bottomInset, int displayWidth,
                                       int displayHeight) {
    VideoCanvasFrame frame;
    const float contentHeight = std::max(0.0f, height - topBar);
    if (width <= 0.0f || contentHeight <= 0.0f || displayWidth <= 0 || displayHeight <= 0) {
        return frame;
    }
    const D2D1_RECT_F contentSource =
        ComputeVideoContentRect(width, contentHeight, 0.0f, 0.0f, displayWidth, displayHeight);
    const D2D1_RECT_F editRect =
        ComputeVideoContentRect(width, height, topBar, bottomInset, displayWidth, displayHeight);
    if (contentSource.right <= contentSource.left || contentSource.bottom <= contentSource.top ||
        editRect.right <= editRect.left || editRect.bottom <= editRect.top) {
        return frame;
    }
    frame.destination = editRect;
    frame.source = contentSource;
    frame.contentSource = contentSource;
    frame.backdropAlpha = 0.0f;
    frame.backdropColor = 0x000000;
    return frame;
}

VideoCanvasFrame LerpVideoCanvasFrame(const VideoCanvasFrame& from, const VideoCanvasFrame& to,
                                      float progress) {
    const float t = std::clamp(progress, 0.0f, 1.0f);
    VideoCanvasFrame frame;
    frame.destination = LerpRect(from.destination, to.destination, t);
    frame.source = LerpRect(from.source, to.source, t);
    frame.contentSource = LerpRect(from.contentSource, to.contentSource, t);
    frame.backdropAlpha = from.backdropAlpha + (to.backdropAlpha - from.backdropAlpha) * t;
    frame.backdropColor = LerpColor(from.backdropColor, to.backdropColor, t);
    return frame;
}

D2D1_RECT_F MapVideoCropFrame(const VideoCropRect& crop, const VideoCanvasFrame& frame) {
    const float fullWidth = frame.contentSource.right - frame.contentSource.left;
    const float fullHeight = frame.contentSource.bottom - frame.contentSource.top;
    const float sourceWidth = frame.source.right - frame.source.left;
    const float sourceHeight = frame.source.bottom - frame.source.top;
    const float destinationWidth = frame.destination.right - frame.destination.left;
    const float destinationHeight = frame.destination.bottom - frame.destination.top;
    if (fullWidth <= 1e-4f || fullHeight <= 1e-4f || sourceWidth <= 1e-4f ||
        sourceHeight <= 1e-4f || destinationWidth <= 0.0f || destinationHeight <= 0.0f) {
        return D2D1::RectF();
    }
    // 源矩形在整幅中的归一化区间；画面只显示该区间，裁剪框按同一线性映射落在画面上。
    const float sourceLeft = (frame.source.left - frame.contentSource.left) / fullWidth;
    const float sourceRight = (frame.source.right - frame.contentSource.left) / fullWidth;
    const float sourceTop = (frame.source.top - frame.contentSource.top) / fullHeight;
    const float sourceBottom = (frame.source.bottom - frame.contentSource.top) / fullHeight;
    const float spanX = sourceRight - sourceLeft;
    const float spanY = sourceBottom - sourceTop;
    const float fx0 = spanX > 1e-4f ? (crop.left - sourceLeft) / spanX : 0.0f;
    const float fx1 = spanX > 1e-4f ? (crop.right - sourceLeft) / spanX : 1.0f;
    const float fy0 = spanY > 1e-4f ? (crop.top - sourceTop) / spanY : 0.0f;
    const float fy1 = spanY > 1e-4f ? (crop.bottom - sourceTop) / spanY : 1.0f;
    const float left =
        frame.destination.left + std::clamp(fx0, 0.0f, 1.0f) * destinationWidth;
    const float right =
        frame.destination.left + std::clamp(fx1, 0.0f, 1.0f) * destinationWidth;
    const float top = frame.destination.top + std::clamp(fy0, 0.0f, 1.0f) * destinationHeight;
    const float bottom =
        frame.destination.top + std::clamp(fy1, 0.0f, 1.0f) * destinationHeight;
    return MakeRect(left, top, std::max(left, right), std::max(top, bottom));
}

}  // namespace mediapeek
