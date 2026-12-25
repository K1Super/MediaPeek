#include "ui/shell/main_window.h"

#include <algorithm>
#include <utility>

#include "domain/audio/audio_format.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/platform/path_utils.h"
#include "presentation/render/ui_renderer.h"
#include "ui/video/video_presenter.h"
#include "presentation/design/window_text.h"
#include "domain/video/playback/presentation_clock.h"

namespace mediapeek {
namespace {

void ClientSize(HWND hwnd, uint32_t& width, uint32_t& height) {
    RECT client{};
    GetClientRect(hwnd, &client);
    width = static_cast<uint32_t>(client.right - client.left);
    height = static_cast<uint32_t>(client.bottom - client.top);
}

}  // namespace

void MainWindow::Render() {
    if (!servicesReady_ || hwnd_ == nullptr) {
        return;
    }
    UpdateVideoBarAnimation();
    UpdateVideoRepeatAnimation();
    UpdateVideoVolumePopupAnimation();
    if (videoEditController_) {
        videoEditController_->UpdateTransition();
    }
    if (editController_) {
        editController_->UpdateTransition();
    }
    uint32_t width = 0;
    uint32_t height = 0;
    ClientSize(hwnd_, width, height);
    if (width == 0 || height == 0) {
        return;
    }
    // 界面资源失效时先重建；重建失败则走设备恢复，绝不允许呈现“只有内容没有界面”的帧。
    if (!uiRenderer_.EnsureDeviceResources()) {
        HandleDeviceLost();
        return;
    }

    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    const bool audioMode = AudioModeActive();
    const bool videoActive = !audioMode && video != nullptr && video->Active();
    const bool videoSession = !audioMode && mediaSession_ && mediaSession_->CurrentIsVideo();
    const float videoBottomInset =
        videoEditController_ ? videoEditController_->CropReservedPixels() : 0.0f;
    if (videoActive) {
        // 纹理始终覆盖整块内容区：编辑态只绘制视频子矩形，进出编辑不再重建纹理。
        video->PrepareFrame(width, height, static_cast<uint32_t>(TopBarHeight()), 0);
    }

    if (!renderer_.BeginFrame()) {
        HandleDeviceLost();
        return;
    }

    // 背景：纯色基底（亮场纯白 / 视频深空）+ 编辑态点阵，在媒体与界面之前绘制；
    // 点阵与照片装饰的透明度跟随进出编辑的过渡进度，避免背景瞬间切换。
    const float dotOpacity = editController_ ? editController_->BackgroundDotOpacity() : 1.0f;
    const float decorationOpacity =
        editController_ ? editController_->BackgroundDecorationOpacity() : 1.0f;
    uiBackground_.Draw(renderer_.d2d_context(), CurrentBackgroundMode(),
                       static_cast<float>(width), static_cast<float>(height), dpiScale_,
                       dotOpacity, decorationOpacity);

    const bool preview = !audioMode && editController_ && editController_->HasPreview();
    if (audioMode) {
        if (audioController_) {
            audioController_->BeginFrame(static_cast<float>(width), static_cast<float>(height),
                                         TopBarHeight(), dpiScale_, ContentMargin());
        }
        AudioRenderState audioState;
        audioState.width = static_cast<float>(width);
        audioState.height = static_cast<float>(height);
        audioState.dpiScale = dpiScale_;
        if (audioController_) {
            audioState.layout = audioController_->layout();
            audioState.hover = audioController_->hover();
            audioState.pressed = audioController_->pressed();
            audioState.seeking = audioController_->seeking();
            audioState.seekProgress = audioController_->seek_preview();
            audioState.volumePopup = audioController_->volume_popup_visible();
            audioState.volumePopupAnim = audioController_->volume_popup_anim();
            audioState.volumeDragging = audioController_->volume_dragging();
            audioState.hintVisible = audioController_->hint_visible();
            audioState.hintTarget = audioController_->hint_target();
            audioState.playModeAnim = audioController_->play_mode_anim();
        }
        if (audioSession_) {
            const AudioTrackInfo* track = audioSession_->current_track();
            if (track != nullptr) {
                audioState.title = AudioDisplayTitle(*track);
                audioState.artist = track->tags.artist;
                audioState.album = AudioAlbumLine(*track);
                audioState.format = AudioCodecLine(*track);
            }
            const double position = audioSession_->position();
            const double duration = audioSession_->duration();
            audioState.positionText = AudioDurationText(position);
            audioState.durationText =
                duration > 0.0 ? AudioDurationText(duration) : L"--:--";
            if (audioState.seeking && duration > 0.0) {
                // 拖拽期间只显示预览时间，释放时才精确跳转。
                audioState.positionText =
                    AudioDurationText(audioState.seekProgress * duration);
            }
            audioState.progress =
                duration > 0.0
                    ? static_cast<float>(std::clamp(position / duration, 0.0, 1.0))
                    : 0.0f;
            audioState.volume = audioSession_->volume();
            audioState.muted = audioSession_->muted();
            audioState.playMode = audioSession_->play_mode();
            audioState.state = audioSession_->state();
            audioState.errorText = audioSession_->error_text();
            audioState.canNext = audioSession_->can_go_next();
            audioState.canPrevious = audioSession_->can_go_previous();
        }
        if (audioController_) {
            audioState.showDefaultPlayerPrompt =
                audioController_->default_player_prompt_visible();
            audioState.queuePanelOpen = audioController_->queue_panel_open();
            audioState.queuePanelAnim = audioController_->queue_panel_anim();
            audioState.queueSelected = audioController_->queue_selected();
            audioState.queueScrollPx = audioController_->queue_scroll_px();
            audioState.queueHoverRow = audioController_->queue_hover_row();
            audioState.queuePressedRow = audioController_->queue_pressed_row();
        }
        audioState.queue = audioSession_ ? &audioSession_->queue() : nullptr;
        audioState.cover =
            audioCoverBitmap_ ? audioCoverBitmap_->bitmap.Get() : nullptr;
        if (audioRenderer_) {
            audioRenderer_->Draw(audioState);
        }
    } else if (videoActive) {
        // 进出编辑的过渡帧由控制器统一给出：视频画面与裁剪遮罩、底栏共用同一几何与时间轴。
        VideoCanvasFrame transitionFrame{};
        const VideoCanvasFrame* transitionPtr = nullptr;
        if (videoEditController_ &&
            videoEditController_->TransitionDrawFrame(transitionFrame)) {
            transitionPtr = &transitionFrame;
        }
        video->Draw(renderer_, TopBarHeight(), videoBottomInset,
                    videoEditController_ ? videoEditController_->PreviewCrop() : nullptr,
                    transitionPtr);
    } else if (!videoSession) {
        viewState_.SetViewport(
            std::max(1.0f, static_cast<float>(width)),
            std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
            ViewportTop(), ContentMargin());
        if (const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr) {
            const D2D1_MATRIX_3X2_F viewTransform = viewState_.Transform();
            D2D1_MATRIX_3X2_F transform = viewTransform;
            bool clipPreview = false;
            uint32_t outputWidth = 0;
            uint32_t outputHeight = 0;
            D2D1_RECT_F animatedClip{};
            bool hasAnimatedClip = false;
            if (preview) {
                // 进出裁剪的过渡期间使用照片控制器提供的插值总变换与可见区域，
                // 画面与裁剪遮罩共用同一几何，过渡收束后与常规预览完全衔接。
                D2D1_MATRIX_3X2_F animated = transform;
                const bool transitioning =
                    editController_ &&
                    editController_->AnimatedPreviewTransform(viewTransform, animated);
                if (transitioning) {
                    transform = animated;
                    hasAnimatedClip =
                        editController_->AnimatedClipRect(viewTransform, animatedClip);
                } else {
                    transform = editController_->PreviewMatrix() * transform;
                    clipPreview =
                        editController_->PreviewOutputSize(outputWidth, outputHeight);
                }
            }
            ID2D1DeviceContext* context = renderer_.d2d_context();
            bool clipped = false;
            D2D1_RECT_F clipRect{};
            bool hasClip = false;
            if (hasAnimatedClip) {
                clipRect = animatedClip;
                hasClip = clipRect.right > clipRect.left && clipRect.bottom > clipRect.top;
            } else if (clipPreview) {
                const auto mapPoint = [&](float x, float y, float& mappedX, float& mappedY) {
                    mappedX = x * transform._11 + y * transform._21 + transform.dx;
                    mappedY = x * transform._12 + y * transform._22 + transform.dy;
                };
                float cornersX[4]{};
                float cornersY[4]{};
                mapPoint(0.0f, 0.0f, cornersX[0], cornersY[0]);
                mapPoint(static_cast<float>(outputWidth), 0.0f, cornersX[1], cornersY[1]);
                mapPoint(0.0f, static_cast<float>(outputHeight), cornersX[2], cornersY[2]);
                mapPoint(static_cast<float>(outputWidth), static_cast<float>(outputHeight),
                         cornersX[3], cornersY[3]);
                float minX = cornersX[0];
                float minY = cornersY[0];
                float maxX = cornersX[0];
                float maxY = cornersY[0];
                for (int index = 1; index < 4; ++index) {
                    minX = std::min(minX, cornersX[index]);
                    minY = std::min(minY, cornersY[index]);
                    maxX = std::max(maxX, cornersX[index]);
                    maxY = std::max(maxY, cornersY[index]);
                }
                clipRect = D2D1::RectF(minX, minY, maxX, maxY);
                hasClip = maxX > minX && maxY > minY;
            }
            if (hasClip && context != nullptr) {
                context->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_ALIASED);
                clipped = true;
            }
            renderer_.DrawImage(*image, transform,
                                preview ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC
                                        : D2D1_INTERPOLATION_MODE_LINEAR);
            if (clipped) {
                context->PopAxisAlignedClip();
            }
        }
    }
    if (!audioMode) {
        if (videoSession) {
            if (videoEditController_) {
                videoEditController_->DrawOverlay(renderer_.d2d_context(),
                                                  static_cast<float>(width),
                                                  static_cast<float>(height),
                                                  TopBarHeight());
            }
        } else if (editController_) {
            editController_->DrawOverlay(renderer_.d2d_context(),
                                         static_cast<float>(width),
                                         static_cast<float>(height), TopBarHeight());
        }
    }

    ChromePaintState chrome;
    chrome.width = static_cast<float>(width);
    chrome.height = static_cast<float>(height);
    chrome.dpiScale = dpiScale_;
    chrome.active = chrome_.active();
    chrome.maximized = IsZoomed(hwnd_) != FALSE;
    chrome.fullscreen = fullscreen_;
    chrome.audioMode = audioMode;
    chrome.hasMedia = audioMode ? (audioSession_ && audioSession_->has_track())
                                : (mediaSession_ && !mediaSession_->current_path().empty());
    chrome.homeEmpty = !audioMode && !videoSession && !videoActive && !chrome.hasMedia;
    const bool suppressBar =
        videoEditController_ && videoEditController_->SuppressStandardBar();
    chrome.videoActive =
        videoActive && (!suppressBar || videoBarOpacity_ > 0.01f);
    if (suppressBar) {
        // 编辑底栏接管底部区域时清空标准栏交互状态，视觉沿用既有收起动画滑出，
        // 避免底栏在进入编辑的瞬间整条消失。
        volumePopup_ = false;
        volumePopupAnimating_ = false;
        volumePopupAnim_ = 0.0f;
        volumeDragging_ = false;
        speedPopup_ = false;
        speedHover_ = -1;
        videoHover_ = VideoBarHit::None;
        videoPressed_ = VideoBarHit::None;
        videoHint_.SetTarget(-1);
        if (videoBarShown_) {
            videoBarShown_ = false;
            KillTimer(hwnd_, kVideoBarIdleTimerId);
            StartVideoBarAnimation(0.0f);
        }
        videoBarSuppressed_ = true;
    } else if (videoBarSuppressed_) {
        // 退出编辑或导出回到浏览态：控制栏沿既有展开动画滑入回归，与退出过渡同步。
        videoBarSuppressed_ = false;
        ShowVideoBar();
    }
    chrome.title = audioMode
                       ? AudioTitleText()
                       : (chrome.hasMedia ? GetFileName(mediaSession_->current_path())
                                          : L"MediaPeek");
    // 图片/视频编辑画布、保存/导出与进出过渡期间统一隐藏媒体索引，避免与编辑层重叠。
    const bool videoEditBusy =
        !audioMode && videoSession && videoEditController_ &&
        (videoEditController_->IsEditing() || videoEditController_->IsExporting() ||
         videoEditController_->EditCanvasActive());
    const bool editOverlayBusy =
        !audioMode && ((editController_ && editController_->EditCanvasActive()) || videoEditBusy);
    std::wstring counterText;
    bool silentCounterUpdate = false;
    if (!editOverlayBusy) {
        if (audioMode) {
            const AudioPlaybackState audioState =
                audioSession_ ? audioSession_->state() : AudioPlaybackState::Empty;
            const AudioPlayMode playMode =
                audioSession_ ? audioSession_->play_mode() : AudioPlayMode::Loop;
            if (!audioPlayModeCounterSeeded_) {
                audioPlayModeCounterSeeded_ = true;
                lastAudioPlayMode_ = playMode;
            } else if (playMode != lastAudioPlayMode_) {
                lastAudioPlayMode_ = playMode;
                audioPlayModeCounterPending_ = true;
            }
            const bool transacting =
                audioState == AudioPlaybackState::Loading ||
                audioState == AudioPlaybackState::Deleting ||
                audioState == AudioPlaybackState::AwaitingDeleteConfirm;
            const bool modeAnimating =
                audioController_ && audioController_->play_mode_animating();
            if (audioPlayModeCounterPending_ || modeAnimating) {
                silentCounterUpdate = true;
                // 待动效与重建都结束后用当帧序号静默对齐基线，下次真实切曲才会重新提示。
                if (audioPlayModeCounterPending_ && !modeAnimating && !transacting) {
                    audioPlayModeCounterPending_ = false;
                }
            }
            // 删除/加载期间隐藏计数器，避免序号在事务中跳变。
            if (!transacting) {
                counterText = AudioIndexText();
            }
        } else {
            counterText = IndexText();
        }
    }
    if (silentCounterUpdate) {
        counter_.SetTextSilently(std::move(counterText));
    } else {
        counter_.SetText(std::move(counterText));
    }
    chrome.counter = counter_.text();
    chrome.counterOpacity = counter_.opacity();
    chrome.status = status_.text();
    chrome.statusError = status_.error();
    chrome.statusOpacity = status_.opacity();
    chrome.bottomInset = VideoBarHeight();
    chrome.hovered = chrome_.hovered();
    chrome.pressed = chrome_.pressed();
    chrome.videoHover = videoHover_;
    chrome.videoPressed = videoPressed_;
    chrome.volumePopup = VideoVolumePopupVisible();
    chrome.volumePopupAnim = volumePopupAnim_;
    chrome.speedPopup = speedPopup_;
    chrome.speedHover = speedHover_;
    chrome.videoBarOpacity = videoBarOpacity_;
    chrome.videoHintVisible = videoHint_.Visible();
    chrome.contextMenuOpen = contextMenuOpen_;
    chrome.contextMenuAnchor = contextMenuAnchor_;
    chrome.contextMenuHasMedia = ContextMenuHasMedia();
    chrome.contextMenuHover = contextMenuHover_;
    chrome.contextMenuPressed = contextMenuPressed_;
    chrome.propertyPanelOpen = propertyPanelOpen_;
    chrome.propertyPanelRows = propertyPanelRows_;
    if (videoActive) {
        const VideoPresenter::PlaybackState playback = video->GetPlaybackState();
        chrome.paused = playback.paused;
        chrome.position = playback.position;
        chrome.duration = playback.duration;
        chrome.positionText = playback.positionText;
        chrome.durationText = playback.durationText;
        chrome.volume = video->Volume();
        chrome.muted = video->Muted();
        chrome.repeat = video->RepeatEnabled();
        chrome.repeatAnim = videoRepeatAnim_;
        chrome.speed = video->Speed();
    }
    chromePainted_ = uiRenderer_.DrawChrome(chrome);
    // 模态卡片绘制在标题栏与控制栏之上，保证遮罩覆盖整窗且按钮始终可见。
    if (modalDialog_ && modalDialog_->active()) {
        modalDialog_->Draw(renderer_.d2d_context(), static_cast<float>(width),
                           static_cast<float>(height));
    }
    // 命中测试以本帧界面是否真正绘制为准，避免出现不可见却可点击的按钮。

    const bool useVideoPresent =
        videoActive && presentationClock_ && presentationClock_->running();
    if (useVideoPresent) {
        const PresentResult result = renderer_.EndFrameNoWait();
        if (result == PresentResult::Presented) {
            if (pausePresentPending_) {
                PerfRecordSample("pause_input_to_present_ms", pausePresentStopwatch_.ElapsedMs());
                pausePresentPending_ = false;
            }
            if (seekPresentPending_) {
                PerfRecordSample("seek_input_to_present_ms", seekPresentStopwatch_.ElapsedMs());
                seekPresentPending_ = false;
            }
            if (!firstPresentLogged_) {
                firstPresentLogged_ = true;
                PerfLogEvent("first_present", lifecycleStopwatch_.ElapsedMs());
            }
            if (videoActive) {
                video->ReportSwap();
            }
        } else if (result == PresentResult::StillDrawing) {
            presentationClock_->RequestPresent(1000);
        } else if (result == PresentResult::Occluded) {
            // 窗口被遮挡时停止时钟；激活/恢复可见后再重新武装。
            presentationOccluded_ = true;
            presentationClock_->Stop();
        } else if (result == PresentResult::DeviceLost) {
            HandleDeviceLost();
        } else {
            SetStatus(L"画面呈现失败", true);
        }
    } else if (!renderer_.EndFrame()) {
        HandleDeviceLost();
    } else {
        if (pausePresentPending_) {
            PerfRecordSample("pause_input_to_present_ms", pausePresentStopwatch_.ElapsedMs());
            pausePresentPending_ = false;
        }
        if (seekPresentPending_) {
            PerfRecordSample("seek_input_to_present_ms", seekPresentStopwatch_.ElapsedMs());
            seekPresentPending_ = false;
        }
        if (!firstPresentLogged_) {
            firstPresentLogged_ = true;
            PerfLogEvent("first_present", lifecycleStopwatch_.ElapsedMs());
        }
        if (videoActive) {
            video->ReportSwap();
        }
    }
    // 动画未结束时链接下一帧，形成与呈现节拍同步的连续动画。
    RequestAnimationFrame();
}

BackgroundMode MainWindow::CurrentBackgroundMode() const {
    if (AudioModeActive()) {
        return BackgroundMode::Audio;
    }
    const bool videoSession = mediaSession_ && mediaSession_->CurrentIsVideo();
    if (videoSession) {
        if (videoEditController_ && videoEditController_->EditCanvasActive()) {
            return BackgroundMode::VideoEdit;
        }
        return BackgroundMode::Video;
    }
    if (editController_ && editController_->EditCanvasActive()) {
        return BackgroundMode::ImageEdit;
    }
    if (mediaSession_ && !mediaSession_->current_path().empty()) {
        return BackgroundMode::Photo;
    }
    return BackgroundMode::Home;
}

std::wstring MainWindow::IndexText() const {
    const FolderIndex* index = mediaSession_ ? mediaSession_->index() : nullptr;
    if (index == nullptr || !index->TargetFound()) {
        return {};
    }
    const size_t total = index->VisibleCount();
    if (total <= 1) {
        return {};
    }
    return std::to_wstring(index->VisibleOrdinal()) + L" / " + std::to_wstring(total);
}

void MainWindow::HandleDeviceLost() {
    if (hwnd_ == nullptr || handlingDeviceLoss_) {
        return;
    }
    handlingDeviceLoss_ = true;
    // 任何退出路径都必须解除重入标记；错误对话框会在恢复过程中派发窗口消息。
    struct ReentryGuard {
        bool& flag;
        ~ReentryGuard() { flag = false; }
    } guard{handlingDeviceLoss_};
    // 任何“无法继续绘制”的路径都进入完整重建，不再保留半失效状态的死路。
    const ULONGLONG now = GetTickCount64();
    if (deviceLossWindowStartMs_ == 0 ||
        now - deviceLossWindowStartMs_ > kDeviceLossWindowMs) {
        deviceLossWindowStartMs_ = now;
        deviceLossCount_ = 0;
        // 统计窗口重新开始时同步清空同一文件的连续计数，避免长时间会话中偶发重置被累计。
        lastLostMediaPath_.clear();
        sameMediaLossCount_ = 0;
    }
    ++deviceLossCount_;
    PerfLogInteger("device_loss_count", deviceLossCount_);
    if (deviceLossCount_ > kDeviceLossLimit) {
        FailAndCloseRenderer(L"图形设备短时间内连续重置，窗口即将关闭");
        return;
    }
    chromePainted_ = false;
    SetStatus(L"图形设备已重置，正在恢复", true);
    const std::wstring mediaPath =
        mediaSession_ ? mediaSession_->current_path() : std::wstring();
    if (!mediaPath.empty() && mediaPath == lastLostMediaPath_) {
        ++sameMediaLossCount_;
    } else {
        lastLostMediaPath_ = mediaPath;
        sameMediaLossCount_ = mediaPath.empty() ? 0 : 1;
    }
    // 同一文件连续触发设备丢失时不再重新加载它，界面保持可用并给出明确提示。
    const bool suspendMediaReload = sameMediaLossCount_ >= kSameMediaLossLimit;
    if (presentationClock_) {
        presentationClock_->Stop();
    }
    uint32_t width = 0;
    uint32_t height = 0;
    ClientSize(hwnd_, width, height);
    if (mediaSession_) {
        mediaSession_->PrepareForDeviceReset();
    }
    audioCoverBitmap_.reset();
    if (audioRenderer_) {
        audioRenderer_->Shutdown();
    }
    if (editController_) {
        // 设备重建后图像需要重新解码，期间禁止编辑，避免按钮可用但无图可操作。
        editController_->OnMediaOpened();
    }
    uiRenderer_.Shutdown();
    renderer_.Shutdown();
    if (!renderer_.Initialize(hwnd_, width, height)) {
        FailAndCloseRenderer(L"图形设备恢复失败，窗口即将关闭");
        return;
    }
    if (!uiRenderer_.Initialize(renderer_.d2d_context(), instance_)) {
        FailAndCloseRenderer(L"界面渲染器恢复失败，窗口即将关闭");
        return;
    }
    uiRenderer_.SetDpiScale(dpiScale_);
    uiBackground_.Initialize(renderer_.d2d_context());
    if (editController_ && !editController_->Reinitialize(renderer_.d2d_context())) {
        FailAndCloseRenderer(L"界面渲染器恢复失败，窗口即将关闭");
        return;
    }
    if (videoEditController_ &&
        !videoEditController_->Reinitialize(renderer_.d2d_context())) {
        FailAndCloseRenderer(L"界面渲染器恢复失败，窗口即将关闭");
        return;
    }
    if (audioRenderer_) {
        if (!audioRenderer_->Initialize(renderer_.d2d_context(), instance_)) {
            audioRenderer_.reset();
        } else {
            audioRenderer_->SetDpiScale(dpiScale_);
        }
    }
    if (audioSession_ && audioSession_->has_track()) {
        // 封面从保留的编码字节重解码一次；串号不匹配说明曲目已切换，重新读取。
        if (!audioCoverBytes_.empty() &&
            audioCoverBytesSerial_ == audioSession_->cover_serial() &&
            audioCoverCache_) {
            audioCoverCache_->RequestBytes(audioCoverBytes_, audioSession_->current_path(),
                                           audioSession_->cover_serial());
        } else {
            audioSession_->RefreshCover();
        }
    }
    if (modalDialog_) {
        modalDialogReady_ = modalDialog_->Reinitialize(renderer_.d2d_context());
        if (!modalDialogReady_) {
            // 弹层资源无法重建时按取消处理，避免留下不可见的输入拦截层。
            modalDialog_->End();
            modalResultHandler_ = nullptr;
        }
    }
    if (mediaSession_ && !suspendMediaReload) {
        mediaSession_->ReloadAfterDeviceReset();
    }
    if (videoEditController_) {
        videoEditController_->OnVideoRestored();
    }
    if (presentationClock_ && mediaSession_ && mediaSession_->VideoActive()) {
        presentationClock_->Start(renderer_.frame_latency_waitable());
    }
    if (suspendMediaReload) {
        SetStatus(L"当前文件触发图形设备重置，已停止预览", true);
    }
    RequestRender();
}

void MainWindow::FailAndCloseRenderer(const wchar_t* text) {
    // 渲染已失效，自绘弹层无法再显示，也不能让未决确认拦住退出。
    modalResultHandler_ = nullptr;
    if (modalDialog_) {
        modalDialog_->End();
    }
    MessageBoxW(hwnd_, text, L"MediaPeek", MB_ICONERROR | MB_OK);
    DestroyWindow(hwnd_);
}

}  // namespace mediapeek
