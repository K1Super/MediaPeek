#include "ui/main_window.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "app/app_messages.h"
#include "diagnostics/perf_log.h"
#include "platform/path_utils.h"
#include "shell/association.h"
#include "shell/file_dialog.h"
#include "shell/media_context_menu.h"
#include "ui/video_input.h"
#include "ui/video_layout.h"
#include "ui/video_presenter.h"
#include "ui/window_text.h"

namespace mediapeek {
namespace {

constexpr wchar_t kWindowClass[] = L"MediaPeek.MainWindow";
constexpr UINT_PTR kStatusTimerId = 1;
constexpr UINT kStatusDurationMs = 5000;

void GetClientSize(HWND hwnd, uint32_t& width, uint32_t& height) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    width = static_cast<uint32_t>(std::max(0L, rect.right - rect.left));
    height = static_cast<uint32_t>(std::max(0L, rect.bottom - rect.top));
}

}  // namespace

MainWindow::~MainWindow() {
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

    status_.Attach(hwnd_, kStatusTimerId, kStatusDurationMs, [this] { RequestRender(); });
    mediaSession_ = std::make_unique<MediaSession>(hwnd_, renderer_);
    mediaSession_->Initialize(
        [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
        [this] { RequestRender(); },
        [this](MediaSession::Event event) { OnSessionEvent(event); });

    uiRenderer_.Initialize(renderer_.d2d_context(), instance_);
    uiRenderer_.SetDpiScale(dpiScale_);
    servicesReady_ = true;

    DragAcceptFiles(hwnd_, TRUE);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    PerfLogEvent("window_visible", lifecycleStopwatch_.ElapsedMs());
    if (!initialPath.empty()) {
        OpenPath(initialPath);
    }
    return true;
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
            message == WM_SYSKEYDOWN) {
            return 0;
        }
    }

    if (mediaSession_ && mediaSession_->HandleMessage(message, wParam, lParam)) {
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
            return chrome_.HitTest(hwnd_, client, fullscreen_);
        }
        case WM_NCACTIVATE:
            chrome_.SetActive(wParam != FALSE);
            RequestRender();
            return TRUE;
        case WM_ACTIVATE:
            chrome_.SetActive(LOWORD(wParam) != WA_INACTIVE);
            RequestRender();
            break;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd_, &paint);
            Render();
            EndPaint(hwnd_, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE: {
            if (servicesReady_) {
                const uint32_t width = LOWORD(lParam);
                const uint32_t height = HIWORD(lParam);
                if (width > 0 && height > 0) {
                    renderer_.Resize(width, height);
                    viewState_.SetViewport(static_cast<float>(width), static_cast<float>(height),
                                           TopBarHeight(), ContentMargin());
                    RequestRender();
                }
            }
            return 0;
        }
        case WM_DPICHANGED: {
            dpiScale_ = static_cast<float>(HIWORD(wParam)) / 96.0f;
            chrome_.SetDpiScale(dpiScale_);
            uiRenderer_.SetDpiScale(dpiScale_);
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            uint32_t width = 0;
            uint32_t height = 0;
            GetClientSize(hwnd_, width, height);
            renderer_.Resize(width, height);
            viewState_.SetViewport(static_cast<float>(width), static_cast<float>(height),
                                   TopBarHeight(), ContentMargin());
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
            HandleWheel(delta, lParam);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            if (chrome_.OnLButtonDown(hwnd_, POINT{x, y}, fullscreen_, HasMedia())) {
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
                if (!IsOverVideoContent(y, clientHeight, dpiScale_)) {
                    const VideoBarHit hit =
                        HitTestVideoBar(x, y, clientWidth, clientHeight, dpiScale_);
                    if (hit == VideoBarHit::PlayButton) {
                        video->TogglePause();
                    } else if (hit == VideoBarHit::SeekBar) {
                        SetCapture(hwnd_);
                        video->BeginSeek(static_cast<float>(x), clientWidth, dpiScale_);
                    }
                    return 0;
                }
                video->TogglePause();
                return 0;
            }
            if (!viewState_.HasImage()) {
                return 0;
            }
            SetCapture(hwnd_);
            dragging_ = true;
            lastMouse_.x = x;
            lastMouse_.y = y;
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return 0;
        }
        case WM_MOUSEMOVE: {
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            if (!trackingMouseLeave_) {
                TRACKMOUSEEVENT track{};
                track.cbSize = sizeof(track);
                track.dwFlags = TME_LEAVE;
                track.hwndTrack = hwnd_;
                TrackMouseEvent(&track);
                trackingMouseLeave_ = true;
            }
            if (chrome_.UpdateHover(hwnd_, POINT{x, y}, fullscreen_)) {
                RequestRender();
            }

            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && video->Seeking()) {
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                video->UpdateSeek(static_cast<float>(x), clientWidth, dpiScale_, false);
                return 0;
            }
            if (!dragging_) {
                return 0;
            }
            viewState_.PanBy(static_cast<float>(x - lastMouse_.x),
                             static_cast<float>(y - lastMouse_.y));
            lastMouse_.x = x;
            lastMouse_.y = y;
            RequestRender();
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingMouseLeave_ = false;
            if (chrome_.OnMouseLeave()) {
                RequestRender();
            }
            return 0;
        case WM_LBUTTONUP: {
            ChromeButton action = ChromeButton::None;
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (chrome_.OnLButtonUp(hwnd_, point, fullscreen_, HasMedia(), action)) {
                if (action != ChromeButton::None) {
                    PerformChromeAction(action);
                }
                RequestRender();
                return 0;
            }
            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && video->Seeking()) {
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                video->EndSeek(static_cast<float>(GET_X_LPARAM(lParam)), clientWidth, dpiScale_);
                ReleaseCapture();
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return 0;
            }
            if (dragging_) {
                dragging_ = false;
                ReleaseCapture();
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (mediaSession_ && mediaSession_->VideoActive()) {
                uint32_t clientWidth = 0;
                uint32_t clientHeight = 0;
                GetClientSize(hwnd_, clientWidth, clientHeight);
                if (IsOverVideoContent(GET_Y_LPARAM(lParam), clientHeight, dpiScale_)) {
                    ToggleFullscreen();
                }
                return 0;
            }
            if (!viewState_.HasImage()) {
                return 0;
            }
            if (viewState_.IsFitMode()) {
                viewState_.SetActualSize();
            } else {
                viewState_.FitToViewport();
            }
            RequestRender();
            return 0;
        }
        case WM_CAPTURECHANGED: {
            chrome_.CancelPressed();
            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && video->Seeking()) {
                video->CancelSeek();
            }
            if (dragging_) {
                dragging_ = false;
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            }
            RequestRender();
            return 0;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT cursor{};
                GetCursorPos(&cursor);
                ScreenToClient(hwnd_, &cursor);
                if (chrome_.UpdateCursor(hwnd_, cursor, fullscreen_, HasMedia())) {
                    return TRUE;
                }
                VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
                if (video != nullptr && video->Active()) {
                    uint32_t clientWidth = 0;
                    uint32_t clientHeight = 0;
                    GetClientSize(hwnd_, clientWidth, clientHeight);
                    const bool overBar =
                        !IsOverVideoContent(cursor.y, clientHeight, dpiScale_);
                    const bool hand = overBar || video->Seeking();
                    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                SetCursor(LoadCursorW(nullptr, dragging_ ? IDC_SIZEALL : IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_KEYDOWN: {
            VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
            if (video != nullptr && video->Active()) {
                switch (wParam) {
                    case VK_SPACE:
                        video->TogglePause();
                        return 0;
                    case VK_LEFT:
                        video->SeekRelative(-5.0);
                        return 0;
                    case VK_RIGHT:
                        video->SeekRelative(5.0);
                        return 0;
                    case VK_UP:
                        video->ChangeVolume(5.0);
                        return 0;
                    case VK_DOWN:
                        video->ChangeVolume(-5.0);
                        return 0;
                    case 'M':
                        video->ToggleMute();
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
            switch (wParam) {
                case VK_LEFT:
                case VK_UP:
                case VK_PRIOR:
                    if (mediaSession_) {
                        mediaSession_->GoPrevious();
                    }
                    return 0;
                case VK_RIGHT:
                case VK_DOWN:
                case VK_NEXT:
                    if (mediaSession_) {
                        mediaSession_->GoNext();
                    }
                    return 0;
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
                case VK_OEM_PLUS:
                case VK_ADD:
                    ZoomBy(1.15f);
                    return 0;
                case VK_OEM_MINUS:
                case VK_SUBTRACT:
                    ZoomBy(1.0f / 1.15f);
                    return 0;
                case '0':
                    viewState_.FitToViewport();
                    RequestRender();
                    return 0;
                case '1':
                    viewState_.SetActualSize();
                    RequestRender();
                    return 0;
                case 'R':
                    viewState_.RotateClockwise();
                    RequestRender();
                    return 0;
                case 'O':
                    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                        PromptOpenFile(false);
                        return 0;
                    }
                    break;
                default:
                    break;
            }
            break;
        }
        case WM_SYSKEYDOWN: {
            if (wParam == VK_RETURN && (lParam & (1 << 29)) != 0) {
                ToggleFullscreen();
                return 0;
            }
            break;
        }
        case WM_CONTEXTMENU: {
            POINT screen{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (screen.x == -1 && screen.y == -1) {
                GetCursorPos(&screen);
            }
            const bool hasMedia = mediaSession_ && !mediaSession_->current_path().empty();
            switch (ShowMediaContextMenu(hwnd_, screen, hasMedia)) {
                case MediaContextCommand::OpenFile:
                    PromptOpenFile(false);
                    break;
                case MediaContextCommand::RevealInExplorer: {
                    std::wstring error;
                    if (mediaSession_ &&
                        !RevealInExplorer(mediaSession_->current_path(), error)) {
                        SetStatus(error, true);
                    }
                    break;
                }
                case MediaContextCommand::DefaultAppsSettings: {
                    std::wstring error;
                    if (!OpenDefaultAppsSettings(error)) {
                        SetStatus(error, true);
                    }
                    break;
                }
                case MediaContextCommand::DeleteCurrent:
                    if (mediaSession_) {
                        mediaSession_->DeleteCurrent(false);
                    }
                    break;
                case MediaContextCommand::None:
                    break;
            }
            return 0;
        }
        case WM_DROPFILES: {
            const auto drop = reinterpret_cast<HDROP>(wParam);
            const UINT length = DragQueryFileW(drop, 0, nullptr, 0);
            if (length > 0) {
                std::vector<wchar_t> path(static_cast<size_t>(length) + 1);
                if (DragQueryFileW(drop, 0, path.data(), static_cast<UINT>(path.size())) > 0) {
                    OpenPath(path.data());
                }
            }
            DragFinish(drop);
            return 0;
        }
        case WM_TIMER: {
            if (wParam == kStatusTimerId) {
                status_.OnTimer();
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
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

void MainWindow::OpenPath(const std::wstring& path) {
    if (mediaSession_) {
        mediaSession_->Open(path, true);
    }
}

void MainWindow::OnSessionEvent(MediaSession::Event event) {
    switch (event) {
        case MediaSession::Event::Opened:
        case MediaSession::Event::ContentCleared:
            viewState_ = ViewState{};
            UpdateTitle();
            RequestRender();
            break;
        case MediaSession::Event::ImageReady: {
            const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr;
            if (image != nullptr) {
                uint32_t width = 0;
                uint32_t height = 0;
                GetClientSize(hwnd_, width, height);
                viewState_.SetViewport(static_cast<float>(width), static_cast<float>(height),
                                       TopBarHeight(), ContentMargin());
                viewState_.SetImage(image->width, image->height);
            }
            UpdateTitle();
            RequestRender();
            break;
        }
        case MediaSession::Event::IndexReady:
        case MediaSession::Event::DeleteFinished:
            UpdateTitle();
            RequestRender();
            break;
    }
}

bool MainWindow::HasMedia() const {
    return mediaSession_ && !mediaSession_->current_path().empty();
}

void MainWindow::PerformChromeAction(ChromeButton button) {
    switch (button) {
        case ChromeButton::Delete:
            if (mediaSession_) {
                mediaSession_->DeleteCurrent(false);
            }
            break;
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

void MainWindow::HandleWheel(short delta, LPARAM lParam) {
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    if (ctrl) {
        wheelAccumulator_ = 0;
        if (video != nullptr && mediaSession_->VideoActive()) {
            video->ChangeVolume(static_cast<double>(delta) / 120.0 * 5.0);
            return;
        }
        if (!viewState_.HasImage()) {
            return;
        }
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &point);
        const float factor =
            static_cast<float>(std::pow(1.15, static_cast<double>(delta) / 120.0));
        viewState_.ZoomAt(static_cast<float>(point.x), static_cast<float>(point.y), factor);
        RequestRender();
        return;
    }

    if (!mediaSession_ || mediaSession_->current_path().empty()) {
        return;
    }
    if ((delta > 0 && wheelAccumulator_ < 0) || (delta < 0 && wheelAccumulator_ > 0)) {
        wheelAccumulator_ = 0;
    }
    wheelAccumulator_ += delta;
    while (wheelAccumulator_ >= WHEEL_DELTA) {
        wheelAccumulator_ -= WHEEL_DELTA;
        mediaSession_->GoPrevious();
    }
    while (wheelAccumulator_ <= -WHEEL_DELTA) {
        wheelAccumulator_ += WHEEL_DELTA;
        mediaSession_->GoNext();
    }
}

void MainWindow::ZoomBy(float factor) {
    if (!viewState_.HasImage()) {
        return;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    GetClientSize(hwnd_, width, height);
    const float centerX = static_cast<float>(width) * 0.5f;
    const float centerY = TopBarHeight() + (static_cast<float>(height) - TopBarHeight()) * 0.5f;
    viewState_.ZoomAt(centerX, centerY, factor);
    RequestRender();
}

float MainWindow::VideoBarHeight() const {
    return (mediaSession_ && mediaSession_->VideoActive()) ? kVideoBarHeightDip * dpiScale_
                                                          : 0.0f;
}

void MainWindow::Render() {
    if (!servicesReady_ || hwnd_ == nullptr) {
        return;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    GetClientSize(hwnd_, width, height);
    if (width == 0 || height == 0) {
        return;
    }

    VideoPresenter* video = mediaSession_ ? mediaSession_->video() : nullptr;
    const bool videoActive = video != nullptr && video->Active();
    if (videoActive) {
        video->PrepareFrame(width, height, static_cast<uint32_t>(TopBarHeight()));
    }

    if (!renderer_.BeginFrame()) {
        HandleDeviceLost();
        return;
    }

    if (videoActive) {
        video->Draw(renderer_, TopBarHeight());
    } else if (const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr) {
        viewState_.SetViewport(static_cast<float>(width), static_cast<float>(height),
                               TopBarHeight(), ContentMargin());
        renderer_.DrawImage(*image, viewState_.Transform());
    }

    ChromePaintState chrome;
    chrome.width = static_cast<float>(width);
    chrome.height = static_cast<float>(height);
    chrome.dpiScale = dpiScale_;
    chrome.active = chrome_.active();
    chrome.maximized = IsZoomed(hwnd_) != FALSE;
    chrome.fullscreen = fullscreen_;
    chrome.hasMedia = mediaSession_ && !mediaSession_->current_path().empty();
    chrome.videoActive = videoActive;
    chrome.title = chrome.hasMedia ? GetFileName(mediaSession_->current_path()) : L"MediaPeek";
    chrome.meta = MetaText();
    chrome.status = status_.text();
    chrome.statusError = status_.error();
    chrome.bottomInset = VideoBarHeight();
    chrome.hovered = chrome_.hovered();
    chrome.pressed = chrome_.pressed();
    if (videoActive) {
        const VideoPresenter::PlaybackState playback = video->GetPlaybackState();
        chrome.paused = playback.paused;
        chrome.position = playback.position;
        chrome.duration = playback.duration;
        chrome.timeText = playback.timeText;
    }
    uiRenderer_.DrawChrome(chrome);

    if (!renderer_.EndFrame()) {
        HandleDeviceLost();
    } else {
        if (!firstPresentLogged_) {
            firstPresentLogged_ = true;
            PerfLogEvent("first_present", lifecycleStopwatch_.ElapsedMs());
        }
        if (videoActive) {
            video->ReportSwap();
        }
    }
}

void MainWindow::RequestRender() {
    if (hwnd_ != nullptr) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::UpdateTitle() {
    if (hwnd_ == nullptr) {
        return;
    }
    const std::wstring path = mediaSession_ ? mediaSession_->current_path() : std::wstring();
    const std::wstring title = BuildWindowTitle(path);
    SetWindowTextW(hwnd_, title.c_str());
}

void MainWindow::SetStatus(std::wstring text, bool error) {
    status_.Set(std::move(text), error);
}

void MainWindow::RefitIfNeeded() {
    uint32_t width = 0;
    uint32_t height = 0;
    GetClientSize(hwnd_, width, height);
    viewState_.SetViewport(static_cast<float>(width), static_cast<float>(height), TopBarHeight(),
                           ContentMargin());
}

void MainWindow::ToggleFullscreen() {
    if (fullscreen_) {
        ExitFullscreen();
    } else {
        EnterFullscreen();
    }
}

void MainWindow::EnterFullscreen() {
    WindowChrome::EnterFullscreen(hwnd_, savedWindowRect_, savedStyle_, fullscreen_);
    chrome_.ResetHover();
    chrome_.CancelPressed();
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    RefitIfNeeded();
    RequestRender();
}

void MainWindow::ExitFullscreen() {
    if (!fullscreen_) {
        return;
    }
    WindowChrome::ExitFullscreen(hwnd_, savedWindowRect_, savedStyle_, fullscreen_);
    RefitIfNeeded();
    RequestRender();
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

std::wstring MainWindow::MetaText() const {
    const FolderIndex* index = mediaSession_ ? mediaSession_->index() : nullptr;
    const bool targetFound = index != nullptr && index->TargetFound();
    return BuildMetaText(targetFound, targetFound ? index->VisibleOrdinal() : 0,
                         targetFound ? index->VisibleCount() : 0,
                         mediaSession_ && mediaSession_->VideoActive(),
                         viewState_.HasImage(), viewState_.Zoom());
}

void MainWindow::HandleDeviceLost() {
    if (!renderer_.IsDeviceLost()) {
        SetStatus(L"渲染器未就绪", true);
        return;
    }
    SetStatus(L"图形设备已重置，正在恢复", true);
    uint32_t width = 0;
    uint32_t height = 0;
    GetClientSize(hwnd_, width, height);
    if (mediaSession_) {
        mediaSession_->PrepareForDeviceReset();
    }
    uiRenderer_.Shutdown();
    renderer_.Shutdown();
    if (renderer_.Initialize(hwnd_, width, height)) {
        uiRenderer_.Initialize(renderer_.d2d_context(), instance_);
        uiRenderer_.SetDpiScale(dpiScale_);
        if (mediaSession_) {
            mediaSession_->ReloadAfterDeviceReset();
        }
    }
    RequestRender();
}

void MainWindow::PromptOpenFile(bool closeOnCancel) {
    const std::optional<std::wstring> path = PromptOpenMediaFile(hwnd_);
    if (!path) {
        if (closeOnCancel) {
            PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
        return;
    }
    OpenPath(*path);
}

}  // namespace mediapeek
