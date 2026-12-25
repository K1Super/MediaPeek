#include <windows.h>

#include <cmath>
#include <cstdio>

#include "presentation/design/audio_layout.h"
#include "presentation/design/ui_theme.h"
#include "presentation/design/video_layout.h"

namespace {

using mediapeek::AudioHit;
using mediapeek::AudioLayout;
using mediapeek::AudioQueuePanelLayout;
using mediapeek::AudioQueueRowColumns;
using mediapeek::ClampAudioQueueScroll;
using mediapeek::ComputeAudioLayout;
using mediapeek::ComputeAudioQueuePanelLayout;
using mediapeek::ComputeAudioQueuePanelOffsetX;
using mediapeek::ComputeAudioQueueRowColumns;
using mediapeek::kAudioQueueWheelStepDip;
using mediapeek::ComputeAudioSeekRatio;
using mediapeek::ComputeAudioVolumeRatio;
using mediapeek::HitTestAudioLayout;
using mediapeek::HitTestAudioQueueRow;

int failures = 0;

void Check(bool condition, const char* name) {
    if (!condition) {
        std::printf("FAIL: %s\n", name);
        ++failures;
    }
}

bool Near(float actual, float expected, float epsilon) {
    return std::abs(actual - expected) <= epsilon;
}

float CenterX(const D2D1_RECT_F& rect) { return (rect.left + rect.right) * 0.5f; }
float CenterY(const D2D1_RECT_F& rect) { return (rect.top + rect.bottom) * 0.5f; }

}  // namespace

int RunAudioLayoutTests() {
    const AudioLayout wide =
        ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                           true);
    Check(wide.visible && !wide.narrow, "audio layout wide");
    Check(Near(wide.coverSize, 460.0f, 0.01f), "audio layout cover size wide");
    Check(wide.cover.right <= wide.content.right && wide.cover.bottom <= wide.content.bottom,
          "audio layout cover inside content");
    Check(Near(wide.title.left, wide.cover.right + 44.0f, 0.01f),
          "audio layout text column gap");
    Check(wide.title.bottom > wide.title.top && wide.play.right > wide.play.left,
          "audio layout title and play rects");
    Check(wide.play.left >= wide.content.left && wide.volume.right <= wide.content.right,
          "audio layout controls inside content");
    Check(HitTestAudioLayout(wide, CenterX(wide.play), CenterY(wide.play), false) ==
              AudioHit::PlayPause,
          "audio layout play hit");
    Check(HitTestAudioLayout(wide, CenterX(wide.previous), CenterY(wide.previous), false) ==
              AudioHit::Previous,
          "audio layout previous hit");
    Check(HitTestAudioLayout(wide, CenterX(wide.next), CenterY(wide.next), false) ==
              AudioHit::Next,
          "audio layout next hit");
    Check(HitTestAudioLayout(wide, CenterX(wide.playMode), CenterY(wide.playMode), false) ==
              AudioHit::PlayMode,
          "audio layout play mode hit");
    Check(wide.playMode.left >= wide.next.right && wide.playMode.right <= wide.queue.left,
          "audio layout play mode before queue");
    Check(HitTestAudioLayout(wide, CenterX(wide.volume), CenterY(wide.volume), false) ==
              AudioHit::Volume,
          "audio layout volume hit");
    Check(HitTestAudioLayout(wide, CenterX(wide.progressTrack),
                             CenterY(wide.progressTrack), false) == AudioHit::SeekBar,
          "audio layout seek hit");
    Check(HitTestAudioLayout(wide, 30.0f, 400.0f, false) == AudioHit::Content,
          "audio layout content hit");
    Check(HitTestAudioLayout(wide, 1100.0f, 400.0f, false) == AudioHit::None,
          "audio layout outside hit");

    const float left = wide.progressTrack.left;
    const float right = wide.progressTrack.right;
    Check(Near(ComputeAudioSeekRatio(wide, left), 0.0f, 0.0001f),
          "audio seek ratio left");
    Check(Near(ComputeAudioSeekRatio(wide, (left + right) * 0.5f), 0.5f, 0.001f),
          "audio seek ratio middle");
    Check(Near(ComputeAudioSeekRatio(wide, right), 1.0f, 0.0001f),
          "audio seek ratio right");
    Check(Near(ComputeAudioSeekRatio(wide, -100.0f), 0.0f, 0.0001f),
          "audio seek ratio clamp low");
    Check(Near(ComputeAudioSeekRatio(wide, 5000.0f), 1.0f, 0.0001f),
          "audio seek ratio clamp high");

    const AudioLayout popup =
        ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, true, true, true,
                           true);
    Check(popup.volumePopup.right > popup.volumePopup.left,
          "audio volume popup visible");
    Check(popup.volumePopup.bottom <= popup.volume.top &&
              popup.volume.top - popup.volumePopup.bottom <= 8.5f,
          "audio volume popup anchors above button");
    Check(HitTestAudioLayout(popup, CenterX(popup.volumeTrack),
                             CenterY(popup.volumeTrack), true) == AudioHit::VolumeSlider,
          "audio volume slider hit");
    Check(HitTestAudioLayout(popup, CenterX(popup.volumeTrack),
                             CenterY(popup.volumeTrack), false) != AudioHit::VolumeSlider,
          "audio volume slider hidden");
    Check(Near(ComputeAudioVolumeRatio(popup, popup.volumeTrack.bottom), 0.0f, 0.0001f),
          "audio volume ratio bottom");
    Check(Near(ComputeAudioVolumeRatio(popup, popup.volumeTrack.top), 1.0f, 0.0001f),
          "audio volume ratio top");
    Check(Near(ComputeAudioVolumeRatio(popup,
                                       (popup.volumeTrack.top + popup.volumeTrack.bottom) *
                                           0.5f),
               0.5f, 0.001f),
          "audio volume ratio middle");

    const AudioLayout narrow =
        ComputeAudioLayout(640.0f, 480.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                           true);
    Check(narrow.narrow, "audio layout narrow flag");
    Check(narrow.coverSize >= 160.0f && narrow.coverSize <= 320.0f,
          "audio layout narrow cover size");
    Check(narrow.cover.left >= narrow.content.left &&
              narrow.cover.right <= narrow.content.right,
          "audio layout narrow cover centered");
    Check(narrow.play.bottom <= narrow.content.bottom,
          "audio layout narrow controls fit");
    Check(HitTestAudioLayout(narrow, CenterX(narrow.play), CenterY(narrow.play), false) ==
              AudioHit::PlayPause,
          "audio layout narrow play hit");

    const AudioLayout scaled =
        ComputeAudioLayout(2200.0f, 1520.0f, 84.0f, 2.0f, 48.0f, true, false, true, true,
                           true);
    Check(!scaled.narrow && Near(scaled.coverSize, 920.0f, 0.01f),
          "audio layout dpi 2 cover size");
    Check(HitTestAudioLayout(scaled, CenterX(scaled.play), CenterY(scaled.play), false) ==
              AudioHit::PlayPause,
          "audio layout dpi 2 play hit");

    const AudioLayout empty =
        ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, false, false, false, false,
                           false);
    Check(empty.visible && !empty.hasTrack, "audio layout empty visible");
    Check(HitTestAudioLayout(empty, CenterX(empty.emptyAction),
                             CenterY(empty.emptyAction), false) ==
              AudioHit::EmptyOpenFolder,
          "audio layout empty folder hit");
    Check(HitTestAudioLayout(empty, 100.0f, 400.0f, false) == AudioHit::Content,
          "audio layout empty content hit");
    const AudioLayout missingLines =
        ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, false, false,
                           false);
    Check(missingLines.artist.bottom == missingLines.artist.top,
          "audio layout skips missing artist");
    Check(missingLines.progressTrack.top > missingLines.title.top,
          "audio layout progress after title");

    const AudioLayout defaultCover =
        ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true, true);
    Check(Near(defaultCover.coverSize, 460.0f, 0.01f) &&
              defaultCover.cover.right > defaultCover.cover.left,
          "audio layout always reserves cover area for default cover");
    Check(Near(defaultCover.title.left, defaultCover.cover.right + 44.0f, 0.01f),
          "audio layout text column follows default cover");
    Check(defaultCover.play.right <= defaultCover.content.right,
          "audio layout controls fit with default cover");

    // 错误动作只在错误态生成命中区；正常播放时同一位置落到内容区。
    {
        const AudioLayout errorLayout =
            ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                               true, true, true);
        Check(errorLayout.retry.right > errorLayout.retry.left &&
                  errorLayout.nextTrack.right > errorLayout.nextTrack.left,
              "audio error layout exposes error actions");
        Check(errorLayout.errorReason.top >= errorLayout.title.bottom &&
                  errorLayout.retry.top > errorLayout.errorReason.bottom &&
                  errorLayout.retry.bottom <= errorLayout.play.top,
              "audio error layout reserves separate space above controls");
        Check(HitTestAudioLayout(errorLayout, CenterX(errorLayout.retry),
                                 CenterY(errorLayout.retry), false) == AudioHit::Retry,
              "audio error retry hit");
        Check(HitTestAudioLayout(errorLayout, CenterX(errorLayout.nextTrack),
                                 CenterY(errorLayout.nextTrack), false) ==
                  AudioHit::NextTrack,
              "audio error next track hit");

        const AudioLayout normalLayout =
            ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                               true, false);
        Check(normalLayout.retry.right == normalLayout.retry.left &&
                  normalLayout.nextTrack.right == normalLayout.nextTrack.left,
              "audio normal layout hides error action rects");
        Check(HitTestAudioLayout(normalLayout, CenterX(errorLayout.retry),
                                 CenterY(errorLayout.retry), false) == AudioHit::Content,
              "audio normal metadata hit falls back to content");

        const AudioLayout errorNoNext =
            ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                               true, true, false);
        Check(errorNoNext.retry.right > errorNoNext.retry.left &&
                  errorNoNext.nextTrack.right == errorNoNext.nextTrack.left,
              "audio error no next hides next rect");
        Check(HitTestAudioLayout(errorNoNext, CenterX(errorLayout.nextTrack),
                                 CenterY(errorLayout.nextTrack), false) !=
                  AudioHit::NextTrack,
              "audio error no next has no next hit");

        const AudioLayout narrowError =
            ComputeAudioLayout(640.0f, 480.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                               true, true, true);
        Check(narrowError.narrow &&
                  narrowError.retry.right > narrowError.retry.left &&
                  narrowError.nextTrack.right > narrowError.nextTrack.left &&
                  narrowError.retry.top > narrowError.errorReason.bottom &&
                  narrowError.retry.bottom <= narrowError.play.top,
              "audio narrow error layout avoids overlap with controls");
    }

    // 音量胶囊整个可见区域都可命中拖动。
    {
        const AudioLayout popupHit =
            ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, true, true, true,
                               true, false);
        Check(HitTestAudioLayout(popupHit, popupHit.volumePopup.left + 2.0f,
                                 CenterY(popupHit.volumePopup), true) ==
                  AudioHit::VolumeSlider,
              "audio volume capsule edge hit");
        Check(HitTestAudioLayout(popupHit, popupHit.volumePopup.right - 2.0f,
                                 popupHit.volumePopup.top + 4.0f, true) ==
                  AudioHit::VolumeSlider,
              "audio volume capsule corner hit");
    }

    // 音量弹层几何与视频播放条共用同一套尺寸，避免两处样式漂移。
    {
        const mediapeek::VideoBarLayout videoBar =
            mediapeek::ComputeVideoBarLayout(1100.0f, 760.0f, 1.0f, true);
        const AudioLayout audioPopup = ComputeAudioLayout(
            1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, true, true, true, true);
        Check(Near(audioPopup.volumePopup.right - audioPopup.volumePopup.left,
                   videoBar.volumePopup.right - videoBar.volumePopup.left, 0.01f),
              "audio volume popup width matches video");
        Check(Near(audioPopup.volumePopup.bottom - audioPopup.volumePopup.top,
                   videoBar.volumePopup.bottom - videoBar.volumePopup.top, 0.01f),
              "audio volume popup height matches video");
        Check(Near(audioPopup.volumeTrack.right - audioPopup.volumeTrack.left,
                   videoBar.volumeTrack.right - videoBar.volumeTrack.left, 0.01f),
              "audio volume track width matches video");
        Check(Near(audioPopup.volumeTrack.left - audioPopup.volumePopup.left,
                   videoBar.volumeTrack.left - videoBar.volumePopup.left, 0.01f) &&
                  Near(audioPopup.volumeTrack.top - audioPopup.volumePopup.top,
                       videoBar.volumeTrack.top - videoBar.volumePopup.top, 0.01f) &&
                  Near(audioPopup.volumePopup.bottom - audioPopup.volumeTrack.bottom,
                       videoBar.volumePopup.bottom - videoBar.volumeTrack.bottom, 0.01f),
              "audio volume track inset matches video");
    }

    // 队列按钮与队列面板几何/行命中/滚动夹取。
    {
        const AudioLayout queueLayout =
            ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true,
                               true, false);
        Check(HitTestAudioLayout(queueLayout, CenterX(queueLayout.queue),
                                 CenterY(queueLayout.queue), false) == AudioHit::Queue,
              "audio queue button hit");
        Check(queueLayout.queue.right <= queueLayout.content.right,
              "audio queue button inside content");

        const AudioQueuePanelLayout panel =
            ComputeAudioQueuePanelLayout(1100.0f, 760.0f, 1.0f);
        Check(panel.visible && panel.visibleRows == 15, "queue panel visible rows");
        Check(Near(panel.panel.left, 16.0f, 0.01f) && Near(panel.panel.right, 396.0f, 0.01f),
              "queue panel anchored to left edge");
        Check(Near(panel.panel.top, 54.0f, 0.01f) && Near(panel.panel.bottom, 744.0f, 0.01f),
              "queue panel vertical geometry");
        Check(Near(panel.rowHeight, 44.0f, 0.01f), "queue panel row height");
        Check(Near(kAudioQueueWheelStepDip, panel.rowHeight, 0.01f),
              "queue wheel step matches row height");
        const AudioQueuePanelLayout panelScaled =
            ComputeAudioQueuePanelLayout(1100.0f, 760.0f, 2.0f);
        Check(panelScaled.visible && Near(panelScaled.panel.left, 32.0f, 0.01f) &&
                  Near(panelScaled.panel.right, 792.0f, 0.01f) &&
                  Near(panelScaled.rowHeight, 88.0f, 0.01f),
              "queue panel scales with dpi");
        const AudioQueuePanelLayout panelNarrow =
            ComputeAudioQueuePanelLayout(320.0f, 760.0f, 1.0f);
        Check(panelNarrow.visible && Near(panelNarrow.panel.left, 16.0f, 0.01f) &&
                  Near(panelNarrow.panel.right, 304.0f, 0.01f),
              "queue panel shrinks within narrow window");
        Check(Near(ComputeAudioQueuePanelOffsetX(0.0f, 1.0f), -24.0f, 0.01f) &&
                  Near(ComputeAudioQueuePanelOffsetX(1.0f, 1.0f), 0.0f, 0.01f) &&
                  ComputeAudioQueuePanelOffsetX(0.5f, 2.0f) < 0.0f &&
                  ComputeAudioQueuePanelOffsetX(0.5f, 2.0f) > -48.0f,
              "queue panel slides in from left");
        const AudioQueueRowColumns columns = ComputeAudioQueueRowColumns(
            panel.list.right - panel.list.left, panel.rowHeight, 1.0f);
        Check(Near(columns.indexOffset, 14.0f, 0.01f) &&
                  Near(columns.indexWidth, 22.0f, 0.01f) &&
                  Near(columns.durationOffset, 312.0f, 0.01f) &&
                  Near(columns.durationWidth, 48.0f, 0.01f) &&
                  Near(columns.artistWidth, 93.8f, 0.01f) &&
                  Near(columns.titleOffset, 44.0f, 0.01f) &&
                  Near(columns.titleWidth, 162.2f, 0.01f) &&
                  Near(columns.textHeight, 29.0f, 0.01f),
              "queue row columns stable geometry");
        const AudioQueueRowColumns scaledColumns = ComputeAudioQueueRowColumns(
            panelScaled.list.right - panelScaled.list.left, panelScaled.rowHeight, 2.0f);
        Check(Near(scaledColumns.indexWidth, 44.0f, 0.01f) &&
                  Near(scaledColumns.durationOffset, 624.0f, 0.01f) &&
                  Near(scaledColumns.artistWidth, 187.6f, 0.01f) &&
                  Near(scaledColumns.titleOffset, 88.0f, 0.01f) &&
                  Near(scaledColumns.titleWidth, 324.4f, 0.01f) &&
                  Near(scaledColumns.textHeight, 58.0f, 0.01f),
              "queue row columns scale with dpi");
        const float firstY = panel.list.top + 10.0f;
        Check(HitTestAudioQueueRow(panel, panel.panel.left + 20.0f, firstY, 0.0f, 5) == 0,
              "queue panel first row hit");
        Check(HitTestAudioQueueRow(panel, panel.panel.left + 20.0f,
                                   firstY + panel.rowHeight, 0.0f, 5) == 1,
              "queue panel second row hit");
        Check(HitTestAudioQueueRow(panel, panel.panel.left + 20.0f,
                                   firstY + panel.rowHeight, 0.0f, 1) == -1,
              "queue panel row out of range");
        Check(HitTestAudioQueueRow(panel, panel.panel.left + 20.0f,
                                   firstY + panel.rowHeight, panel.rowHeight, 5) == 2,
              "queue panel scrolled row hit");
        Check(HitTestAudioQueueRow(panel, panel.panel.left - 4.0f, firstY, 0.0f, 5) == -1,
              "queue panel outside misses");
        Check(ClampAudioQueueScroll(-10.0f, panel, 30) == 0.0f,
              "queue scroll clamps lower bound");
        Check(ClampAudioQueueScroll(9999.0f, panel, 30) == 646.0f,
              "queue scroll clamps upper bound");
    }

    // 默认播放器提示行在空态与有曲目布局下都可命中。
    {
        const AudioLayout promptTrack = ComputeAudioLayout(
            1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, true, false, true, true, true, false, true,
            true);
        Check(promptTrack.defaultPlayerLine.right > promptTrack.defaultPlayerLine.left,
              "default player prompt visible with track");
        Check(HitTestAudioLayout(promptTrack, CenterX(promptTrack.defaultPlayerLine),
                                 CenterY(promptTrack.defaultPlayerLine), false) ==
                  AudioHit::DefaultPlayerLink,
              "default player prompt track hit");

        const AudioLayout promptEmpty = ComputeAudioLayout(
            1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, false, false, false, false, false, false,
            true, true);
        Check(promptEmpty.defaultPlayerLine.right > promptEmpty.defaultPlayerLine.left,
              "default player prompt visible empty");
        Check(HitTestAudioLayout(promptEmpty, CenterX(promptEmpty.defaultPlayerLine),
                                 CenterY(promptEmpty.defaultPlayerLine), false) ==
                  AudioHit::DefaultPlayerLink,
              "default player prompt empty hit");

        const AudioLayout emptyError =
            ComputeAudioLayout(1100.0f, 760.0f, 42.0f, 1.0f, 24.0f, false, false, false,
                               false, false, false, true, true, true);
        Check(emptyError.emptyError.bottom > emptyError.emptyError.top &&
                  emptyError.emptyError.bottom < emptyError.emptyAction.top &&
                  emptyError.defaultPlayerLine.top > emptyError.emptyAction.bottom,
              "audio empty error layout separates error, action and prompt");
    }

    if (failures == 0) {
        std::printf("Audio layout tests passed\n");
    }
    return failures;
}
