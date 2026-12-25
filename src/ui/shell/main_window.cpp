#include "ui/shell/main_window.h"

#include <imm.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/diagnostics/video_switch_trace.h"
#include "foundation/platform/path_utils.h"
#include "foundation/shell/file_dialog.h"
#include "ui/image_edit/edit_controller.h"
#include "presentation/interaction/video_input.h"
#include "presentation/design/video_layout.h"
#include "presentation/design/edit_icons.h"
#include "presentation/design/media_icons.h"
#include "ui/video/video_presenter.h"
#include "presentation/design/window_text.h"
#include "domain/video/playback/presentation_clock.h"

namespace mediapeek {
namespace {

constexpr wchar_t kWindowClass[] = L"MediaPeek.MainWindow";
constexpr UINT_PTR kStatusTimerId = 1;
constexpr UINT kStatusDurationMs = interaction::kToastHoldMs;
constexpr UINT_PTR kCounterTimerId = 2;

void GetClientSize(HWND hwnd, uint32_t& width, uint32_t& height) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    width = static_cast<uint32_t>(std::max(0L, rect.right - rect.left));
    height = static_cast<uint32_t>(std::max(0L, rect.bottom - rect.top));
}

}  // namespace

MainWindow::~MainWindow() {
    if (presentationClock_) {
        presentationClock_->Stop();
    }
    modalResultHandler_ = nullptr;
    if (modalDialog_) {
        modalDialog_->End();
        modalDialog_->Shutdown();
        modalDialog_.reset();
    }
    ShutdownVideoEditController();
    ShutdownEditController();
    imageInput_.reset();
    // 音频先停引擎，再按有界等待收尾扫描/封面/删除线程；卡死时放弃所有权。
    ShutdownAudio();
    if (mediaSession_) {
        mediaSession_->Shutdown();
    }
    mediaSession_.reset();
    uiRenderer_.Shutdown();
    renderer_.Shutdown();
}

bool MainWindow::Create(HINSTANCE instance, const std::wstring& initialPath) {
    instance_ = instance;

    ChromeWindowOptions windowOptions;
    windowOptions.instance = instance;
    windowOptions.className = kWindowClass;
    windowOptions.windowProc = WindowProc;
    windowOptions.title = L"MediaPeek";
    windowOptions.width = 1100;
    windowOptions.height = 760;
    windowOptions.context = this;
    hwnd_ = CreateChromeWindow(windowOptions);
    if (hwnd_ == nullptr) {
        return false;
    }
    // 主窗口没有文本输入控件；解除 IME 关联，避免中文输入态吞掉单键快捷键。
    ImmAssociateContextEx(hwnd_, nullptr, 0);

    uint32_t width = 0;
    uint32_t height = 0;
    GetClientSize(hwnd_, width, height);
    dpiScale_ = DpiScale();
    chrome_.SetDpiScale(dpiScale_);
    if (!renderer_.Initialize(hwnd_, width, height)) {
        MessageBoxW(hwnd_, L"无法初始化图形渲染器", L"MediaPeek", MB_ICONERROR | MB_OK);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    if (!uiRenderer_.Initialize(renderer_.d2d_context(), instance_)) {
        MessageBoxW(hwnd_, L"无法初始化界面渲染器", L"MediaPeek", MB_ICONERROR | MB_OK);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }
    uiRenderer_.SetDpiScale(dpiScale_);
    uiBackground_.Initialize(renderer_.d2d_context());

    modalDialog_ = std::make_unique<ModalDialog>();
    modalDialogReady_ = modalDialog_->Initialize(renderer_.d2d_context());
    modalDialog_->SetDpiScale(dpiScale_);

    status_.Attach(hwnd_, kStatusTimerId, kStatusDurationMs, [this] { RequestRender(); });
    counter_.Attach(hwnd_, kCounterTimerId, [this] { RequestRender(); });
    videoHint_.Attach(hwnd_, kVideoHintTimerId, [this] { RequestRender(); });
    stallMonitor_.Attach(hwnd_);
    mediaSession_ = std::make_unique<MediaSession>(hwnd_, renderer_);
    mediaSession_->Initialize(
        [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
        [this] { RequestRender(); },
        [this](MediaSession::Event event) { OnSessionEvent(event); },
        [this](DialogRequest request, std::function<void(int)> onResult) {
            return ShowModalDialog(std::move(request), std::move(onResult));
        });
    // 图片/视频会话内的音频请求统一转投窗口层，避免两套会话同时接管同一文件。
    mediaSession_->SetAudioOpenCallback([this](const std::wstring& path) {
        if (hwnd_ == nullptr) {
            return;
        }
        auto* copy = new std::wstring(path);
        if (!PostMessageW(hwnd_, WM_APP_OPEN_PATH, 0, reinterpret_cast<LPARAM>(copy))) {
            delete copy;
        }
    });
    imageInput_ = std::make_unique<ImageViewportInput>(
        hwnd_, *mediaSession_, viewState_, [this] { RequestRender(); });
    InitializeEditController();
    InitializeVideoEditController();

    InitializeAudio();

    servicesReady_ = true;
    presentationClock_ = std::make_unique<PresentationClock>(hwnd_, WM_APP_PRESENT);
    mediaSession_->SetFrameCallback([this](int64_t delayUs) {
        if (presentationClock_) {
            presentationClock_->RequestPresent(delayUs);
        }
    });
    // 在窗口可见前构建 standby 核心，避免首帧后创建 render context 阻塞输入。
    mediaSession_->PrepareVideoStandby();

    DragAcceptFiles(hwnd_, TRUE);
    initialPath_ = initialPath;
    return true;
}

void MainWindow::Show() {
    if (hwnd_ == nullptr) {
        return;
    }
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    // 呈现时钟在窗口可见后启动，避免隐藏阶段产生无效呈现请求。
    if (presentationClock_) {
        presentationClock_->Start(renderer_.frame_latency_waitable());
    }
    PerfLogEvent("window_visible", lifecycleStopwatch_.ElapsedMs());
    if (!initialPath_.empty()) {
        OpenPath(initialPath_);
    }
}

LRESULT CALLBACK MainWindow::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self != nullptr) {
            self->hwnd_ = hwnd;
        }
    }
    if (self == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    return self->HandleMessage(message, wParam, lParam);
}

LRESULT MainWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (!servicesReady_) {
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd_, &paint);
            EndPaint(hwnd_, &paint);
            return 0;
        }
        if (message == WM_SIZE || message == WM_MOUSEWHEEL || message == WM_LBUTTONDOWN ||
            message == WM_MOUSEMOVE || message == WM_LBUTTONUP || message == WM_KEYDOWN ||
            message == WM_SYSKEYDOWN || message == WM_APP_PRESENT) {
            return 0;
        }
    }

    // 自绘标题栏三键始终优先响应：模态弹层、菜单、编辑态与音频队列都不得吞掉窗口控制按钮。
    if (HandleCaptionButtonMessage(message, wParam, lParam)) {
        return 0;
    }

    // 模态卡片优先接管输入；产生结果后先消隐再回调，避免调用方在消息处理中被重入。
    if (modalDialog_ && modalDialog_->active()) {
        if (message == WM_APP_OPEN_PATH) {
            delete reinterpret_cast<std::wstring*>(lParam);
            return 0;
        }
        const bool consumed = modalDialog_->HandleMessage(message, wParam, lParam);
        if (!modalDialog_->active()) {
            DispatchModalResult();
            return 0;
        }
        if (consumed) {
            return 0;
        }
    }

    // 菜单打开时优先接管光标形状，避免被下层工具条的悬停逻辑覆盖。
    if (contextMenuOpen_ && message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(hwnd_, &cursor);
        const MediaContextMenuLayout layout = ContextMenuLayoutNow();
        const int hit = HitTestMediaContextMenu(layout, static_cast<float>(cursor.x),
                                                static_cast<float>(cursor.y));
        SetCursor(LoadCursorW(nullptr, hit >= 0 ? IDC_HAND : IDC_ARROW));
        return TRUE;
    }
    if (propertyPanelOpen_ && message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    if (propertyPanelOpen_ && HandlePropertyPanelMessage(message, wParam, lParam)) {
        return 0;
    }
    if (contextMenuOpen_ && HandleContextMenuMessage(message, wParam, lParam)) {
        return 0;
    }
    // 编辑进出过渡期间锁定编辑输入，仅保留标题栏窗口控制与关闭请求。
    if (EditTransitionLocked()) {
        if (message == WM_DROPFILES) {
            DragFinish(reinterpret_cast<HDROP>(wParam));
            return 0;
        }
        if (message == WM_APP_OPEN_PATH) {
            delete reinterpret_cast<std::wstring*>(lParam);
            return 0;
        }
        if (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN ||
            message == WM_LBUTTONUP || message == WM_LBUTTONDBLCLK ||
            message == WM_MOUSEWHEEL || message == WM_KEYDOWN || message == WM_CONTEXTMENU) {
            return 0;
        }
    }
    if (mediaSession_ && mediaSession_->CurrentIsVideo()) {
        if (videoEditController_ &&
            videoEditController_->HandleMessage(message, wParam, lParam)) {
            return 0;
        }
    } else if (editController_ && editController_->HandleMessage(message, wParam, lParam)) {
        return 0;
    }
    if (HandleAudioServiceMessage(message, wParam, lParam)) {
        return 0;
    }
    if (mediaSession_ && mediaSession_->HandleMessage(message, wParam, lParam)) {
        return 0;
    }
    if (message == WM_APP_PERF_PING) {
        stallMonitor_.OnPing();
        return 0;
    }

    switch (message) {
        case WM_NCCALCSIZE:
            if (WindowChrome::HandleNcCalcSize(hwnd_, wParam, lParam)) {
                return 0;
            }
            break;
        case WM_NCHITTEST: {
            POINT client{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &client);
            if (contextMenuOpen_ &&
                PointInRect(ContextMenuLayoutNow().panel, static_cast<float>(client.x),
                            static_cast<float>(client.y))) {
                return HTCLIENT;
            }
            // 标题栏未真正绘制时不允许命中其按钮，避免“看不见却能点”的状态。
            if (!chromePainted_ && !fullscreen_ &&
                chrome_.ButtonAt(hwnd_, client, fullscreen_) != ChromeButton::None) {
                return HTCLIENT;
            }
            return chrome_.HitTest(hwnd_, client, fullscreen_);
        }
        case WM_NCACTIVATE:
            chrome_.SetActive(wParam != FALSE);
            RequestRender();
            return TRUE;
        case WM_ACTIVATE:
            chrome_.SetActive(LOWORD(wParam) != WA_INACTIVE);
            if (LOWORD(wParam) != WA_INACTIVE) {
                presentationOccluded_ = false;
                EnsurePresentationClock();
                if (AudioModeActive()) {
                    RefreshDefaultPlayerStatus(true);
                }
            } else {
                ClearInteractionState();
            }
            RequestRender();
            break;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd_, &paint);
            // 视频播放期间的连续帧由 PresentationClock 驱动，WM_PAINT 只负责验证区域，
            // 避免低优先级绘制消息在视频帧洪峰下被饿死；被遮挡停钟后先重武装再请求。
            if (mediaSession_ && mediaSession_->VideoActive()) {
                if (presentationClock_ && !presentationClock_->running()) {
                    // 外部重绘意味着窗口可能已重新可见：清除遮挡标记并尝试重新武装时钟。
                    presentationOccluded_ = false;
                    EnsurePresentationClock();
                }
                if (presentationClock_ && presentationClock_->running()) {
                    EndPaint(hwnd_, &paint);
                    presentationClock_->RequestPresent(0, PresentationClock::Priority::Immediate);
                    return 0;
                }
            }
            Render();
            EndPaint(hwnd_, &paint);
            return 0;
        }
        case WM_APP_PRESENT:
            if (presentationClock_) {
                presentationClock_->ConsumePresentMessage();
            }
            if (servicesReady_) {
                PresentVideoFrame();
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE: {
            if (servicesReady_) {
                const uint32_t width = LOWORD(lParam);
                const uint32_t height = HIWORD(lParam);
                if (width == 0 || height == 0) {
                    ClearInteractionState();
                }
                const bool clockWasRunning = presentationClock_ && presentationClock_->running();
                if (presentationClock_) {
                    presentationClock_->Stop();
                }
                if (width > 0 && height > 0) {
                    renderer_.Resize(width, height);
                    viewState_.SetViewport(
                        std::max(1.0f, static_cast<float>(width)),
                        std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
                        ViewportTop(), ContentMargin());
                    presentationOccluded_ = false;
                    if (presentationClock_ && mediaSession_ && mediaSession_->VideoActive()) {
                        presentationClock_->Start(renderer_.frame_latency_waitable());
                    }
                    if (!presentationClock_ || !presentationClock_->running()) {
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    } else if (clockWasRunning) {
                        RequestRender();
                    }
                }
                UpdateAudioProgressTimer();
            }
            return 0;
        }
        case WM_DPICHANGED: {
            dpiScale_ = static_cast<float>(HIWORD(wParam)) / 96.0f;
            chrome_.SetDpiScale(dpiScale_);
            uiRenderer_.SetDpiScale(dpiScale_);
            if (editController_) {
                editController_->SetDpiScale(dpiScale_);
            }
            if (videoEditController_) {
                videoEditController_->SetDpiScale(dpiScale_);
            }
            if (audioRenderer_) {
                audioRenderer_->SetDpiScale(dpiScale_);
            }
            if (modalDialog_) {
                modalDialog_->SetDpiScale(dpiScale_);
            }
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (presentationClock_) {
                presentationClock_->Stop();
            }
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            uint32_t width = 0;
            uint32_t height = 0;
            GetClientSize(hwnd_, width, height);
            renderer_.Resize(width, height);
            viewState_.SetViewport(
                std::max(1.0f, static_cast<float>(width)),
                std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
                ViewportTop(), ContentMargin());
            if (presentationClock_ && mediaSession_ && mediaSession_->VideoActive()) {
                presentationClock_->Start(renderer_.frame_latency_waitable());
            }
            RequestRender();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = static_cast<LONG>(640.0f * dpiScale_);
            info->ptMinTrackSize.y = static_cast<LONG>(480.0f * dpiScale_);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta == 0) {
                return 0;
            }
            NoteVideoActivity();
            if (AudioModeActive()) {
                if (audioController_ &&
                    audioController_->HandleMessage(message, wParam, lParam)) {
                    return 0;
                }
                return 0;
            }
            // 编辑会话、导出或过渡期间禁止滚轮切换照片/视频，避免中断未完成的编辑。
            if ((editController_ && editController_->Busy()) ||
                (videoEditController_ && mediaSession_ &&
                 mediaSession_->CurrentIsVideo() &&
                 (videoEditController_->IsEditing() || videoEditController_->IsExporting() ||
                  videoEditController_->TransitionActive()))) {
                return 0;
            }
            if (mediaSession_ && mediaSession_->CurrentIsVideo() && mediaSession_->video()) {
                VideoPresenter* video = mediaSession_->video();
                // 音量弹层打开时滚轮调音量；倍速弹层打开时滚轮丢弃，均不切媒体。
                if (volumePopup_) {
                    video->ChangeVolume(static_cast<double>(delta) / 120.0 * 5.0);
                    RequestRender();
                    return 0;
                }
                if (speedPopup_) {
                    return 0;
                }
                if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                    video->ChangeVolume(static_cast<double>(delta) / 120.0 * 5.0);
                    RequestRender();
                    return 0;
                }
                HandleVideoWheelNavigation(delta);
                return 0;
            }
            if (imageInput_) {
                imageInput_->HandleWheel(delta, lParam);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            const bool barWasShown = VideoBarInteractive();
            suppressVideoDblClk_ = false;
            SetFocus(hwnd_);
            NoteVideoActivity();
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            if (chromePainted_ && chrome_.OnLButtonDown(hwnd_, POINT{x, y}, fullscreen_)) {
                RequestRender();
                return 0;
            }
            if (AudioModeActive()) {
                if (audioController_) {
                    audioController_->HandleMessage(message, wParam, lParam);
                }
                RequestRender();
                return 0;
            }
            if (mediaSession_ && mediaSession_->VideoActive()) {
                VideoPresenter* video = mediaSession_->video();
                if (video == nullptr) {
                    return 0;
                }
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                const VideoBarLayout layout = VideoBarLayoutNow(clientWidth, clientHeight);
                // 本次点击只负责唤出控制栏，不能顺带命中刚出现的控件。
                const VideoBarHit hit = barWasShown
                                            ? HitTestVideoBar(x, y, clientWidth, clientHeight,
                                                              dpiScale_, volumePopup_,
                                                              VideoBarSlidePixels(), speedPopup_)
                                            : VideoBarHit::None;
                const float px = static_cast<float>(x);
                const float py = static_cast<float>(y);
                if (volumePopup_) {
                    // 弹层打开时：弹层内交给滑块；音量/倍速键可切换；其余点击只关层不穿透。
                    if (px >= layout.volumePopup.left && px < layout.volumePopup.right &&
                        py >= layout.volumePopup.top && py < layout.volumePopup.bottom) {
                        ActivateVideoBarControl(video, hit, layout, x, y);
                        RequestRender();
                        return 0;
                    }
                    if (hit == VideoBarHit::Volume || hit == VideoBarHit::Speed) {
                        ActivateVideoBarControl(video, hit, layout, x, y);
                        RequestRender();
                        return 0;
                    }
                    SetVideoVolumePopup(false);
                    videoHover_ = VideoBarHit::None;
                    videoHint_.Reset();
                    RequestRender();
                    return 0;
                }
                if (speedPopup_) {
                    if (px >= layout.speedPopup.left && px < layout.speedPopup.right &&
                        py >= layout.speedPopup.top && py < layout.speedPopup.bottom) {
                        ActivateVideoBarControl(video, hit, layout, x, y);
                        RequestRender();
                        return 0;
                    }
                    if (hit == VideoBarHit::Speed || hit == VideoBarHit::Volume) {
                        ActivateVideoBarControl(video, hit, layout, x, y);
                        RequestRender();
                        return 0;
                    }
                    speedPopup_ = false;
                    speedHover_ = -1;
                    videoHover_ = VideoBarHit::None;
                    videoHint_.Reset();
                    RequestRender();
                    return 0;
                }
                if (hit != VideoBarHit::None) {
                    ActivateVideoBarControl(video, hit, layout, x, y);
                    RequestRender();
                    return 0;
                }
                if (!barWasShown || IsOverVideoContent(y, clientHeight, dpiScale_)) {
                    ToggleVideoPause(video);
                }
                return 0;
            }
            if (imageInput_) {
                imageInput_->HandleLButtonDown(x, y);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            NoteVideoActivity();
            if (!trackingMouseLeave_) {
                TRACKMOUSEEVENT track{};
                track.cbSize = sizeof(track);
                track.dwFlags = TME_LEAVE;
                track.hwndTrack = hwnd_;
                TrackMouseEvent(&track);
                trackingMouseLeave_ = true;
            }
            if (chromePainted_ && chrome_.UpdateHover(hwnd_, POINT{x, y}, fullscreen_)) {
                RequestRender();
            } else if (!chromePainted_) {
                chrome_.ResetHover();
            }
            if (AudioModeActive()) {
                if (audioController_) {
                    audioController_->HandleMessage(message, wParam, lParam);
                }
                return 0;
            }

            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && video->Active()) {
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                const VideoBarLayout layout = VideoBarLayoutNow(clientWidth, clientHeight);
                if (volumeDragging_) {
                    video->SetVolume(
                        ComputeVideoVolumeRatio(layout, static_cast<float>(y)) * 100.0);
                    if (video->Muted()) {
                        video->SetMuted(false);
                    }
                    RequestRender();
                    return 0;
                }
                if (video->Seeking()) {
                    video->UpdateSeek(
                        ComputeVideoSeekRatio(layout, static_cast<float>(x)));
                    return 0;
                }
                const VideoBarHit hover =
                    VideoBarInteractive()
                        ? HitTestVideoBar(x, y, clientWidth, clientHeight, dpiScale_,
                                          volumePopup_, VideoBarSlidePixels(), speedPopup_)
                        : VideoBarHit::None;
                if (hover != videoHover_) {
                    videoHover_ = hover;
                    videoHint_.SetTarget(hover == VideoBarHit::None ||
                                                 hover == VideoBarHit::SeekBar ||
                                                 hover == VideoBarHit::VolumeSlider ||
                                                 hover == VideoBarHit::SpeedOption
                                             ? -1
                                             : static_cast<int>(hover));
                    RequestRender();
                }
                if (speedPopup_) {
                    const int optionHover = HitTestVideoSpeedOption(layout, x, y);
                    if (optionHover != speedHover_) {
                        speedHover_ = optionHover;
                        RequestRender();
                    }
                } else if (speedHover_ != -1) {
                    speedHover_ = -1;
                    RequestRender();
                }
            } else if (videoHover_ != VideoBarHit::None) {
                videoHover_ = VideoBarHit::None;
                videoHint_.SetTarget(-1);
                RequestRender();
            }
            if (imageInput_) {
                imageInput_->HandleMouseMove(x, y);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingMouseLeave_ = false;
            videoHint_.SetTarget(-1);
            if (audioController_ && AudioModeActive()) {
                audioController_->ClearHover();
            }
            if (chrome_.OnMouseLeave() || videoHover_ != VideoBarHit::None ||
                speedHover_ != -1) {
                videoHover_ = VideoBarHit::None;
                speedHover_ = -1;
                RequestRender();
            }
            return 0;
        case WM_LBUTTONUP: {
            NoteVideoActivity();
            ChromeButton action = ChromeButton::None;
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (chrome_.OnLButtonUp(hwnd_, point, fullscreen_, action)) {
                if (action != ChromeButton::None) {
                    PerformChromeAction(action);
                }
                RequestRender();
                return 0;
            }
            if (AudioModeActive()) {
                if (audioController_) {
                    audioController_->HandleMessage(message, wParam, lParam);
                }
                RequestRender();
                return 0;
            }
            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && volumeDragging_) {
                volumeDragging_ = false;
                videoPressed_ = VideoBarHit::None;
                ReleaseCapture();
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                RequestRender();
                return 0;
            }
            if (video != nullptr && video->Seeking()) {
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                const VideoBarLayout layout = VideoBarLayoutNow(clientWidth, clientHeight);
                video->EndSeek(ComputeVideoSeekRatio(
                    layout, static_cast<float>(GET_X_LPARAM(lParam))));
                videoPressed_ = VideoBarHit::None;
                ReleaseCapture();
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return 0;
            }
            if (video != nullptr) {
                const VideoBarHit pressedHit = videoPressed_;
                videoPressed_ = VideoBarHit::None;
                if (GetCapture() == hwnd_) {
                    ReleaseCapture();
                }
                if (pressedHit != VideoBarHit::None) {
                    uint32_t clientWidth = 0;
                    uint32_t clientHeight = 0;
                    GetClientSize(hwnd_, clientWidth, clientHeight);
                    const VideoBarLayout layout = VideoBarLayoutNow(clientWidth, clientHeight);
                    const int releaseX = GET_X_LPARAM(lParam);
                    const int releaseY = GET_Y_LPARAM(lParam);
                    const VideoBarHit releaseHit =
                        VideoBarInteractive()
                            ? HitTestVideoBar(releaseX, releaseY, clientWidth, clientHeight,
                                              dpiScale_, volumePopup_, VideoBarSlidePixels(),
                                              speedPopup_)
                            : VideoBarHit::None;
                    // 离散按钮仅在抬起仍命中同一目标时执行；移出取消。
                    if (pressedHit != VideoBarHit::SeekBar &&
                        pressedHit != VideoBarHit::VolumeSlider && releaseHit == pressedHit) {
                        ExecuteVideoBarAction(video, pressedHit, layout, releaseX, releaseY);
                    }
                    // 释放点可能已偏离最后一次移动事件；重算悬停态保证芯片与光标一致。
                    videoHover_ = VideoBarInteractive()
                                      ? HitTestVideoBar(releaseX, releaseY, clientWidth,
                                                        clientHeight, dpiScale_, volumePopup_,
                                                        VideoBarSlidePixels(), speedPopup_)
                                      : VideoBarHit::None;
                    videoHint_.SetTarget(videoHover_ == VideoBarHit::None ||
                                                 videoHover_ == VideoBarHit::SeekBar ||
                                                 videoHover_ == VideoBarHit::VolumeSlider ||
                                                 videoHover_ == VideoBarHit::SpeedOption
                                             ? -1
                                             : static_cast<int>(videoHover_));
                    speedHover_ = speedPopup_
                                      ? HitTestVideoSpeedOption(layout, releaseX, releaseY)
                                      : -1;
                    SetCursor(LoadCursorW(nullptr, videoHover_ != VideoBarHit::None
                                                       ? IDC_HAND
                                                       : IDC_ARROW));
                    RequestRender();
                }
            }
            if (imageInput_) {
                imageInput_->HandleLButtonUp();
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            const bool barWasShown = VideoBarInteractive();
            NoteVideoActivity();
            if (AudioModeActive()) {
                if (audioController_) {
                    audioController_->HandleMessage(message, wParam, lParam);
                }
                RequestRender();
                return 0;
            }
            if (mediaSession_ && mediaSession_->VideoActive()) {
                VideoPresenter* video = mediaSession_->video();
                if (video == nullptr) {
                    return 0;
                }
                if (suppressVideoDblClk_) {
                    suppressVideoDblClk_ = false;
                    return 0;
                }
                const int x = GET_X_LPARAM(lParam);
                const int y = GET_Y_LPARAM(lParam);
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                const VideoBarLayout layout = VideoBarLayoutNow(clientWidth, clientHeight);
                // 第二击不重复触发控件动作；仅内容区双击切换全屏。
                const VideoBarHit hit = barWasShown
                                            ? HitTestVideoBar(x, y, clientWidth, clientHeight,
                                                              dpiScale_, volumePopup_,
                                                              VideoBarSlidePixels(), speedPopup_)
                                            : VideoBarHit::None;
                if (hit != VideoBarHit::None || volumePopup_ || speedPopup_) {
                    return 0;
                }
                const float px = static_cast<float>(x);
                const float py = static_cast<float>(y);
                const bool inPopup = px >= layout.volumePopup.left &&
                                     px < layout.volumePopup.right &&
                                     py >= layout.volumePopup.top &&
                                     py < layout.volumePopup.bottom;
                if (!inPopup &&
                    (!barWasShown || IsOverVideoContent(y, clientHeight, dpiScale_))) {
                    ToggleFullscreen();
                }
                return 0;
            }
            if (imageInput_) {
                imageInput_->HandleDoubleClick();
            }
            return 0;
        }
        case WM_CAPTURECHANGED: {
            if (reinterpret_cast<HWND>(lParam) != nullptr) {
                chrome_.CancelPressed();
            }
            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (volumeDragging_ && video != nullptr) {
                video->SetVolume(videoDragStartVolume_);
            }
            volumeDragging_ = false;
            speedHover_ = -1;
            videoPressed_ = VideoBarHit::None;
            videoHint_.Reset();
            if (audioController_) {
                audioController_->CancelDrag();
            }
            if (video != nullptr && video->Seeking()) {
                video->CancelSeek();
            }
            if (imageInput_) {
                imageInput_->CancelDrag();
            }
            RequestRender();
            return 0;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT cursor{};
                GetCursorPos(&cursor);
                ScreenToClient(hwnd_, &cursor);
                if (chromePainted_ && chrome_.UpdateCursor(hwnd_, cursor, fullscreen_)) {
                    return TRUE;
                }
                if (EditTransitionLocked()) {
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    return TRUE;
                }
                if (AudioModeActive()) {
                    if (audioController_ && audioController_->UpdateCursor()) {
                        return TRUE;
                    }
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    return TRUE;
                }
                VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
                if (video != nullptr && video->Active()) {
                    uint32_t clientWidth = 0;
                    uint32_t clientHeight = 0;
                    GetClientSize(hwnd_, clientWidth, clientHeight);
                    const VideoBarHit hit =
                        VideoBarInteractive()
                            ? HitTestVideoBar(cursor.x, cursor.y, clientWidth, clientHeight,
                                              dpiScale_, volumePopup_, VideoBarSlidePixels(),
                                              speedPopup_)
                            : VideoBarHit::None;
                    const bool hand = hit != VideoBarHit::None || video->Seeking() ||
                                      volumeDragging_;
                    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                if (imageInput_ && imageInput_->UpdateCursor()) {
                    return TRUE;
                }
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_KEYDOWN: {
            NoteVideoActivity();
            if (AudioModeActive() && audioController_ &&
                audioController_->HandleMessage(message, wParam, lParam)) {
                return 0;
            }
            // 视频编辑/导出期间消费全部剩余按键，禁止漏到播放/全局快捷键。
            if (!AudioModeActive() && mediaSession_ && mediaSession_->CurrentIsVideo() &&
                videoEditController_ &&
                (videoEditController_->IsEditing() || videoEditController_->IsExporting())) {
                return 0;
            }
            // 图片编辑画布（裁剪/保存/弹层/退出过渡）期间消费剩余按键。
            if (!AudioModeActive() && editController_ &&
                (editController_->EditCanvasActive() || editController_->Busy())) {
                return 0;
            }
            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && video->Active()) {
                if (wParam == VK_ESCAPE && video->Seeking()) {
                    video->CancelSeek();
                    videoPressed_ = VideoBarHit::None;
                    if (GetCapture() == hwnd_) {
                        ReleaseCapture();
                    }
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    RequestRender();
                    return 0;
                }
                if (wParam == VK_ESCAPE && volumeDragging_) {
                    video->SetVolume(videoDragStartVolume_);
                    volumeDragging_ = false;
                    videoPressed_ = VideoBarHit::None;
                    if (GetCapture() == hwnd_) {
                        ReleaseCapture();
                    }
                    RequestRender();
                    return 0;
                }
                if ((volumePopup_ || speedPopup_) && wParam == VK_ESCAPE) {
                    if (volumeDragging_) {
                        video->SetVolume(videoDragStartVolume_);
                    }
                    volumeDragging_ = false;
                    if (GetCapture() == hwnd_) {
                        ReleaseCapture();
                    }
                    SetVideoVolumePopup(false);
                    speedPopup_ = false;
                    speedHover_ = -1;
                    videoHover_ = VideoBarHit::None;
                    videoHint_.Reset();
                    RequestRender();
                    return 0;
                }
                switch (wParam) {
                    case VK_SPACE:
                        // 长按产生的自动重复不再反复切换，避免暂停/播放命令风暴。
                        if ((lParam & (1LL << 30)) == 0) {
                            ToggleVideoPause(video);
                        }
                        return 0;
                    case VK_LEFT:
                        SeekVideoRelative(video, -5.0);
                        return 0;
                    case VK_RIGHT:
                        SeekVideoRelative(video, 5.0);
                        return 0;
                    case VK_UP:
                        video->ChangeVolume(5.0);
                        RequestRender();
                        return 0;
                    case VK_DOWN:
                        video->ChangeVolume(-5.0);
                        RequestRender();
                        return 0;
                    case 'M':
                        video->ToggleMute();
                        RequestRender();
                        return 0;
                    case VK_PRIOR:
                        mediaSession_->GoPrevious();
                        return 0;
                    case VK_NEXT:
                        mediaSession_->GoNext();
                        return 0;
                    default:
                        break;
                }
            }
            if (!AudioModeActive() && imageInput_ &&
                imageInput_->HandleKeyDown(wParam)) {
                return 0;
            }
            switch (wParam) {
                case VK_DELETE:
                    if (mediaSession_) {
                        mediaSession_->DeleteCurrent((GetKeyState(VK_SHIFT) & 0x8000) != 0);
                    }
                    return 0;
                case VK_F11:
                    ToggleFullscreen();
                    return 0;
                case VK_ESCAPE:
                    if (fullscreen_) {
                        ExitFullscreen();
                    } else {
                        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                    }
                    return 0;
                case 'O':
                    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
                            OpenAudioFolder();
                        } else {
                            PromptOpenFile();
                        }
                        return 0;
                    }
                    break;
                default:
                    break;
            }
            break;
        }
        case WM_SYSKEYDOWN: {
            if ((!AudioModeActive() && mediaSession_ && mediaSession_->CurrentIsVideo() &&
                 videoEditController_ &&
                 (videoEditController_->IsEditing() || videoEditController_->IsExporting())) ||
                (!AudioModeActive() && editController_ &&
                 (editController_->EditCanvasActive() || editController_->Busy()))) {
                return 0;
            }
            if (wParam == VK_RETURN && (lParam & (1 << 29)) != 0) {
                ToggleFullscreen();
                return 0;
            }
            break;
        }
        case WM_APP_MEDIA_KEY:
        case WM_APPCOMMAND:
            if ((modalDialog_ && modalDialog_->active()) || contextMenuOpen_ ||
                propertyPanelOpen_ || EditTransitionLocked() ||
                (!AudioModeActive() && editController_ &&
                 (editController_->EditCanvasActive() || editController_->Busy())) ||
                (!AudioModeActive() && mediaSession_ && mediaSession_->CurrentIsVideo() &&
                 videoEditController_ &&
                 (videoEditController_->IsEditing() || videoEditController_->IsExporting()))) {
                return TRUE;
            }
            if (HandleAudioMediaMessage(message, wParam, lParam)) {
                RequestRender();
                return TRUE;
            }
            break;
        case WM_CONTEXTMENU: {
            POINT screen{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (screen.x == -1 && screen.y == -1) {
                GetCursorPos(&screen);
            }
            OpenContextMenu(screen);
            return 0;
        }
        case WM_DROPFILES: {
            CloseTransientLayers();
            const auto drop = reinterpret_cast<HDROP>(wParam);
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            const UINT length = count > 0 ? DragQueryFileW(drop, 0, nullptr, 0) : 0;
            if (length > 0) {
                std::vector<wchar_t> path(static_cast<size_t>(length) + 1);
                if (DragQueryFileW(drop, 0, path.data(), static_cast<UINT>(path.size())) > 0) {
                    OpenPath(path.data());
                }
            }
            if (count > 1) {
                SetStatus(L"一次只打开一个文件或文件夹", false);
            }
            DragFinish(drop);
            return 0;
        }
        case WM_SHOWWINDOW:
            UpdateAudioProgressTimer();
            break;
        case WM_TIMER: {
            if (wParam == kStatusTimerId) {
                status_.OnTimer();
                return 0;
            }
            if (wParam == kCounterTimerId) {
                counter_.OnTimer();
                return 0;
            }
            if (wParam == kVideoHintTimerId) {
                videoHint_.OnTimer(wParam);
                return 0;
            }
            if (wParam == kVideoBarIdleTimerId) {
                OnVideoBarIdle();
                return 0;
            }
            if (wParam == kVideoNavigationTimerId) {
                ApplyPendingVideoNavigation();
                return 0;
            }
            if (HandleAudioTimer(wParam)) {
                return 0;
            }
            break;
        }
        case WM_APP_OPEN_PATH: {
            std::unique_ptr<std::wstring> path(reinterpret_cast<std::wstring*>(lParam));
            ShowWindow(hwnd_, SW_RESTORE);
            SetForegroundWindow(hwnd_);
            if (path && !path->empty()) {
                OpenPath(*path);
            }
            return 0;
        }
        case WM_CLOSE:
            if (videoEditController_ && !videoEditController_->RequestClose()) {
                return 0;
            }
            if (editController_ && !editController_->RequestClose()) {
                return 0;
            }
            // 关闭窗口停止音频引擎；不弹确认，后台线程按有界等待收尾。
            if (audioSession_) {
                audioSession_->Shutdown();
            }
            DestroyWindow(hwnd_);
            return 0;
        case WM_QUERYENDSESSION:
            if (videoEditController_) {
                videoEditController_->PrepareForShutdown();
            }
            if (editController_) {
                editController_->PrepareForShutdown();
            }
            return TRUE;
        case WM_ENDSESSION:
            if (wParam != FALSE) {
                modalResultHandler_ = nullptr;
                if (modalDialog_) {
                    modalDialog_->End();
                }
                if (videoEditController_) {
                    videoEditController_->Shutdown();
                }
                if (editController_) {
                    editController_->Shutdown();
                }
                if (audioSession_) {
                    audioSession_->Shutdown();
                }
            }
            return 0;
        case WM_DESTROY:
            if (presentationClock_) {
                presentationClock_->Stop();
            }
            if (hwnd_ != nullptr) {
                KillTimer(hwnd_, kAudioProgressTimerId);
                KillTimer(hwnd_, kAudioWheelTimerId);
                audioProgressTimerRunning_ = false;
            }
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

void MainWindow::PerformChromeAction(ChromeButton button) {
    switch (button) {
        case ChromeButton::Minimize:
            ShowWindow(hwnd_, SW_MINIMIZE);
            break;
        case ChromeButton::Maximize:
            ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
            break;
        case ChromeButton::Close:
            PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            break;
        case ChromeButton::None:
            break;
    }
}

bool MainWindow::HandleCaptionButtonMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    if (fullscreen_ || hwnd_ == nullptr) {
        return false;
    }
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    // 右键菜单可能覆盖标题栏按钮区域：命中菜单面板时交还菜单处理，不抢按钮。
    const bool overContextMenu =
        contextMenuOpen_ &&
        PointInRect(ContextMenuLayoutNow().panel, static_cast<float>(point.x),
                    static_cast<float>(point.y));
    switch (message) {
        case WM_MOUSEMOVE: {
            if (!chromePainted_ || overContextMenu) {
                return false;
            }
            // 标题栏悬停独立于模态、菜单与编辑态更新，保证按钮状态与实际可点击性一致。
            if (chrome_.UpdateHover(hwnd_, point, false)) {
                RequestRender();
            }
            return false;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT || !chromePainted_ || overContextMenu) {
                return false;
            }
            POINT cursor{};
            GetCursorPos(&cursor);
            ScreenToClient(hwnd_, &cursor);
            return chrome_.UpdateCursor(hwnd_, cursor, false);
        }
        case WM_LBUTTONDOWN: {
            captionDoubleClickSwallowUp_ = false;
            captionClickGuard_ = false;
            const bool overButton = chromePainted_ && !overContextMenu &&
                                    chrome_.ButtonAt(hwnd_, point, false) != ChromeButton::None;
            if (!overButton) {
                // 新的按下不在标题栏按钮上：清理可能残留的按压态，避免按钮停在按下外观。
                chrome_.CancelPressed();
                return false;
            }
            CloseContextMenu();
            ClosePropertyPanel();
            chrome_.OnLButtonDown(hwnd_, point, false);
            RequestRender();
            return true;
        }
        case WM_LBUTTONUP: {
            if (captionDoubleClickSwallowUp_) {
                captionDoubleClickSwallowUp_ = false;
                return true;
            }
            if (chrome_.pressed() == ChromeButton::None) {
                return false;
            }
            ChromeButton action = ChromeButton::None;
            chrome_.OnLButtonUp(hwnd_, point, false, action);
            captionClickGuard_ = true;
            if (action != ChromeButton::None) {
                PerformChromeAction(action);
            }
            RequestRender();
            return true;
        }
        case WM_LBUTTONDBLCLK: {
            if (overContextMenu) {
                // 右键菜单面板覆盖标题栏时，双击交还菜单处理。
                return false;
            }
            // 第一击可能已改变窗口几何（如最大化），因此双击第二击按“刚点击过标题栏按钮”判定，
            // 不再依赖当前坐标是否仍落在按钮上，避免泄漏到内容区触发全屏或缩放。
            const bool overButton = chromePainted_ &&
                                    chrome_.ButtonAt(hwnd_, point, false) != ChromeButton::None;
            if (!captionClickGuard_ && !overButton) {
                return false;
            }
            // 第二击不重复触发按钮动作，并吞掉尾随抬起，避免落到下层内容区。
            captionDoubleClickSwallowUp_ = true;
            captionClickGuard_ = false;
            return true;
        }
        case WM_CAPTURECHANGED: {
            // 仅当捕获被其他窗口夺走时取消标题栏按压；本窗口主动释放（如收起弹层）
            // 不应吞掉正在进行的按钮点击。
            if (reinterpret_cast<HWND>(lParam) != nullptr) {
                chrome_.CancelPressed();
                captionClickGuard_ = false;
            }
            return false;
        }
        default:
            return false;
    }
}

bool MainWindow::ShowModalDialog(DialogRequest request, std::function<void(int)> onResult) {
    if (!modalDialog_ || !modalDialogReady_ || modalDialog_->active()) {
        return false;
    }
    CloseTransientLayers();
    modalDialog_->Begin(hwnd_, request, [this] { RequestRender(); });
    modalResultHandler_ = std::move(onResult);
    RequestRender();
    return true;
}

void MainWindow::DispatchModalResult() {
    if (!modalDialog_ || modalDialog_->active()) {
        return;
    }
    const int result = modalDialog_->result();
    modalDialog_->End();
    std::function<void(int)> handler = std::move(modalResultHandler_);
    modalResultHandler_ = nullptr;
    RequestRender();
    if (handler) {
        handler(result);
    }
}

float MainWindow::VideoBarHeight() const {
    return (mediaSession_ && mediaSession_->VideoActive())
               ? (kVideoBarHeightDip + kVideoBarBottomDip) * dpiScale_
               : 0.0f;
}

VideoBarLayout MainWindow::VideoBarLayoutNow(uint32_t clientWidth,
                                             uint32_t clientHeight) const {
    VideoBarLayout layout = ComputeVideoBarLayout(
        static_cast<float>(clientWidth), static_cast<float>(clientHeight), dpiScale_,
        volumePopup_, speedPopup_);
    TranslateVideoBarLayout(layout, VideoBarSlidePixels());
    return layout;
}

float MainWindow::VideoBarSlidePixels() const {
    return VideoBarSlideOffset(videoBarOpacity_, dpiScale_);
}

bool MainWindow::VideoBarInteractive() const {
    return videoBarShown_ && videoBarOpacity_ > 0.01f;
}

void MainWindow::CloseVideoPopups() {
    videoHint_.Reset();
    if (!volumePopup_ && !volumePopupAnimating_ && !speedPopup_ && !volumeDragging_ &&
        speedHover_ < 0 && videoHover_ == VideoBarHit::None &&
        videoPressed_ == VideoBarHit::None) {
        return;
    }
    if (volumeDragging_) {
        if (VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr) {
            video->SetVolume(videoDragStartVolume_);
        }
    }
    volumePopup_ = false;
    volumePopupAnimating_ = false;
    volumePopupAnim_ = 0.0f;
    volumePopupAnimFrom_ = 0.0f;
    volumePopupAnimTo_ = 0.0f;
    speedPopup_ = false;
    speedHover_ = -1;
    volumeDragging_ = false;
    videoHover_ = VideoBarHit::None;
    videoPressed_ = VideoBarHit::None;
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    RequestRender();
}

bool MainWindow::EditTransitionLocked() const {
    if (editController_ && editController_->TransitionActive()) {
        return true;
    }
    if (videoEditController_ && mediaSession_ && mediaSession_->CurrentIsVideo() &&
        videoEditController_->TransitionActive()) {
        return true;
    }
    return false;
}

void MainWindow::CloseTransientLayers() {
    CloseContextMenu();
    ClosePropertyPanel();
    CloseVideoPopups();
    if (audioController_) {
        audioController_->CloseTransientLayers();
    }
}

void MainWindow::ClearInteractionState() {
    CloseTransientLayers();
    if (audioController_) {
        audioController_->ResetInteraction();
    }
    if (mediaSession_ && mediaSession_->video()) {
        if (mediaSession_->video()->Seeking()) {
            mediaSession_->video()->CancelSeek();
        }
    }
    if (imageInput_) {
        imageInput_->CancelDrag();
    }
    volumeDragging_ = false;
    speedHover_ = -1;
    videoPressed_ = VideoBarHit::None;
    videoHover_ = VideoBarHit::None;
    videoHint_.Reset();
    chrome_.CancelPressed();
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    RequestRender();
}

void MainWindow::NoteVideoActivity() {
    if (!mediaSession_ || !mediaSession_->CurrentIsVideo()) {
        return;
    }
    if (videoEditController_ && videoEditController_->SuppressStandardBar()) {
        return;
    }
    ShowVideoBar();
}

void MainWindow::ShowVideoBar() {
    if (hwnd_ == nullptr) {
        return;
    }
    const bool wasShown = videoBarShown_;
    videoBarShown_ = true;
    StartVideoBarAnimation(1.0f);
    ScheduleVideoBarIdle();
    if (!wasShown) {
        RequestRender();
    }
}

void MainWindow::HideVideoBar() {
    if (!videoBarShown_ && videoBarOpacity_ <= 0.0f) {
        return;
    }
    videoBarShown_ = false;
    videoHint_.SetTarget(-1);
    CloseVideoPopups();
    StartVideoBarAnimation(0.0f);
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kVideoBarIdleTimerId);
    }
    RequestRender();
}

void MainWindow::StartVideoBarAnimation(float target) {
    if (videoBarAnimating_ && videoBarAnimTo_ == target) {
        return;
    }
    if (!videoBarAnimating_ && videoBarOpacity_ == target) {
        return;
    }
    videoBarAnimFrom_ = videoBarOpacity_;
    videoBarAnimTo_ = target;
    videoBarAnimStartMs_ = GetTickCount64();
    videoBarAnimating_ = true;
    RequestAnimationFrame();
}

void MainWindow::UpdateVideoBarAnimation() {
    if (!videoBarAnimating_) {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const float t = std::clamp(
        static_cast<float>(now - videoBarAnimStartMs_) / kVideoBarAnimDurationMs,
        0.0f, 1.0f);
    // 平滑起止：收起与展开都带缓入缓出，避免机械直线运动。
    const float eased = t * t * (3.0f - 2.0f * t);
    videoBarOpacity_ =
        videoBarAnimFrom_ + (videoBarAnimTo_ - videoBarAnimFrom_) * eased;
    if (t >= 1.0f) {
        videoBarOpacity_ = videoBarAnimTo_;
        videoBarAnimating_ = false;
    }
}

void MainWindow::StartVideoRepeatAnimation() {
    videoRepeatAnimStartMs_ = GetTickCount64();
    videoRepeatAnim_ = 0.0f;
    videoRepeatAnimating_ = true;
    RequestAnimationFrame();
}

void MainWindow::UpdateVideoRepeatAnimation() {
    if (!videoRepeatAnimating_) {
        return;
    }
    const ULONGLONG elapsed = GetTickCount64() - videoRepeatAnimStartMs_;
    if (elapsed >= media_icons::kPlayModeGlyphAnimMs) {
        videoRepeatAnim_ = 1.0f;
        videoRepeatAnimating_ = false;
        return;
    }
    videoRepeatAnim_ = static_cast<float>(elapsed) / media_icons::kPlayModeGlyphAnimMs;
}

void MainWindow::SetVideoVolumePopup(bool open) {
    if (volumePopup_ == open) {
        return;
    }
    volumePopup_ = open;
    StartVideoVolumePopupAnimation(open);
}

void MainWindow::StartVideoVolumePopupAnimation(bool open) {
    const float target = open ? 1.0f : 0.0f;
    if (volumePopupAnimating_ && volumePopupAnimTo_ == target) {
        return;
    }
    if (!volumePopupAnimating_ && volumePopupAnim_ == target) {
        return;
    }
    volumePopupAnimFrom_ = volumePopupAnim_;
    volumePopupAnimTo_ = target;
    volumePopupAnimStartMs_ = GetTickCount64();
    volumePopupAnimating_ = true;
    RequestAnimationFrame();
}

void MainWindow::UpdateVideoVolumePopupAnimation() {
    if (!volumePopupAnimating_) {
        return;
    }
    const float duration = volumePopupAnimTo_ > volumePopupAnimFrom_
                               ? edit_icons::kVolumePopupOpenMs
                               : edit_icons::kVolumePopupCloseMs;
    const float t = std::clamp(
        static_cast<float>(GetTickCount64() - volumePopupAnimStartMs_) / duration, 0.0f, 1.0f);
    volumePopupAnim_ = volumePopupAnimFrom_ + (volumePopupAnimTo_ - volumePopupAnimFrom_) * t;
    if (t >= 1.0f) {
        volumePopupAnim_ = volumePopupAnimTo_;
        volumePopupAnimating_ = false;
    }
}

bool MainWindow::UiAnimationActive() const {
    return videoBarAnimating_ || videoRepeatAnimating_ || volumePopupAnimating_ ||
           (videoEditController_ && videoEditController_->TransitionActive()) ||
           (editController_ && editController_->TransitionActive()) ||
           (audioController_ &&
            (audioController_->play_mode_animating() ||
             audioController_->volume_popup_animating() ||
             audioController_->queue_animating()));
}

void MainWindow::RequestAnimationFrame() {
    if (!UiAnimationActive()) {
        return;
    }
    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    if (video != nullptr && video->Active()) {
        if (presentationClock_ && presentationClock_->running()) {
            presentationOccluded_ = false;
            // 仅视频呈现期间复用交换链节拍；其余模式走 WM_PAINT，避免呈现链等待下一帧而停摆。
            presentationClock_->RequestPresent(0, PresentationClock::Priority::Paced);
            return;
        }
        // 被遮挡时保持停钟，等待输入、激活或外部重绘恢复，避免每帧重建时钟线程。
        if (!presentationOccluded_) {
            EnsurePresentationClock();
            if (presentationClock_ && presentationClock_->running()) {
                presentationClock_->RequestPresent(0, PresentationClock::Priority::Paced);
                return;
            }
        }
        if (presentationOccluded_) {
            return;
        }
    }
    if (hwnd_ != nullptr) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::ScheduleVideoBarIdle() {
    if (hwnd_ != nullptr) {
        SetTimer(hwnd_, kVideoBarIdleTimerId, interaction::kVideoBarIdleMs, nullptr);
    }
}

void MainWindow::OnVideoBarIdle() {
    if (hwnd_ == nullptr) {
        return;
    }
    KillTimer(hwnd_, kVideoBarIdleTimerId);
    if (!videoBarShown_) {
        return;
    }
    if (!mediaSession_ || !mediaSession_->CurrentIsVideo() ||
        (videoEditController_ && videoEditController_->SuppressStandardBar())) {
        return;
    }
    VideoPresenter* video = mediaSession_->video();
    // 指针停留在控件上或正在拖动时视为仍在操作，短暂复查后继续判断。
    const bool busy = contextMenuOpen_ || propertyPanelOpen_ ||
                      (modalDialog_ && modalDialog_->active()) || volumePopup_ ||
                      volumeDragging_ || speedPopup_ ||
                      videoPressed_ != VideoBarHit::None ||
                      videoHover_ != VideoBarHit::None || EditTransitionLocked() ||
                      (video != nullptr && video->Seeking());
    if (busy) {
        SetTimer(hwnd_, kVideoBarIdleTimerId, 800, nullptr);
        return;
    }
    HideVideoBar();
}

void MainWindow::HandleVideoWheelNavigation(short delta) {
    const int steps = videoNavigation_.AddWheelDelta(static_cast<int>(delta));
    if (steps == 0 || hwnd_ == nullptr) {
        return;
    }
    // 每一格都重置停顿计时；输入结束后只按最终步数落位一次。
    SetTimer(hwnd_, kVideoNavigationTimerId, interaction::kWheelSettleMs, nullptr);
}

void MainWindow::ApplyPendingVideoNavigation() {
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kVideoNavigationTimerId);
    }
    const int steps = videoNavigation_.TakePendingSteps();
    if (steps == 0) {
        return;
    }
    if ((modalDialog_ && modalDialog_->active()) || contextMenuOpen_ || propertyPanelOpen_ ||
        EditTransitionLocked() || (editController_ && editController_->Busy()) ||
        (videoEditController_ && mediaSession_ && mediaSession_->CurrentIsVideo() &&
         (videoEditController_->IsEditing() || videoEditController_->IsExporting()))) {
        return;
    }
    if (mediaSession_) {
        PerfLogInteger("video_navigation_coalesced_steps", steps);
        mediaSession_->NavigateBySteps(steps);
    }
}

void MainWindow::RequestRender() {
    if (hwnd_ == nullptr) {
        return;
    }
    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    if (video != nullptr && video->Active()) {
        // 被遮挡或最小化后呈现时钟会主动停止；任何界面刷新都要重新武装，
        // 避免恢复可见后视频停留在最后一帧不再推进。
        presentationOccluded_ = false;
        if (presentationClock_ && !presentationClock_->running()) {
            EnsurePresentationClock();
        }
        if (presentationClock_ && presentationClock_->running()) {
            // 输入引起的界面状态变化不被视频帧节拍阻塞。
            presentationClock_->RequestPresent(0, PresentationClock::Priority::Immediate);
            return;
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::PresentVideoFrame() {
    if (!servicesReady_ || hwnd_ == nullptr) {
        return;
    }
    // 输入优先于视频帧：先让 Windows 把已排队的鼠标/键盘消息派发完；
    // 界面动画进行中必须继续出帧，否则呈现链会因等待下一帧而中断。
    if (!UiAnimationActive() && (GetQueueStatus(QS_INPUT) & QS_INPUT) != 0) {
        if (presentationClock_) {
            presentationClock_->RequestPresent(1000);
        }
        return;
    }
    Render();
}

void MainWindow::ActivateVideoBarControl(VideoPresenter* video, VideoBarHit hit,
                                         const VideoBarLayout& layout, int x, int y) {
    if (video == nullptr || hit == VideoBarHit::None) {
        return;
    }
    // 拖动型控件在按下时立即进入连续更新状态。
    if (hit == VideoBarHit::SeekBar) {
        videoHover_ = hit;
        videoPressed_ = hit;
        SetCapture(hwnd_);
        video->BeginSeek(ComputeVideoSeekRatio(layout, static_cast<float>(x)));
        return;
    }
    if (hit == VideoBarHit::VolumeSlider) {
        videoHover_ = hit;
        videoPressed_ = hit;
        videoDragStartVolume_ = video->Volume();
        SetVideoVolumePopup(true);
        SetCapture(hwnd_);
        volumeDragging_ = true;
        video->SetVolume(ComputeVideoVolumeRatio(layout, static_cast<float>(y)) * 100.0);
        if (video->Muted()) {
            video->SetMuted(false);
        }
        return;
    }

    // 离散按钮：按下仅进入 Pressed 并捕获，抬起仍命中同一目标时再执行；移出取消。
    videoHover_ = hit;
    videoPressed_ = hit;
    SetCapture(hwnd_);
}

void MainWindow::ExecuteVideoBarAction(VideoPresenter* video, VideoBarHit hit,
                                       const VideoBarLayout& layout, int x, int y) {
    if (video == nullptr || hit == VideoBarHit::None) {
        return;
    }
    switch (hit) {
        case VideoBarHit::Previous:
            SetVideoVolumePopup(false);
            speedPopup_ = false;
            speedHover_ = -1;
            if (mediaSession_) {
                mediaSession_->GoPrevious();
            }
            break;
        case VideoBarHit::Rewind:
            SeekVideoRelative(video, -5.0);
            break;
        case VideoBarHit::PlayButton:
            ToggleVideoPause(video);
            break;
        case VideoBarHit::Forward:
            SeekVideoRelative(video, 5.0);
            break;
        case VideoBarHit::Next:
            SetVideoVolumePopup(false);
            speedPopup_ = false;
            speedHover_ = -1;
            if (mediaSession_) {
                mediaSession_->GoNext();
            }
            break;
        case VideoBarHit::Volume:
            speedPopup_ = false;
            speedHover_ = -1;
            SetVideoVolumePopup(!volumePopup_);
            videoHover_ = VideoBarHit::None;
            videoHint_.Reset();
            break;
        case VideoBarHit::Speed:
            // 两个弹层互斥，避免叠放遮挡。
            SetVideoVolumePopup(false);
            speedHover_ = -1;
            speedPopup_ = !speedPopup_;
            videoHover_ = VideoBarHit::None;
            videoHint_.Reset();
            break;
        case VideoBarHit::SpeedOption: {
            const int index = HitTestVideoSpeedOption(layout, x, y);
            if (index >= 0) {
                const double speed = kVideoSpeedPresets[index];
                if (std::abs(video->Speed() - speed) > 0.001) {
                    video->SetSpeed(speed);
                    SetStatus(L"播放速度 " + FormatVideoSpeedLabel(speed), false);
                }
            }
            speedPopup_ = false;
            speedHover_ = -1;
            suppressVideoDblClk_ = true;
            break;
        }
        case VideoBarHit::Repeat:
            video->ToggleRepeat();
            StartVideoRepeatAnimation();
            break;
        case VideoBarHit::None:
        case VideoBarHit::SeekBar:
        case VideoBarHit::VolumeSlider:
            break;
    }
}

void MainWindow::ToggleVideoPause(VideoPresenter* video) {
    if (video == nullptr) {
        return;
    }
    const Stopwatch stopwatch;
    video->TogglePause();
    PerfRecordSample("pause_input_to_state_ms", stopwatch.ElapsedMs());
    pausePresentPending_ = true;
    pausePresentStopwatch_ = Stopwatch{};
}

void MainWindow::SeekVideoRelative(VideoPresenter* video, double seconds) {
    if (video == nullptr) {
        return;
    }
    video->SeekRelative(seconds);
    seekPresentPending_ = true;
    seekPresentStopwatch_ = Stopwatch{};
}

void MainWindow::EnsurePresentationClock() {
    if (!presentationClock_ || presentationClock_->running() || !servicesReady_) {
        return;
    }
    if (mediaSession_ && mediaSession_->VideoActive()) {
        presentationClock_->Start(renderer_.frame_latency_waitable());
        presentationClock_->RequestPresent(0, PresentationClock::Priority::Immediate);
    }
}

void MainWindow::SetStatus(std::wstring text, bool error) {
    status_.Set(std::move(text), error);
}

void MainWindow::RefitIfNeeded() {
    uint32_t width = 0;
    uint32_t height = 0;
    GetClientSize(hwnd_, width, height);
    viewState_.SetViewport(
        std::max(1.0f, static_cast<float>(width)),
        std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()), ViewportTop(),
        ContentMargin());
}

float MainWindow::ViewportTop() const {
    return TopBarHeight();
}

float MainWindow::ViewportBottomInset() const {
    return editController_ ? editController_->CropReservedPixels() : 0.0f;
}

float MainWindow::DpiScale() const {
    if (hwnd_ == nullptr) {
        return 1.0f;
    }
    return std::max(1.0f, static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f);
}

float MainWindow::TopBarHeight() const {
    return fullscreen_ ? 0.0f : kTitleBarHeightDip * dpiScale_;
}

float MainWindow::ContentMargin() const {
    return fullscreen_ ? 0.0f : 24.0f * dpiScale_;
}

void MainWindow::PromptOpenFile() {
    const std::optional<std::wstring> path = PromptOpenMediaFile(hwnd_);
    if (!path) {
        return;
    }
    OpenPath(*path);
}

}  // namespace mediapeek
