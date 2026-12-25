#include "presentation/design/audio_layout.h"

#include <algorithm>
#include <cmath>

#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

bool Contains(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

D2D1_RECT_F Row(float left, float top, float width, float height) {
    return D2D1::RectF(left, top, left + std::max(0.0f, width), top + std::max(0.0f, height));
}

}  // namespace

AudioLayout ComputeAudioLayout(float width, float height, float topBar, float dpiScale,
                               float margin, bool hasTrack, bool volumePopup,
                               bool hasArtist, bool hasAlbum, bool hasFormat,
                               bool errorState, bool showNextTrack,
                               bool showDefaultPlayerPrompt, bool showEmptyError) {
    AudioLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    layout.scale = scale;
    layout.hasTrack = hasTrack;
    if (width <= 1.0f || height <= 1.0f) {
        return layout;
    }
    const float left = margin;
    const float top = std::min(topBar, height);
    const float right = std::max(left + 1.0f, width - margin);
    const float bottom = std::max(top + 1.0f, height - margin);
    layout.content = D2D1::RectF(left, top, right, bottom);
    const float contentWidth = right - left;
    const float contentHeight = bottom - top;
    layout.narrow = contentWidth < 760.0f * scale || contentHeight < 520.0f * scale;
    layout.visible = true;

    if (!hasTrack) {
        const float centerX = (left + right) * 0.5f;
        const float centerY = (top + bottom) * 0.5f;
        const float titleHeight = 30.0f * scale;
        layout.emptyTitle =
            D2D1::RectF(centerX - contentWidth * 0.5f, centerY - titleHeight * 1.6f,
                        centerX + contentWidth * 0.5f, centerY - titleHeight * 0.6f);
        layout.emptySubtitle =
            D2D1::RectF(centerX - contentWidth * 0.5f, centerY - 4.0f * scale,
                        centerX + contentWidth * 0.5f, centerY + 20.0f * scale);
        const float actionWidth = 86.0f * scale;
        float actionTop = centerY + 30.0f * scale;
        if (showEmptyError) {
            layout.emptyError =
                D2D1::RectF(centerX - contentWidth * 0.5f,
                            layout.emptySubtitle.bottom + 4.0f * scale,
                            centerX + contentWidth * 0.5f,
                            layout.emptySubtitle.bottom + 26.0f * scale);
            actionTop = layout.emptyError.bottom + 8.0f * scale;
        }
        layout.emptyAction =
            D2D1::RectF(centerX - actionWidth * 0.5f, actionTop,
                        centerX + actionWidth * 0.5f, actionTop + 24.0f * scale);
        if (showDefaultPlayerPrompt) {
            const float lineWidth = std::min(320.0f * scale, contentWidth);
            layout.defaultPlayerLine =
                D2D1::RectF(centerX - lineWidth * 0.5f,
                            layout.emptyAction.bottom + 24.0f * scale,
                            centerX + lineWidth * 0.5f,
                            layout.emptyAction.bottom + 44.0f * scale);
        }
        return layout;
    }

    if (!layout.narrow) {
        const float coverSize = std::clamp(
            std::min(contentHeight - 48.0f * scale, contentWidth * 0.44f), 200.0f * scale,
            460.0f * scale);
        // 左侧封面位始终存在：无嵌入封面时由渲染端绘制内置默认封面。
        layout.coverSize =
            std::min(coverSize, std::max(1.0f, std::min(contentWidth, contentHeight)));
        const float gap = 44.0f * scale;
        const float textWidth =
            std::min(420.0f * scale,
                     std::max(120.0f * scale, contentWidth - layout.coverSize - gap));
        const float groupWidth = layout.coverSize + gap + textWidth;
        const float groupLeft = left + std::max(0.0f, (contentWidth - groupWidth) * 0.5f);
        const float coverTop = top + (contentHeight - layout.coverSize) * 0.5f;
        layout.cover = D2D1::RectF(groupLeft, coverTop, groupLeft + layout.coverSize,
                                   coverTop + layout.coverSize);
        const float columnLeft = layout.cover.right + gap;
        const float columnWidth = textWidth;

        const float titleHeight = 80.0f * scale;
        const float controlsHeight = kAudioControlBarHeightDip * scale;
        float cursor = 0.0f;
        if (errorState) {
            const float reasonHeight = 22.0f * scale;
            const float actionHeight = 24.0f * scale;
            const float promptHeight = showDefaultPlayerPrompt ? 30.0f * scale : 0.0f;
            const float stackHeight = titleHeight + 8.0f * scale + reasonHeight +
                                      8.0f * scale + actionHeight + 16.0f * scale +
                                      controlsHeight + promptHeight;
            cursor = coverTop + std::max(0.0f, (layout.coverSize - stackHeight) * 0.5f);
            if (cursor + stackHeight > bottom) {
                cursor = std::max(top, bottom - stackHeight);
            }
            layout.title = Row(columnLeft, cursor, columnWidth, titleHeight);
            cursor += titleHeight + 8.0f * scale;
            layout.errorReason = Row(columnLeft, cursor, columnWidth, reasonHeight);
            cursor += reasonHeight + 8.0f * scale;
            layout.retry = Row(columnLeft, cursor, 72.0f * scale, actionHeight);
            if (showNextTrack) {
                layout.nextTrack = Row(columnLeft + 80.0f * scale, cursor,
                                       80.0f * scale, actionHeight);
            }
            cursor += actionHeight + 16.0f * scale;
        } else {
            const float artistHeight = hasArtist ? 28.0f * scale : 0.0f;
            const float albumHeight = hasAlbum ? 22.0f * scale : 0.0f;
            const float formatHeight = hasFormat ? 20.0f * scale : 0.0f;
            const float progressHeight = 20.0f * scale;
            const float timeHeight = 18.0f * scale;
            const float promptHeight = showDefaultPlayerPrompt ? 30.0f * scale : 0.0f;
            const float stackHeight = titleHeight + 8.0f * scale + artistHeight + albumHeight +
                                      formatHeight + 12.0f * scale + progressHeight + timeHeight +
                                      10.0f * scale + controlsHeight + promptHeight;
            cursor = coverTop + std::max(0.0f, (layout.coverSize - stackHeight) * 0.5f);
            if (cursor + stackHeight > bottom) {
                cursor = std::max(top, bottom - stackHeight);
            }
            layout.title = Row(columnLeft, cursor, columnWidth, titleHeight);
            cursor += titleHeight + 8.0f * scale;
            if (hasArtist) {
                layout.artist = Row(columnLeft, cursor, columnWidth, artistHeight);
                cursor += artistHeight;
            }
            if (hasAlbum) {
                layout.album = Row(columnLeft, cursor, columnWidth, albumHeight);
                cursor += albumHeight;
            }
            if (hasFormat) {
                layout.format = Row(columnLeft, cursor, columnWidth, formatHeight);
                cursor += formatHeight;
            }
            cursor += 12.0f * scale;
            layout.progressTrack = Row(columnLeft, cursor, columnWidth, progressHeight);
            const float lineY = cursor + progressHeight * 0.5f;
            layout.progressLine =
                D2D1::RectF(columnLeft, lineY - 1.0f * scale, columnLeft + columnWidth,
                            lineY + 1.0f * scale);
            cursor += progressHeight;
            layout.positionText = Row(columnLeft, cursor, columnWidth * 0.5f, timeHeight);
            layout.durationText =
                Row(columnLeft + columnWidth * 0.5f, cursor, columnWidth * 0.5f, timeHeight);
            cursor += timeHeight + 10.0f * scale;
        }
        layout = [&] {
            AudioLayout result = layout;
            const float playSize = kAudioPlayButtonDip * scale;
            const float sideSize = kAudioSideButtonDip * scale;
            const float mainGap = 12.0f * scale;
            const float groupGap = 24.0f * scale;
            const float sideGap = 6.0f * scale;
            const float dividerWidth = 1.0f * scale;
            const float barPadding = kAudioControlBarPaddingDip * scale;
            const float controlsTotal = sideSize * 5.0f + playSize + mainGap * 2.0f +
                                        groupGap * 2.0f + dividerWidth + sideGap * 2.0f;
            const float barWidth = std::min(columnWidth, controlsTotal + barPadding * 2.0f);
            const float barLeft = columnLeft + std::max(0.0f, (columnWidth - barWidth) * 0.5f);
            result.controlBar =
                D2D1::RectF(barLeft, cursor, barLeft + barWidth, cursor + controlsHeight);
            float controlsLeft = barLeft + barPadding;
            const float centerY = cursor + controlsHeight * 0.5f;
            result.previous = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                          controlsLeft + sideSize,
                                          centerY + sideSize * 0.5f);
            controlsLeft += sideSize + mainGap;
            result.play = D2D1::RectF(controlsLeft, centerY - playSize * 0.5f,
                                      controlsLeft + playSize, centerY + playSize * 0.5f);
            controlsLeft += playSize + mainGap;
            result.next = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                      controlsLeft + sideSize, centerY + sideSize * 0.5f);
            controlsLeft += sideSize + groupGap + dividerWidth + groupGap;
            result.playMode = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                          controlsLeft + sideSize,
                                          centerY + sideSize * 0.5f);
            controlsLeft += sideSize + sideGap;
            result.queue = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                       controlsLeft + sideSize, centerY + sideSize * 0.5f);
            controlsLeft += sideSize + sideGap;
            result.volume = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                        controlsLeft + sideSize, centerY + sideSize * 0.5f);
            if (showDefaultPlayerPrompt) {
                result.defaultPlayerLine =
                    Row(columnLeft, cursor + controlsHeight + 16.0f * scale, columnWidth,
                        20.0f * scale);
            }
            return result;
        }();
    } else {
        const float coverSize = std::clamp(
            std::min(contentWidth - 64.0f * scale, contentHeight * 0.42f), 160.0f * scale,
            320.0f * scale);
        layout.coverSize =
            std::min(coverSize, std::max(1.0f, std::min(contentWidth, contentHeight)));
        const float coverLeft = left + (contentWidth - layout.coverSize) * 0.5f;
        const float coverTop = top + 8.0f * scale;
        layout.cover = D2D1::RectF(coverLeft, coverTop, coverLeft + layout.coverSize,
                                   coverTop + layout.coverSize);
        const float columnWidth =
            std::min(420.0f * scale, std::max(120.0f * scale, contentWidth - 64.0f * scale));
        const float columnLeft = left + (contentWidth - columnWidth) * 0.5f;
        float cursor = layout.cover.bottom + 24.0f * scale;
        const float titleHeight = 32.0f * scale;
        const float playSize = 40.0f * scale;
        if (errorState) {
            const float reasonHeight = 20.0f * scale;
            const float actionHeight = 20.0f * scale;
            layout.title = Row(columnLeft, cursor, columnWidth, titleHeight);
            cursor += titleHeight + 6.0f * scale;
            layout.errorReason = Row(columnLeft, cursor, columnWidth, reasonHeight);
            cursor += reasonHeight + 8.0f * scale;
            layout.retry = Row(columnLeft, cursor, 64.0f * scale, actionHeight);
            if (showNextTrack) {
                layout.nextTrack = Row(columnLeft + 72.0f * scale, cursor,
                                       72.0f * scale, actionHeight);
            }
            cursor += actionHeight + 10.0f * scale;
        } else {
            layout.title = Row(columnLeft, cursor, columnWidth, titleHeight);
            cursor += titleHeight;
            if (hasArtist) {
                layout.artist = Row(columnLeft, cursor, columnWidth, 22.0f * scale);
                cursor += 22.0f * scale;
            }
            if (hasAlbum) {
                layout.album = Row(columnLeft, cursor, columnWidth, 18.0f * scale);
                cursor += 18.0f * scale;
            }
            if (hasFormat) {
                layout.format = Row(columnLeft, cursor, columnWidth, 16.0f * scale);
                cursor += 16.0f * scale;
            }
            layout.progressTrack = Row(columnLeft, cursor, columnWidth, 20.0f * scale);
            const float lineY = cursor + 10.0f * scale;
            layout.progressLine =
                D2D1::RectF(columnLeft, lineY - 1.0f * scale, columnLeft + columnWidth,
                            lineY + 1.0f * scale);
            cursor += 20.0f * scale;
            layout.positionText = Row(columnLeft, cursor, columnWidth * 0.5f, 16.0f * scale);
            layout.durationText =
                Row(columnLeft + columnWidth * 0.5f, cursor, columnWidth * 0.5f, 16.0f * scale);
            cursor += 16.0f * scale + 10.0f * scale;
        }
        const float sideSize = kAudioSideButtonDip * scale;
        const float mainGap = 10.0f * scale;
        const float groupGap = 18.0f * scale;
        const float sideGap = 6.0f * scale;
        const float dividerWidth = 1.0f * scale;
        const float barPadding = kAudioControlBarPaddingDip * scale;
        const float controlsTotal = sideSize * 5.0f + playSize + mainGap * 2.0f +
                                    groupGap * 2.0f + dividerWidth + sideGap * 2.0f;
        const float barWidth = std::min(columnWidth, controlsTotal + barPadding * 2.0f);
        const float barLeft = columnLeft + std::max(0.0f, (columnWidth - barWidth) * 0.5f);
        const float barHeight = kAudioControlBarHeightDip * scale;
        layout.controlBar = D2D1::RectF(barLeft, cursor, barLeft + barWidth, cursor + barHeight);
        float controlsLeft = barLeft + barPadding;
        const float centerY = cursor + barHeight * 0.5f;
        layout.previous = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                      controlsLeft + sideSize, centerY + sideSize * 0.5f);
        controlsLeft += sideSize + mainGap;
        layout.play = D2D1::RectF(controlsLeft, centerY - playSize * 0.5f,
                                  controlsLeft + playSize, centerY + playSize * 0.5f);
        controlsLeft += playSize + mainGap;
        layout.next = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                  controlsLeft + sideSize, centerY + sideSize * 0.5f);
        controlsLeft += sideSize + groupGap + dividerWidth + groupGap;
        layout.playMode = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                      controlsLeft + sideSize, centerY + sideSize * 0.5f);
        controlsLeft += sideSize + sideGap;
        layout.queue = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                   controlsLeft + sideSize, centerY + sideSize * 0.5f);
        controlsLeft += sideSize + sideGap;
        layout.volume = D2D1::RectF(controlsLeft, centerY - sideSize * 0.5f,
                                    controlsLeft + sideSize, centerY + sideSize * 0.5f);
        if (showDefaultPlayerPrompt) {
            const float lineWidth = std::min(320.0f * scale, columnWidth);
            const float lineLeft = columnLeft + (columnWidth - lineWidth) * 0.5f;
            const float lineTop = cursor + barHeight + 16.0f * scale;
            layout.defaultPlayerLine =
                D2D1::RectF(lineLeft, lineTop, lineLeft + lineWidth, lineTop + 20.0f * scale);
        }
    }

    if (volumePopup) {
        const float popupHeight = kVolumePopupHeightDip * scale;
        const float centerX = (layout.volume.left + layout.volume.right) * 0.5f;
        float popupBottom = layout.volume.top - kVolumePopupGapDip * scale;
        float popupTop = popupBottom - popupHeight;
        if (popupTop < top) {
            popupTop = top;
            popupBottom = popupTop + popupHeight;
        }
        layout.volumePopup =
            D2D1::RectF(centerX - kVolumePopupWidthDip * 0.5f * scale, popupTop,
                        centerX + kVolumePopupWidthDip * 0.5f * scale, popupBottom);
        layout.volumeTrack =
            D2D1::RectF(centerX - kVolumeTrackWidthDip * 0.5f * scale,
                        popupTop + kVolumePopupInsetDip * scale,
                        centerX + kVolumeTrackWidthDip * 0.5f * scale,
                        popupBottom - kVolumePopupInsetDip * scale);
    }
    return layout;
}

AudioHit HitTestAudioLayout(const AudioLayout& layout, float x, float y, bool volumePopup) {
    if (!layout.visible) {
        return AudioHit::None;
    }
    if (volumePopup && Contains(layout.volumePopup, x, y)) {
        return AudioHit::VolumeSlider;
    }
    if (Contains(layout.play, x, y)) {
        return AudioHit::PlayPause;
    }
    if (Contains(layout.previous, x, y)) {
        return AudioHit::Previous;
    }
    if (Contains(layout.next, x, y)) {
        return AudioHit::Next;
    }
    if (Contains(layout.playMode, x, y)) {
        return AudioHit::PlayMode;
    }
    if (Contains(layout.queue, x, y)) {
        return AudioHit::Queue;
    }
    if (Contains(layout.volume, x, y)) {
        return AudioHit::Volume;
    }
    if (layout.hasTrack && Contains(layout.progressTrack, x, y)) {
        return AudioHit::SeekBar;
    }
    if (!layout.hasTrack && Contains(layout.emptyAction, x, y)) {
        return AudioHit::EmptyOpenFolder;
    }
    if (layout.hasTrack && Contains(layout.retry, x, y)) {
        return AudioHit::Retry;
    }
    if (layout.hasTrack && Contains(layout.nextTrack, x, y)) {
        return AudioHit::NextTrack;
    }
    if (layout.defaultPlayerLine.right > layout.defaultPlayerLine.left &&
        Contains(layout.defaultPlayerLine, x, y)) {
        return AudioHit::DefaultPlayerLink;
    }
    if (Contains(layout.content, x, y)) {
        return AudioHit::Content;
    }
    return AudioHit::None;
}

float ComputeAudioSeekRatio(const AudioLayout& layout, float x) {
    const float width = layout.progressTrack.right - layout.progressTrack.left;
    if (width <= 0.0f) {
        return 0.0f;
    }
    return std::clamp((x - layout.progressTrack.left) / width, 0.0f, 1.0f);
}

float ComputeAudioVolumeRatio(const AudioLayout& layout, float y) {
    const float height = layout.volumeTrack.bottom - layout.volumeTrack.top;
    if (height <= 0.0f) {
        return 0.0f;
    }
    return std::clamp((layout.volumeTrack.bottom - y) / height, 0.0f, 1.0f);
}

AudioQueuePanelLayout ComputeAudioQueuePanelLayout(float width, float height,
                                                   float dpiScale) {
    AudioQueuePanelLayout layout;
    const float scale = std::max(1.0f, dpiScale);
    layout.scale = scale;
    if (width <= 1.0f || height <= 1.0f) {
        return layout;
    }
    const float leftMargin = kQueueLeftDip * scale;
    const float top = kQueueTopDip * scale;
    const float left = leftMargin;
    const float right = std::min(width - leftMargin, left + kQueueWidthDip * scale);
    const float bottom = height - kQueueBottomDip * scale;
    if (right <= left || bottom <= top) {
        return layout;
    }
    layout.panel = D2D1::RectF(left, top, right, bottom);
    const float verticalPadding = 8.0f * scale;
    layout.list = D2D1::RectF(left + 4.0f * scale, top + verticalPadding,
                              right - 4.0f * scale, bottom - verticalPadding);
    layout.rowHeight = kQueueRowHeightDip * scale;
    const float listHeight = layout.list.bottom - layout.list.top;
    if (layout.rowHeight <= 0.0f || listHeight <= 0.0f) {
        return layout;
    }
    layout.visibleRows = static_cast<size_t>(listHeight / layout.rowHeight);
    if (layout.visibleRows == 0) {
        layout.visibleRows = 1;
    }
    layout.visible = true;
    return layout;
}

float ComputeAudioQueuePanelOffsetX(float progress, float dpiScale) {
    const float scale = std::max(1.0f, dpiScale);
    return -(1.0f - EaseAudioQueueMotion(progress)) * kAudioQueuePanelSlideDip * scale;
}

AudioQueueRowColumns ComputeAudioQueueRowColumns(float listWidth, float rowHeight,
                                                 float dpiScale) {
    AudioQueueRowColumns columns;
    const float scale = std::max(1.0f, dpiScale);
    const float width = std::max(0.0f, listWidth);
    columns.indexOffset = 14.0f * scale;
    columns.indexWidth = 22.0f * scale;
    columns.durationWidth = 48.0f * scale;
    columns.durationOffset = width - 12.0f * scale - columns.durationWidth;
    const float remaining = std::max(
        0.0f, columns.durationOffset - (columns.indexOffset + columns.indexWidth + 8.0f * scale));
    columns.artistWidth = std::min(96.0f * scale, remaining * 0.35f);
    columns.artistOffset = columns.durationOffset - 6.0f * scale - columns.artistWidth;
    columns.titleOffset = columns.indexOffset + columns.indexWidth + 8.0f * scale;
    const float titleRight = std::max(columns.titleOffset, columns.artistOffset - 6.0f * scale);
    columns.titleWidth = titleRight - columns.titleOffset;
    columns.textHeight = rowHeight - 15.0f * scale;
    return columns;
}

int HitTestAudioQueueRow(const AudioQueuePanelLayout& layout, float x, float y,
                         float scrollPixels, size_t rowCount) {
    if (!layout.visible || rowCount == 0 || !Contains(layout.list, x, y)) {
        return -1;
    }
    const float contentY = y - layout.list.top + std::max(0.0f, scrollPixels);
    if (contentY < 0.0f || layout.rowHeight <= 0.0f) {
        return -1;
    }
    const size_t row = static_cast<size_t>(contentY / layout.rowHeight);
    if (row >= rowCount) {
        return -1;
    }
    return static_cast<int>(row);
}

float ClampAudioQueueScroll(float scrollPixels, const AudioQueuePanelLayout& layout,
                            size_t rowCount) {
    if (!layout.visible || layout.rowHeight <= 0.0f) {
        return 0.0f;
    }
    const float contentHeight = static_cast<float>(rowCount) * layout.rowHeight;
    const float viewportHeight = layout.list.bottom - layout.list.top;
    const float maxScroll = std::max(0.0f, contentHeight - viewportHeight);
    return std::clamp(scrollPixels, 0.0f, maxScroll);
}

}  // namespace mediapeek
