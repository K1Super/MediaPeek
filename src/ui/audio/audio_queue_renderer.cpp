#include "ui/audio/audio_queue_renderer.h"

#include <algorithm>
#include <cmath>

#include "domain/audio/audio_format.h"
#include "presentation/design/components/ui_components.h"
#include "presentation/design/edit_icons.h"
#include "presentation/design/ui_theme.h"

namespace mediapeek {

void AudioQueueRenderer::Reset() {
    rows_.clear();
}

void AudioQueueRenderer::RebuildRow(RowCache& cache, const AudioQueueDrawResources& resources,
                                    size_t row, size_t trackIndex, bool current,
                                    const AudioTrackInfo& track, float indexWidth,
                                    float titleWidth, float artistWidth, float durationWidth,
                                    float textHeight) {
    cache.valid = true;
    cache.current = current;
    cache.rowIndex = row;
    cache.trackIndex = trackIndex;
    cache.sourceTitle = track.tags.title;
    cache.sourceFileName = track.fileName;
    cache.sourceArtist = track.tags.artist;
    cache.durationSeconds = track.durationSeconds;
    cache.indexWidth = indexWidth;
    cache.titleWidth = titleWidth;
    cache.artistWidth = artistWidth;
    cache.durationWidth = durationWidth;
    cache.textHeight = textHeight;

    IDWriteFactory* factory = resources.dwriteFactory;
    IDWriteTextFormat* smallFormat = resources.smallFormat;
    const DWRITE_TEXT_ALIGNMENT previousAlignment = smallFormat->GetTextAlignment();
    const std::wstring indexText = std::to_wstring(row + 1);
    smallFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    cache.indexLayout.Reset();
    factory->CreateTextLayout(indexText.c_str(), static_cast<UINT32>(indexText.size()),
                              smallFormat, indexWidth, textHeight, &cache.indexLayout);

    const std::wstring titleText = AudioDisplayTitle(track);
    cache.titleLayout.Reset();
    factory->CreateTextLayout(titleText.c_str(), static_cast<UINT32>(titleText.size()),
                              current ? resources.titleBoldFormat : resources.titleFormat,
                              titleWidth, textHeight, &cache.titleLayout);

    cache.artistLayout.Reset();
    if (!track.tags.artist.empty() && artistWidth > 1.0f) {
        smallFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        factory->CreateTextLayout(track.tags.artist.c_str(),
                                  static_cast<UINT32>(track.tags.artist.size()), smallFormat,
                                  artistWidth, textHeight, &cache.artistLayout);
    }

    const std::wstring durationText =
        track.durationSeconds > 0.0 ? AudioDurationText(track.durationSeconds) : L"--:--";
    smallFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    cache.durationLayout.Reset();
    factory->CreateTextLayout(durationText.c_str(), static_cast<UINT32>(durationText.size()),
                              smallFormat, durationWidth, textHeight, &cache.durationLayout);
    smallFormat->SetTextAlignment(previousAlignment);
}

void AudioQueueRenderer::Draw(const AudioQueueDrawResources& resources, const AudioQueue& queue,
                              size_t selected, int hoverRow, int pressedRow,
                              float scrollPixels, float progress, float width, float height) {
    ID2D1DeviceContext* context = resources.context;
    if (context == nullptr || resources.dwriteFactory == nullptr ||
        resources.titleFormat == nullptr || resources.titleBoldFormat == nullptr ||
        resources.smallFormat == nullptr || resources.inkBrush == nullptr ||
        resources.mutedBrush == nullptr || resources.hoverBrush == nullptr ||
        resources.pressedBrush == nullptr) {
        return;
    }
    const float scale = std::max(1.0f, resources.scale);
    const AudioQueuePanelLayout panel = ComputeAudioQueuePanelLayout(width, height, scale);
    if (!panel.visible) {
        return;
    }
    const float eased = EaseAudioQueueMotion(progress);
    const float offsetX = ComputeAudioQueuePanelOffsetX(progress, scale);
    const D2D1_RECT_F panelRect =
        D2D1::RectF(panel.panel.left + offsetX, panel.panel.top, panel.panel.right + offsetX,
                    panel.panel.bottom);
    const D2D1_RECT_F listRect =
        D2D1::RectF(panel.list.left + offsetX, panel.list.top, panel.list.right + offsetX,
                    panel.list.bottom);
    ui::DrawGlassPanel(context, panelRect, kPanelRadiusDip * scale, scale, eased,
                       resources.glassFillBrush, resources.glassBorderBrush);

    const std::vector<size_t>& order = queue.playback_order();
    const size_t rowCount = order.size();
    if (rowCount == 0 || panel.rowHeight <= 0.0f) {
        rows_.clear();
        return;
    }
    // 槽位数为可见行数加缓冲，保证同屏连续行号取模后互不冲突，滚动时仅重建新进入的行。
    const size_t slotCount = panel.visibleRows + 2;
    if (rows_.size() != slotCount) {
        rows_.assign(slotCount, RowCache{});
    }

    // 绘制侧同步夹取滚动偏移，避免列表缩短或视口变化瞬间露出空白。
    const float contentHeight = static_cast<float>(rowCount) * panel.rowHeight;
    const float listHeight = listRect.bottom - listRect.top;
    const float maxScroll = std::max(0.0f, contentHeight - listHeight);
    const float scroll = std::clamp(scrollPixels, 0.0f, maxScroll);
    const size_t firstRow =
        std::min(rowCount - 1, static_cast<size_t>(scroll / panel.rowHeight));
    // 列宽只由面板基准宽度决定，不参与滑入偏移运算，避免浮点抖动导致行文本缓存失效。
    const float listWidth = panel.list.right - panel.list.left;
    const AudioQueueRowColumns columns =
        ComputeAudioQueueRowColumns(listWidth, panel.rowHeight, scale);
    if (columns.textHeight <= 0.0f) {
        return;
    }
    const float indexLeft = listRect.left + columns.indexOffset;
    const float titleLeft = listRect.left + columns.titleOffset;
    const float artistLeft = listRect.left + columns.artistOffset;
    const float durationLeft = listRect.left + columns.durationOffset;
    const float indexWidth = columns.indexWidth;
    const float titleWidth = columns.titleWidth;
    const float artistWidth = columns.artistWidth;
    const float durationWidth = columns.durationWidth;
    const float textHeight = columns.textHeight;

    context->PushAxisAlignedClip(listRect, D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t row = firstRow; row < rowCount; ++row) {
        const float rowTop =
            listRect.top - scroll + static_cast<float>(row) * panel.rowHeight;
        if (rowTop >= listRect.bottom) {
            break;
        }
        const float rowBottom = rowTop + panel.rowHeight;
        if (rowBottom <= listRect.top) {
            continue;
        }
        const D2D1_RECT_F rowRect =
            D2D1::RectF(listRect.left, rowTop, listRect.right, rowBottom);
        const bool isSelected = row == selected;
        const bool isHovered = hoverRow >= 0 && static_cast<size_t>(hoverRow) == row;
        const bool isPressed = pressedRow >= 0 && static_cast<size_t>(pressedRow) == row;
        if (isSelected || isHovered || isPressed) {
            const D2D1_RECT_F fillRect =
                D2D1::RectF(rowRect.left + 4.0f * scale, rowRect.top + 2.0f * scale,
                            rowRect.right - 4.0f * scale, rowRect.bottom - 2.0f * scale);
            edit_icons::DrawHoverFill(
                context, fillRect, scale,
                (isPressed || isSelected) ? resources.pressedBrush : resources.hoverBrush,
                true);
        }
        const size_t trackIndex = order[row];
        const AudioTrackInfo* track = queue.track_at(trackIndex);
        if (track == nullptr) {
            continue;
        }
        const bool current = trackIndex == queue.current_index();
        RowCache& cache = rows_[row % rows_.size()];
        const bool hit =
            cache.valid && cache.rowIndex == row && cache.trackIndex == trackIndex &&
            cache.current == current && cache.indexWidth == indexWidth &&
            cache.titleWidth == titleWidth && cache.artistWidth == artistWidth &&
            cache.durationWidth == durationWidth && cache.textHeight == textHeight &&
            cache.durationSeconds == track->durationSeconds &&
            cache.sourceTitle == track->tags.title &&
            cache.sourceFileName == track->fileName &&
            cache.sourceArtist == track->tags.artist;
        if (!hit) {
            RebuildRow(cache, resources, row, trackIndex, current, *track, indexWidth,
                       titleWidth, artistWidth, durationWidth, textHeight);
        }
        const float textTop = rowTop + 11.0f * scale;
        if (cache.indexLayout) {
            context->DrawTextLayout(D2D1::Point2F(indexLeft, textTop), cache.indexLayout.Get(),
                                    current ? resources.inkBrush : resources.mutedBrush,
                                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        if (cache.titleLayout) {
            context->DrawTextLayout(D2D1::Point2F(titleLeft, textTop),
                                    cache.titleLayout.Get(), resources.inkBrush,
                                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        if (cache.artistLayout && artistWidth > 1.0f) {
            context->DrawTextLayout(D2D1::Point2F(artistLeft, textTop),
                                    cache.artistLayout.Get(), resources.mutedBrush,
                                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        if (cache.durationLayout) {
            context->DrawTextLayout(D2D1::Point2F(durationLeft, textTop),
                                    cache.durationLayout.Get(), resources.mutedBrush,
                                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }
    context->PopAxisAlignedClip();
}

}  // namespace mediapeek
