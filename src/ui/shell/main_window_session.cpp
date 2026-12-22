#include "ui/shell/main_window.h"

#include <windowsx.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "domain/audio/audio_format.h"
#include "playback/audio/audio_output.h"
#include "playback/audio/mpv_audio_engine.h"
#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/video_switch_trace.h"
#include "foundation/platform/media_keys.h"
#include "foundation/platform/path_utils.h"
#include "foundation/shell/association_registry_win32.h"
#include "foundation/shell/default_player.h"
#include "foundation/shell/file_dialog.h"
#include "presentation/design/window_text.h"

namespace mediapeek {
namespace {

void ClientSize(HWND hwnd, uint32_t& width, uint32_t& height) {
    RECT client{};
    GetClientRect(hwnd, &client);
    width = static_cast<uint32_t>(client.right - client.left);
    height = static_cast<uint32_t>(client.bottom - client.top);
}

// 目录打开策略：含音频即按专辑打开（同目录 cover 图不影响判断）；
// 纯图片/视频目录保持既有浏览行为。
bool DirectoryHasAudio(const std::wstring& directory) {
    std::wstring pattern = directory;
    if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') {
        pattern.push_back(L'\\');
    }
    pattern.push_back(L'*');
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                    FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool found = false;
    for (;;) {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
            (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == 0 &&
            ClassifyMediaExtension(data.cFileName) == MediaKind::Audio) {
            found = true;
            break;
        }
        if (!FindNextFileW(handle, &data)) {
            break;
        }
    }
    FindClose(handle);
    return found;
}

}  // namespace

void MainWindow::OpenPath(const std::wstring& path) {
    if (audioSession_ &&
        (audioSession_->state() == AudioPlaybackState::Deleting ||
         audioSession_->state() == AudioPlaybackState::AwaitingDeleteConfirm)) {
        SetStatus(L"正在删除，请稍候", false);
        return;
    }
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kVideoNavigationTimerId);
    }
    videoNavigation_.Clear();
    const std::wstring normalized = NormalizePath(path);
    if (normalized.empty()) {
        SetStatus(L"路径无效", true);
        return;
    }
    if (IsDirectory(normalized)) {
        if (DirectoryHasAudio(normalized)) {
            EnterAudioFolder(normalized);
            return;
        }
        if (mediaSession_) {
            mediaSession_->Open(normalized, true);
        }
        return;
    }
    if (ClassifyMediaExtension(normalized) == MediaKind::Audio) {
        EnterAudioPath(normalized);
        return;
    }
    if (mediaSession_) {
        mediaSession_->Open(normalized, true);
    }
}

void MainWindow::EnterAudioPath(const std::wstring& path) {
    if (audioSession_ &&
        (audioSession_->state() == AudioPlaybackState::Deleting ||
         audioSession_->state() == AudioPlaybackState::AwaitingDeleteConfirm)) {
        SetStatus(L"正在删除，请稍候", false);
        return;
    }
    const auto action = [this, path] {
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, kVideoNavigationTimerId);
        }
        videoNavigation_.Clear();
        CloseContextMenu();
        ClosePropertyPanel();
        CloseVideoPopups();
        if (mediaSession_) {
            mediaSession_->Clear();
        }
        contentMode_ = ContentMode::Audio;
        if (audioSession_) {
            audioSession_->OpenPath(path);
        }
        RefreshDefaultPlayerStatus(false);
        UpdateAudioProgressTimer();
        UpdateTitle();
        RequestRender();
    };
    if (editController_ && !editController_->CanLeave(action)) {
        return;
    }
    if (videoEditController_ && !videoEditController_->CanLeave(action)) {
        return;
    }
    action();
}

void MainWindow::EnterAudioFolder(const std::wstring& folder) {
    if (audioSession_ &&
        (audioSession_->state() == AudioPlaybackState::Deleting ||
         audioSession_->state() == AudioPlaybackState::AwaitingDeleteConfirm)) {
        SetStatus(L"正在删除，请稍候", false);
        return;
    }
    const auto action = [this, folder] {
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, kVideoNavigationTimerId);
        }
        videoNavigation_.Clear();
        CloseContextMenu();
        ClosePropertyPanel();
        CloseVideoPopups();
        if (mediaSession_) {
            mediaSession_->Clear();
        }
        contentMode_ = ContentMode::Audio;
        if (audioSession_) {
            audioSession_->OpenDirectory(folder);
        }
        RefreshDefaultPlayerStatus(false);
        UpdateAudioProgressTimer();
        UpdateTitle();
        RequestRender();
    };
    if (editController_ && !editController_->CanLeave(action)) {
        return;
    }
    if (videoEditController_ && !videoEditController_->CanLeave(action)) {
        return;
    }
    action();
}

void MainWindow::OpenAudioFolder() {
    const std::optional<std::wstring> folder = PromptOpenFolder(hwnd_);
    if (folder) {
        EnterAudioFolder(*folder);
    }
}

void MainWindow::ReturnToAudio() {
    if (!audioSession_ || !audioSession_->has_track()) {
        return;
    }
    const auto action = [this] {
        CloseContextMenu();
        ClosePropertyPanel();
        CloseVideoPopups();
        if (mediaSession_) {
            mediaSession_->Clear();
        }
        contentMode_ = ContentMode::Audio;
        RefreshDefaultPlayerStatus(false);
        UpdateAudioProgressTimer();
        UpdateTitle();
        RequestRender();
    };
    if (editController_ && !editController_->CanLeave(action)) {
        return;
    }
    if (videoEditController_ && !videoEditController_->CanLeave(action)) {
        return;
    }
    action();
}

void MainWindow::OnAudioSessionEvent(AudioSession::Event event) {
    switch (event) {
        case AudioSession::Event::StateChanged:
            if (audioController_) {
                audioController_->OnSessionChanged();
            }
            UpdateSystemMediaControls();
            UpdateAudioProgressTimer();
            UpdateTitle();
            RequestRender();
            break;
        case AudioSession::Event::TrackChanged:
            // 曲目已切换，只有音频模式下的属性面板旧字段失去上下文。
            if (AudioModeActive()) {
                ClosePropertyPanel();
            }
            if (audioController_) {
                audioController_->OnSessionChanged();
            }
            UpdateSystemMediaControls();
            UpdateAudioProgressTimer();
            UpdateTitle();
            RequestRender();
            break;
        case AudioSession::Event::QueueChanged:
            if (audioController_) {
                audioController_->OnSessionChanged();
            }
            UpdateAudioProgressTimer();
            RequestRender();
            break;
        case AudioSession::Event::DeleteConfirmRequested:
            ShowAudioDeleteConfirm();
            break;
        case AudioSession::Event::CoverInvalidated:
            audioCoverBitmap_.reset();
            audioCoverBytes_.clear();
            audioCoverBytesSerial_ = 0;
            RequestRender();
            break;
    }
}

void MainWindow::OnAudioCoverReady(std::unique_ptr<CoverResult> result) {
    if (!result || !audioSession_ || !audioSession_->AcceptsCover(result->serial)) {
        return;
    }
    audioCoverBitmap_.reset();
    audioCoverBytes_.clear();
    audioCoverBytesSerial_ = 0;
    if (result->image) {
        std::wstring error;
        audioCoverBitmap_ = renderer_.CreateImageBitmap(*result->image, error);
        if (audioCoverBitmap_) {
            audioCoverBytes_ = std::move(result->encoded);
            audioCoverBytesSerial_ = result->serial;
        }
    }
    RequestRender();
}

void MainWindow::UpdateAudioProgressTimer() {
    if (hwnd_ == nullptr) {
        return;
    }
    const bool deleting =
        audioSession_ && audioSession_->state() == AudioPlaybackState::Deleting;
    const bool pendingDelete = audioSession_ && audioSession_->has_pending_delete();
    // 会话 Tick 与 SMTC 时间线更新不依赖当前内容模式或窗口可见性。
    const bool shouldRun =
        audioSession_ &&
        (audioSession_->playing() || audioSession_->loading() || deleting || pendingDelete);
    if (shouldRun && !audioProgressTimerRunning_) {
        SetTimer(hwnd_, kAudioProgressTimerId, kAudioProgressMs, nullptr);
        audioProgressTimerRunning_ = true;
    } else if (!shouldRun && audioProgressTimerRunning_) {
        KillTimer(hwnd_, kAudioProgressTimerId);
        audioProgressTimerRunning_ = false;
    }
}

void MainWindow::ShowAudioDeleteConfirm() {
    if (!audioSession_) {
        return;
    }
    if (modalDialog_ && modalDialog_->active()) {
        return;
    }
    DialogRequest request;
    request.message = L"永久删除这首音乐？";
    request.detail = L"该操作不可撤销，删除后无法恢复。";
    request.buttons = {{L"取消", DialogButtonStyle::Secondary},
                       {L"永久删除", DialogButtonStyle::Danger}};
    request.defaultButton = 0;
    request.cancelButton = 0;
    const bool shown = ShowModalDialog(request, [this](int result) {
        if (audioSession_) {
            audioSession_->ConfirmPermanentDelete(result == 1);
        }
    });
    if (!shown) {
        audioSession_->ConfirmPermanentDelete(false);
    }
}

std::wstring MainWindow::AudioIndexText() const {
    if (!audioSession_) {
        return {};
    }
    const size_t total = audioSession_->visible_count();
    if (total <= 1) {
        return {};
    }
    const size_t ordinal = audioSession_->visible_ordinal();
    if (ordinal == 0) {
        return {};
    }
    return std::to_wstring(ordinal) + L" / " + std::to_wstring(total);
}

std::wstring MainWindow::AudioTitleText() const {
    if (!audioSession_) {
        return {};
    }
    const AudioTrackInfo* track = audioSession_->current_track();
    return track != nullptr ? AudioDisplayTitle(*track) : std::wstring();
}

std::wstring MainWindow::FocusedMediaPath() const {
    if (AudioModeActive() && audioSession_ && audioSession_->has_track()) {
        return audioSession_->current_path();
    }
    return mediaSession_ ? mediaSession_->current_path() : std::wstring();
}

bool MainWindow::HandleAudioServiceMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (audioSession_ && audioSession_->HandleMessage(message, wParam, lParam)) {
        return true;
    }
    if (message == WM_APP_AUDIO_COVER_READY) {
        OnAudioCoverReady(std::unique_ptr<CoverResult>(
            reinterpret_cast<CoverResult*>(lParam)));
        return true;
    }
    return false;
}

bool MainWindow::HandleAudioTimer(UINT_PTR timerId) {
    if (timerId == kAudioProgressTimerId) {
        if (audioSession_) {
            audioSession_->Tick();
        }
        const ULONGLONG now = GetTickCount64();
        if (lastSystemMediaUpdateMs_ == 0 ||
            now - lastSystemMediaUpdateMs_ >= 1000) {
            UpdateSystemMediaControls();
        }
        if (AudioModeActive() && IsWindowVisible(hwnd_) != FALSE &&
            IsIconic(hwnd_) == FALSE) {
            RequestRender();
        }
        return true;
    }
    return audioController_ && audioController_->HandleTimer(timerId);
}

void MainWindow::InitializeAudio() {
    // 音频域：会话持有无渲染 mpv 核心，扫描/封面/删除各自独立线程与服务。
    audioSession_ = std::make_unique<AudioSession>(
        hwnd_, std::make_unique<MpvAudioEngine>(hwnd_, WM_APP_AUDIO_ENGINE_EVENT));
    audioSession_->Initialize(
        [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
        [this](AudioSession::Event event) { OnAudioSessionEvent(event); });
    audioScan_ = std::make_unique<AudioScan>(hwnd_);
    audioSession_->SetScanRequest(
        [this](const std::wstring& directory, const std::wstring& targetPath,
               uint64_t generation) {
            if (audioScan_) {
                audioScan_->Request(directory, targetPath, generation);
            }
        });
    audioCoverCache_ = std::make_unique<CoverCache>(hwnd_, WM_APP_AUDIO_COVER_READY);
    audioSession_->SetCoverRequest([this](const std::wstring& path, uint64_t serial) {
        if (audioCoverCache_) {
            audioCoverCache_->RequestFile(path, serial);
        }
    });
    audioDeleteService_ =
        std::make_unique<DeleteService>(hwnd_, WM_APP_AUDIO_DELETE_RESULT);
    audioSession_->SetDeleteRequest([this](uint64_t token, const std::wstring& path,
                                           bool permanent) {
        if (audioDeleteService_) {
            audioDeleteService_->Delete(token, path,
                                        permanent ? DeleteMode::Permanent : DeleteMode::Auto);
        }
    });
    audioSession_->SetOutputProbe([] { return HasAudioOutputDevice(); });
    audioController_ = std::make_unique<AudioController>(hwnd_, *audioSession_);
    audioController_->Initialize(
        [this] { RequestRender(); }, [this] { OpenAudioFolder(); },
        [this] { ToggleFullscreen(); }, [this] { OpenDefaultPlayerGuide(); });
    systemMediaControls_ = std::make_unique<SystemMediaControls>();
    systemMediaControls_->Initialize(hwnd_, WM_APP_MEDIA_KEY);
    audioRenderer_ = std::make_unique<AudioRenderer>();
    if (!audioRenderer_->Initialize(renderer_.d2d_context(), instance_)) {
        audioRenderer_.reset();
    } else {
        audioRenderer_->SetDpiScale(dpiScale_);
    }
}

void MainWindow::ShutdownAudio() {
    audioController_.reset();
    if (systemMediaControls_) {
        systemMediaControls_->Shutdown();
        systemMediaControls_.reset();
    }
    if (audioSession_) {
        audioSession_->Shutdown();
    }
    if (audioCoverCache_) {
        if (!audioCoverCache_->Shutdown()) {
            audioCoverCache_.release();
        } else {
            audioCoverCache_.reset();
        }
    }
    if (audioScan_) {
        if (!audioScan_->Shutdown()) {
            audioScan_.release();
        } else {
            audioScan_.reset();
        }
    }
    if (audioDeleteService_) {
        audioDeleteService_->Shutdown();
        if (audioDeleteService_->abandoned()) {
            audioDeleteService_.release();
        } else {
            audioDeleteService_.reset();
        }
    }
    audioSession_.reset();
    audioCoverBitmap_.reset();
    if (audioRenderer_) {
        audioRenderer_->Shutdown();
        audioRenderer_.reset();
    }
}

bool MainWindow::AudioChipHitTest(POINT client) const {
    if (AudioModeActive() || fullscreen_ || !audioSession_ ||
        !audioSession_->has_track() || hwnd_ == nullptr) {
        return false;
    }
    RECT rect{};
    GetClientRect(hwnd_, &rect);
    const float width = static_cast<float>(rect.right - rect.left);
    const bool compact = width < kNowPlayingChipCompactBreakpointDip * dpiScale_;
    const D2D1_RECT_F chip = ComputeNowPlayingChipRect(width, dpiScale_, compact);
    return static_cast<float>(client.x) >= chip.left &&
           static_cast<float>(client.x) < chip.right &&
           static_cast<float>(client.y) >= chip.top &&
           static_cast<float>(client.y) < chip.bottom;
}

void MainWindow::OnSessionEvent(MediaSession::Event event) {
    switch (event) {
        case MediaSession::Event::Opened:
        case MediaSession::Event::ContentCleared: {
            if (event == MediaSession::Event::Opened) {
                contentMode_ = (mediaSession_ && mediaSession_->CurrentIsVideo())
                                   ? ContentMode::Video
                                   : ContentMode::Photo;
                if (contentMode_ == ContentMode::Video && audioSession_) {
                    // 打开视频时暂停音乐；打开图片不打断音乐。
                    audioSession_->PauseForVideo();
                }
                if (audioController_) {
                    audioController_->LeaveAudioMode();
                }
                audioPlayModeCounterSeeded_ = false;
                audioPlayModeCounterPending_ = false;
                UpdateAudioProgressTimer();
            }
            ClosePropertyPanel();
            CloseVideoPopups();
            // 媒体已切换，循环开关的弹跳进度不跨文件延续。
            videoRepeatAnimating_ = false;
            videoRepeatAnim_ = 1.0f;
            // 媒体已切换，未决的关闭确认失去上下文，按取消收起。
            if (modalDialog_ && modalDialog_->active()) {
                modalDialog_->End();
                modalResultHandler_ = nullptr;
            }
            // 媒体已切换，重新计入图形异常统计，避免旧文件的历史影响新文件。
            lastLostMediaPath_.clear();
            sameMediaLossCount_ = 0;
            if (editController_) {
                editController_->OnMediaOpened();
            }
            if (mediaSession_ && mediaSession_->CurrentIsVideo()) {
                ShowVideoBar();
            } else {
                HideVideoBar();
            }
            viewState_ = ViewState{};
            if (videoEditController_) {
                if (mediaSession_ && mediaSession_->CurrentIsVideo()) {
                    videoEditController_->OnMediaOpened();
                } else {
                    videoEditController_->OnMediaCleared();
                }
            }
            UpdateTitle();
            VideoSwitchTrace::Mark("title");
            RequestRender();
            break;
        }
        case MediaSession::Event::ImageReady: {
            const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr;
            if (image != nullptr) {
                uint32_t width = 0;
                uint32_t height = 0;
                ClientSize(hwnd_, width, height);
                viewState_.SetViewport(
                    std::max(1.0f, static_cast<float>(width)),
                    std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
                    ViewportTop(), ContentMargin());
                viewState_.SetImage(image->width, image->height);
            }
            if (editController_) {
                editController_->OnImageReady();
            }
            UpdateTitle();
            RequestRender();
            break;
        }
        case MediaSession::Event::ImageReloaded: {
            const ImageBitmap* image = mediaSession_ ? mediaSession_->image() : nullptr;
            if (image != nullptr) {
                uint32_t width = 0;
                uint32_t height = 0;
                ClientSize(hwnd_, width, height);
                viewState_.SetViewport(
                    std::max(1.0f, static_cast<float>(width)),
                    std::max(1.0f, static_cast<float>(height) - ViewportBottomInset()),
                    ViewportTop(), ContentMargin());
                viewState_.SetContentSize(image->width, image->height);
            }
            if (editController_) {
                editController_->OnImageReloaded();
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

bool MainWindow::InitializeEditController() {
    if (!mediaSession_) {
        return false;
    }
    editController_ = std::make_unique<EditController>(hwnd_, *mediaSession_, viewState_);
    if (!editController_->Initialize(
            instance_, renderer_.d2d_context(), [this] { RequestRender(); },
            [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
            [this](DialogRequest request, std::function<void(int)> onResult) {
                return ShowModalDialog(std::move(request), std::move(onResult));
            },
            [this] {
                if (mediaSession_) {
                    mediaSession_->ReloadCurrentSilently();
                }
            })) {
        editController_.reset();
        return false;
    }
    editController_->SetDpiScale(dpiScale_);
    mediaSession_->SetNavigationGuard([this](MediaSession::NavigationAction proceed) {
        if (editController_ && !editController_->CanLeave(proceed)) {
            return false;
        }
        if (videoEditController_ && !videoEditController_->CanLeave(proceed)) {
            return false;
        }
        return true;
    });
    return true;
}

void MainWindow::ShutdownEditController() {
    if (editController_) {
        editController_->Shutdown();
        editController_.reset();
    }
}

bool MainWindow::InitializeVideoEditController() {
    if (!mediaSession_) {
        return false;
    }
    videoEditController_ = std::make_unique<VideoEditController>(hwnd_, *mediaSession_);
    if (!videoEditController_->Initialize(
            renderer_.d2d_context(), [this] { RequestRender(); },
            [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
            [this](DialogRequest request, std::function<void(int)> onResult) {
                return ShowModalDialog(std::move(request), std::move(onResult));
            })) {
        videoEditController_.reset();
        return false;
    }
    videoEditController_->SetDpiScale(dpiScale_);
    return true;
}

void MainWindow::ShutdownVideoEditController() {
    if (videoEditController_) {
        videoEditController_->Shutdown();
        videoEditController_.reset();
    }
}

bool MainWindow::HandleAudioMediaMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const bool videoActive =
        mediaSession_ && (mediaSession_->VideoActive() || mediaSession_->CurrentIsVideo());
    if (message == WM_APP_MEDIA_KEY) {
        if (!videoActive) {
            ApplyMediaKeyCommand(static_cast<int>(wParam));
        }
        return true;
    }
    if (message != WM_APPCOMMAND) {
        return false;
    }
    const int command = GET_APPCOMMAND_LPARAM(lParam);
    if (videoActive || !audioSession_ || !audioSession_->has_track() ||
        audioSession_->state() == AudioPlaybackState::Deleting ||
        audioSession_->state() == AudioPlaybackState::AwaitingDeleteConfirm) {
        return false;
    }
    switch (command) {
        case APPCOMMAND_MEDIA_PLAY_PAUSE:
            audioSession_->TogglePlayPause();
            return true;
        case APPCOMMAND_MEDIA_PLAY:
            ApplyMediaKeyCommand(static_cast<int>(MediaKeyCommand::Play));
            return true;
        case APPCOMMAND_MEDIA_PAUSE:
            ApplyMediaKeyCommand(static_cast<int>(MediaKeyCommand::Pause));
            return true;
        case APPCOMMAND_MEDIA_NEXTTRACK:
            audioSession_->Next();
            return true;
        case APPCOMMAND_MEDIA_PREVIOUSTRACK:
            audioSession_->Previous();
            return true;
        case APPCOMMAND_MEDIA_STOP:
            audioSession_->StopPlayback();
            return true;
        default:
            return false;
    }
}

void MainWindow::UpdateTitle() {
    if (hwnd_ == nullptr) {
        return;
    }
    if (AudioModeActive()) {
        std::wstring artist;
        if (audioSession_ && audioSession_->current_track() != nullptr) {
            artist = audioSession_->current_track()->tags.artist;
        }
        SetWindowTextW(hwnd_, BuildTrackWindowTitle(AudioTitleText(), artist).c_str());
        return;
    }
    const std::wstring path = mediaSession_ ? mediaSession_->current_path() : std::wstring();
    const std::wstring title = BuildWindowTitle(path);
    SetWindowTextW(hwnd_, title.c_str());
}

void MainWindow::UpdateSystemMediaControls() {
    if (!systemMediaControls_ || !systemMediaControls_->available()) {
        return;
    }
    if (!audioSession_ || !audioSession_->has_track()) {
        systemMediaControls_->Clear();
        return;
    }
    const AudioTrackInfo* track = audioSession_->current_track();
    if (track == nullptr) {
        systemMediaControls_->Clear();
        return;
    }
    const AudioPlaybackState state = audioSession_->state();
    const bool playing = state == AudioPlaybackState::Playing;
    const bool paused = state == AudioPlaybackState::Paused;
    systemMediaControls_->Update(
        AudioDisplayTitle(*track), track->tags.artist, track->tags.album,
        track->durationSeconds, audioSession_->position(), playing, paused);
    lastSystemMediaUpdateMs_ = GetTickCount64();
}

void MainWindow::ApplyMediaKeyCommand(int command) {
    if (!audioSession_ || !audioSession_->has_track()) {
        return;
    }
    if (mediaSession_ && (mediaSession_->VideoActive() || mediaSession_->CurrentIsVideo())) {
        return;
    }
    const AudioPlaybackState state = audioSession_->state();
    if (state == AudioPlaybackState::Deleting ||
        state == AudioPlaybackState::AwaitingDeleteConfirm) {
        return;
    }
    switch (static_cast<MediaKeyCommand>(command)) {
        case MediaKeyCommand::PlayPause:
            audioSession_->TogglePlayPause();
            break;
        case MediaKeyCommand::Play:
            audioSession_->Play();
            break;
        case MediaKeyCommand::Pause:
            audioSession_->Pause();
            break;
        case MediaKeyCommand::Next:
            audioSession_->Next();
            break;
        case MediaKeyCommand::Previous:
            audioSession_->Previous();
            break;
        case MediaKeyCommand::Stop:
            audioSession_->StopPlayback();
            break;
    }
}

void MainWindow::RefreshDefaultPlayerStatus(bool allowToast, bool force) {
    const ULONGLONG now = GetTickCount64();
    if (!force && defaultPlayerLastCheckMs_ != 0 &&
        now - defaultPlayerLastCheckMs_ < 1000) {
        return;
    }
    defaultPlayerLastCheckMs_ = now;
    Win32AssociationRegistry registry;
    std::vector<std::wstring> extensions;
    for (const std::wstring_view extension : AudioExtensions()) {
        extensions.emplace_back(extension);
    }
    const DefaultPlayerState state = QueryDefaultPlayerState(registry, extensions);
    const bool ours = state == DefaultPlayerState::Ours;
    const bool hadCheck = defaultPlayerChecked_;
    const bool wasOurs = defaultPlayerOurs_;
    defaultPlayerChecked_ = true;
    defaultPlayerOurs_ = ours;
    if (audioController_) {
        audioController_->SetDefaultPlayerPrompt(!ours);
    }
    if (hadCheck && ours && !wasOurs && allowToast) {
        SetStatus(L"已设为默认播放器", false);
    }
    if (hadCheck && ours != wasOurs) {
        RequestRender();
    }
}

void MainWindow::OpenDefaultPlayerGuide() {
    const std::wstring currentPath =
        audioSession_ ? audioSession_->current_path() : std::wstring();
    std::wstring error;
    if (!LaunchDefaultPlayerGuide(hwnd_, currentPath, L".flac", error)) {
        SetStatus(error, true);
        return;
    }
    RefreshDefaultPlayerStatus(true, true);
}

}  // namespace mediapeek
