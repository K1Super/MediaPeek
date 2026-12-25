#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#include "domain/audio/audio_format.h"
#include "foundation/messages/app_messages.h"
#include "foundation/platform/path_utils.h"
#include "foundation/shell/association.h"
#include "presentation/design/edit_overlay_layout.h"
#include "ui/shell/main_window.h"
#include "ui/session/media_session.h"
#include "ui/video_edit/video_edit_controller.h"
#include "ui/video/video_presenter.h"

namespace mediapeek {
namespace {

bool CopyTextToClipboard(HWND owner, const std::wstring& text, std::wstring& error) {
    if (!OpenClipboard(owner)) {
        error = L"无法访问剪贴板";
        return false;
    }
    bool copied = false;
    if (EmptyClipboard()) {
        const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (memory != nullptr) {
            void* target = GlobalLock(memory);
            if (target != nullptr) {
                std::memcpy(target, text.c_str(), bytes);
                GlobalUnlock(memory);
                if (SetClipboardData(CF_UNICODETEXT, memory) != nullptr) {
                    copied = true;
                    memory = nullptr;  // 数据所有权已转交剪贴板。
                }
            }
            if (memory != nullptr) {
                GlobalFree(memory);
            }
        }
    }
    CloseClipboard();
    if (!copied) {
        error = L"无法写入剪贴板";
    }
    return copied;
}

bool CopyFileToClipboard(HWND owner, const std::wstring& path, std::wstring& error) {
    const size_t pathBytes = (path.size() + 1) * sizeof(wchar_t);
    const size_t totalBytes = sizeof(DROPFILES) + pathBytes + sizeof(wchar_t);
    if (!OpenClipboard(owner)) {
        error = L"无法访问剪贴板";
        return false;
    }
    bool copied = false;
    if (EmptyClipboard()) {
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, totalBytes);
        if (memory != nullptr) {
            auto* drop = static_cast<DROPFILES*>(GlobalLock(memory));
            if (drop != nullptr) {
                drop->pFiles = sizeof(DROPFILES);
                drop->fWide = TRUE;
                std::memcpy(reinterpret_cast<BYTE*>(drop) + sizeof(DROPFILES), path.c_str(),
                            pathBytes);
                GlobalUnlock(memory);
                if (SetClipboardData(CF_HDROP, memory) != nullptr) {
                    copied = true;
                    memory = nullptr;  // 数据所有权已转交剪贴板。
                }
            }
            if (memory != nullptr) {
                GlobalFree(memory);
            }
        }
    }
    CloseClipboard();
    if (!copied) {
        error = L"无法写入剪贴板";
    }
    return copied;
}

bool OpenWithDefaultApplication(HWND owner, const std::wstring& path, std::wstring& error) {
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    // 在 UI 线程调用时同步等待 DDE 会话结束，避免返回后提前释放字符串。
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.hwnd = owner;
    info.lpVerb = L"open";
    info.lpFile = path.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) {
        error = L"无法用系统默认应用打开该文件";
        return false;
    }
    return true;
}

std::wstring FormatFileSize(uint64_t bytes) {
    constexpr double kUnit = 1024.0;
    wchar_t buffer[64]{};
    if (bytes < static_cast<uint64_t>(kUnit)) {
        swprintf(buffer, std::size(buffer), L"%llu B",
                 static_cast<unsigned long long>(bytes));
    } else if (bytes < static_cast<uint64_t>(kUnit * kUnit)) {
        swprintf(buffer, std::size(buffer), L"%.1f KB", static_cast<double>(bytes) / kUnit);
    } else if (bytes < static_cast<uint64_t>(kUnit * kUnit * kUnit)) {
        swprintf(buffer, std::size(buffer), L"%.1f MB",
                 static_cast<double>(bytes) / (kUnit * kUnit));
    } else {
        swprintf(buffer, std::size(buffer), L"%.1f GB",
                 static_cast<double>(bytes) / (kUnit * kUnit * kUnit));
    }
    return buffer;
}

std::wstring FormatLocalFileTime(const FILETIME& fileTime) {
    FILETIME localTime{};
    if (!FileTimeToLocalFileTime(&fileTime, &localTime)) {
        return {};
    }
    SYSTEMTIME systemTime{};
    if (!FileTimeToSystemTime(&localTime, &systemTime)) {
        return {};
    }
    wchar_t buffer[64]{};
    swprintf(buffer, std::size(buffer), L"%04u-%02u-%02u %02u:%02u", systemTime.wYear,
             systemTime.wMonth, systemTime.wDay, systemTime.wHour, systemTime.wMinute);
    return buffer;
}

std::wstring FormatDurationText(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0) {
        return {};
    }
    const int total = static_cast<int>(seconds + 0.5);
    const int hours = total / 3600;
    const int minutes = (total % 3600) / 60;
    const int remaining = total % 60;
    wchar_t buffer[32]{};
    if (hours > 0) {
        swprintf(buffer, std::size(buffer), L"%d:%02d:%02d", hours, minutes, remaining);
    } else {
        swprintf(buffer, std::size(buffer), L"%02d:%02d", minutes, remaining);
    }
    return buffer;
}

std::wstring FormatPixelSize(uint32_t width, uint32_t height) {
    wchar_t buffer[32]{};
    swprintf(buffer, std::size(buffer), L"%u × %u", width, height);
    return buffer;
}

std::wstring MediaTypeText(const std::wstring& path, bool isVideo) {
    if (isVideo) {
        return L"视频文件";
    }
    const std::wstring extension = GetExtension(path);
    if (extension == L".jpg" || extension == L".jpeg" || extension == L".jpe" ||
        extension == L".jfif") {
        return L"JPEG 图像";
    }
    if (extension == L".png") {
        return L"PNG 图像";
    }
    if (extension == L".gif") {
        return L"GIF 图像";
    }
    if (extension == L".webp") {
        return L"WebP 图像";
    }
    if (extension == L".bmp" || extension == L".dib") {
        return L"BMP 图像";
    }
    if (extension == L".tif" || extension == L".tiff") {
        return L"TIFF 图像";
    }
    if (extension == L".avif") {
        return L"AVIF 图像";
    }
    if (extension == L".heic" || extension == L".heif") {
        return L"HEIF 图像";
    }
    if (extension == L".ico") {
        return L"图标";
    }
    return L"图像";
}

}  // namespace

bool MainWindow::ContextMenuHasMedia() const { return !FocusedMediaPath().empty(); }

bool MainWindow::ContextMenuBlocked() const {
    if (!servicesReady_ || hwnd_ == nullptr || !mediaSession_) {
        return true;
    }
    if (AudioModeActive()) {
        // 删除事务期间禁止打开菜单，避免与句柄卸载和回滚竞争。
        return audioSession_ &&
               (audioSession_->state() == AudioPlaybackState::Deleting ||
                audioSession_->state() == AudioPlaybackState::AwaitingDeleteConfirm);
    }
    if (mediaSession_->reload_pending() || EditTransitionLocked()) {
        return true;
    }
    if (mediaSession_->CurrentIsVideo()) {
        return videoEditController_ &&
               (videoEditController_->IsEditing() || videoEditController_->IsExporting() ||
                videoEditController_->TransitionActive());
    }
    return editController_ && editController_->Busy();
}

MediaContextMenuLayout MainWindow::ContextMenuLayoutNow() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeMediaContextMenuLayout(
        contextMenuAnchor_.x, contextMenuAnchor_.y,
        static_cast<float>(client.right - client.left),
        static_cast<float>(client.bottom - client.top), dpiScale_, ContextMenuHasMedia());
}

void MainWindow::OpenContextMenu(POINT screen) {
    if (ContextMenuBlocked()) {
        return;
    }
    POINT client = screen;
    ScreenToClient(hwnd_, &client);
    // 在队列面板内右键时保留队列，避免右键歌曲导致列表收起；面板外仍按瞬时层互斥关闭。
    const bool keepQueuePanel =
        AudioModeActive() && audioController_ &&
        audioController_->QueuePanelContains(client.x, client.y);
    contextMenuAnchor_ =
        D2D1::Point2F(static_cast<float>(client.x), static_cast<float>(client.y));
    contextMenuOpen_ = true;
    contextMenuHover_ = -1;
    contextMenuPressed_ = -1;
    // 菜单与属性面板互斥；打开菜单时收起其它悬浮与弹层状态，避免底层控件残留高亮。
    ClosePropertyPanel();
    CloseVideoPopups();
    if (audioController_ && !keepQueuePanel) {
        audioController_->CloseTransientLayers();
    }
    videoHint_.Reset();
    RequestRender();
}

void MainWindow::CloseContextMenu() {
    if (!contextMenuOpen_) {
        return;
    }
    contextMenuOpen_ = false;
    contextMenuHover_ = -1;
    contextMenuPressed_ = -1;
    RequestRender();
}

void MainWindow::MoveContextMenuHover(int direction) {
    if (!contextMenuOpen_ || direction == 0) {
        return;
    }
    const MediaContextMenuLayout layout = ContextMenuLayoutNow();
    if (!layout.visible) {
        return;
    }
    int slot = -1;
    for (int index = 0; index < layout.visibleCount; ++index) {
        if (layout.visibleIndices[index] == contextMenuHover_) {
            slot = index;
        }
    }
    for (int step = 0; step < layout.visibleCount; ++step) {
        slot += direction;
        if (slot >= layout.visibleCount) {
            slot = 0;
        } else if (slot < 0) {
            slot = layout.visibleCount - 1;
        }
        const int itemIndex = layout.visibleIndices[slot];
        if (!kMediaContextMenuItems[itemIndex].separator) {
            contextMenuHover_ = itemIndex;
            RequestRender();
            return;
        }
    }
}

bool MainWindow::HandleContextMenuMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    const MediaContextMenuLayout layout = ContextMenuLayoutNow();
    switch (message) {
        case WM_MOUSEMOVE: {
            const int hit = HitTestMediaContextMenu(
                layout, static_cast<float>(GET_X_LPARAM(lParam)),
                static_cast<float>(GET_Y_LPARAM(lParam)));
            if (hit != contextMenuHover_) {
                contextMenuHover_ = hit;
                RequestRender();
            }
            return true;
        }
        case WM_LBUTTONDOWN: {
            const int x = GET_X_LPARAM(lParam);
            const int y = GET_Y_LPARAM(lParam);
            const int hit = HitTestMediaContextMenu(layout, static_cast<float>(x),
                                                    static_cast<float>(y));
            if (hit >= 0) {
                contextMenuPressed_ = hit;
                contextMenuHover_ = hit;
                SetCapture(hwnd_);
                RequestRender();
                return true;
            }
            if (PointInRect(layout.panel, static_cast<float>(x), static_cast<float>(y))) {
                return true;
            }
            CloseContextMenu();
            // 标题栏点击继续传给窗口按钮，其余空白区域只关闭菜单。
            return y >= TopBarHeight();
        }
        case WM_LBUTTONUP: {
            const int hit = HitTestMediaContextMenu(
                layout, static_cast<float>(GET_X_LPARAM(lParam)),
                static_cast<float>(GET_Y_LPARAM(lParam)));
            const int pressed = contextMenuPressed_;
            contextMenuPressed_ = -1;
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            if (pressed >= 0 && pressed == hit) {
                const MediaContextCommand command = kMediaContextMenuItems[pressed].command;
                CloseContextMenu();
                ExecuteContextMenuCommand(command);
            } else {
                RequestRender();
            }
            return true;
        }
        case WM_LBUTTONDBLCLK:
        case WM_MOUSEWHEEL:
        case WM_CHAR:
        case WM_SYSCHAR:
        case WM_APPCOMMAND:
        case WM_APP_MEDIA_KEY:
            return true;
        case WM_CAPTURECHANGED:
            if (contextMenuPressed_ != -1) {
                contextMenuPressed_ = -1;
                RequestRender();
            }
            return true;
        case WM_CLOSE:
            CloseContextMenu();
            return true;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (message == WM_SYSKEYDOWN) {
                // 系统组合键（含 Alt+F4）先关闭菜单，不直接关闭窗口。
                CloseContextMenu();
                return true;
            }
            if (wParam == VK_ESCAPE) {
                CloseContextMenu();
                return true;
            }
            if (wParam == VK_UP) {
                MoveContextMenuHover(-1);
                return true;
            }
            if (wParam == VK_DOWN) {
                MoveContextMenuHover(1);
                return true;
            }
            if (wParam == VK_RETURN) {
                if (contextMenuHover_ >= 0) {
                    const MediaContextCommand command =
                        kMediaContextMenuItems[contextMenuHover_].command;
                    CloseContextMenu();
                    ExecuteContextMenuCommand(command);
                }
                return true;
            }
            return true;
        }
        case WM_MOUSELEAVE:
            // 指针离开窗口时清掉高亮，但保留菜单本身。
            if (contextMenuHover_ != -1 || contextMenuPressed_ != -1) {
                contextMenuHover_ = -1;
                contextMenuPressed_ = -1;
                RequestRender();
            }
            return false;
        case WM_CONTEXTMENU: {
            POINT screen{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (screen.x == -1 && screen.y == -1) {
                GetCursorPos(&screen);
            }
            OpenContextMenu(screen);
            return true;
        }
        default:
            return false;
    }
}

void MainWindow::ExecuteContextMenuCommand(MediaContextCommand command) {
    const std::wstring focusedPath = FocusedMediaPath();
    switch (command) {
        case MediaContextCommand::CopyFile: {
            if (focusedPath.empty()) {
                break;
            }
            std::wstring error;
            if (CopyFileToClipboard(hwnd_, focusedPath, error)) {
                SetStatus(L"已复制文件", false);
            } else {
                SetStatus(error, true);
            }
            break;
        }
        case MediaContextCommand::CopyPath: {
            if (focusedPath.empty()) {
                break;
            }
            std::wstring error;
            if (CopyTextToClipboard(hwnd_, focusedPath, error)) {
                SetStatus(L"已复制文件路径", false);
            } else {
                SetStatus(error, true);
            }
            break;
        }
        case MediaContextCommand::OpenWithDefaultApp: {
            if (focusedPath.empty()) {
                break;
            }
            std::wstring error;
            if (!OpenWithDefaultApplication(hwnd_, focusedPath, error)) {
                SetStatus(error, true);
            }
            break;
        }
        case MediaContextCommand::RevealInExplorer: {
            if (focusedPath.empty()) {
                break;
            }
            std::wstring error;
            if (!RevealInExplorer(focusedPath, error)) {
                SetStatus(error, true);
            }
            break;
        }
        case MediaContextCommand::ShowProperties:
            ShowCurrentProperties();
            break;
        case MediaContextCommand::OpenFile:
            PromptOpenFile();
            break;
        case MediaContextCommand::OpenFolder:
            OpenAudioFolder();
            break;
        case MediaContextCommand::DeleteCurrent:
            if (AudioModeActive()) {
                if (audioSession_) {
                    // 音频删除走独立事务：先卸载句柄，再按回收站/永久删除。
                    audioSession_->DeleteCurrent(true);
                }
            } else if (mediaSession_) {
                // 删除项直接永久删除，不进入回收站；确认弹窗由会话层统一处理。
                mediaSession_->DeleteCurrent(true);
            }
            break;
        case MediaContextCommand::None:
            break;
    }
}

void MainWindow::ShowCurrentProperties() {
    const std::wstring path = FocusedMediaPath();
    if (path.empty()) {
        return;
    }
    std::vector<PropertyPanelRow> rows;
    rows.push_back({L"名称", GetFileName(path)});
    rows.push_back({L"位置", GetParentDirectory(path)});

    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)) {
        const uint64_t size = (static_cast<uint64_t>(attributes.nFileSizeHigh) << 32) |
                              static_cast<uint64_t>(attributes.nFileSizeLow);
        rows.push_back({L"大小", FormatFileSize(size)});
        const std::wstring modified = FormatLocalFileTime(attributes.ftLastWriteTime);
        if (!modified.empty()) {
            rows.push_back({L"修改时间", modified});
        }
    }

    if (AudioModeActive()) {
        rows.push_back({L"类型", L"音频文件"});
        const AudioTrackInfo* track =
            audioSession_ ? audioSession_->current_track() : nullptr;
        if (track != nullptr) {
            const std::wstring duration =
                AudioDurationText(audioSession_ ? audioSession_->duration() : 0.0);
            if (!duration.empty()) {
                rows.push_back({L"时长", duration});
            }
            const std::wstring codec = AudioCodecLine(*track);
            if (!codec.empty()) {
                rows.push_back({L"格式", codec});
            }
            if (!track->tags.artist.empty()) {
                rows.push_back({L"艺人", track->tags.artist});
            }
            if (!track->tags.album.empty()) {
                rows.push_back({L"专辑", track->tags.album});
            }
        }
    } else {
        const bool isVideo = mediaSession_ && mediaSession_->CurrentIsVideo();
        rows.push_back({L"类型", MediaTypeText(path, isVideo)});
        if (isVideo) {
            if (VideoPresenter* video = mediaSession_->video()) {
                int width = 0;
                int height = 0;
                video->SourceDisplaySize(width, height);
                if (width > 0 && height > 0) {
                    rows.push_back({L"分辨率", FormatPixelSize(static_cast<uint32_t>(width),
                                                              static_cast<uint32_t>(height))});
                }
                const std::wstring duration = FormatDurationText(video->Duration());
                if (!duration.empty()) {
                    rows.push_back({L"时长", duration});
                }
            }
        } else {
            const SourceCaps& caps = mediaSession_->source_caps();
            if (caps.logicalWidth > 0 && caps.logicalHeight > 0) {
                rows.push_back(
                    {L"尺寸", FormatPixelSize(caps.logicalWidth, caps.logicalHeight)});
            }
        }
    }

    if (rows.size() > static_cast<size_t>(kPropertyPanelMaxRows)) {
        rows.resize(kPropertyPanelMaxRows);
    }
    propertyPanelRows_ = std::move(rows);
    propertyPanelOpen_ = true;
    CloseContextMenu();
    CloseVideoPopups();
    if (audioController_) {
        audioController_->CloseTransientLayers();
    }
    videoHint_.Reset();
    RequestRender();
}

void MainWindow::ClosePropertyPanel() {
    if (!propertyPanelOpen_) {
        return;
    }
    propertyPanelOpen_ = false;
    propertyPanelRows_.clear();
    RequestRender();
}

bool MainWindow::HandlePropertyPanelMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_MOUSEWHEEL:
        case WM_LBUTTONDBLCLK:
        case WM_MOUSEMOVE:
        case WM_LBUTTONUP:
            return true;
        case WM_LBUTTONDOWN: {
            RECT client{};
            GetClientRect(hwnd_, &client);
            const PropertyPanelLayout layout = ComputePropertyPanelLayout(
                static_cast<int>(propertyPanelRows_.size()),
                static_cast<float>(client.right - client.left),
                static_cast<float>(client.bottom - client.top), dpiScale_);
            const float x = static_cast<float>(GET_X_LPARAM(lParam));
            const float y = static_cast<float>(GET_Y_LPARAM(lParam));
            if (PointInRect(layout.panel, x, y)) {
                return true;
            }
            ClosePropertyPanel();
            // 标题栏点击继续传给窗口按钮，其余空白区域只关闭面板。
            return y >= TopBarHeight();
        }
        case WM_CHAR:
        case WM_SYSCHAR:
        case WM_APPCOMMAND:
        case WM_APP_MEDIA_KEY:
            return true;
        case WM_CLOSE:
            ClosePropertyPanel();
            return true;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (message == WM_SYSKEYDOWN || wParam == VK_ESCAPE) {
                ClosePropertyPanel();
            }
            // 属性面板打开期间消费全部按键，避免 Delete/F11/Ctrl+O/媒体键作用到底层。
            return true;
        }
        case WM_CONTEXTMENU: {
            ClosePropertyPanel();
            POINT screen{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (screen.x == -1 && screen.y == -1) {
                GetCursorPos(&screen);
            }
            OpenContextMenu(screen);
            return true;
        }
        default:
            return false;
    }
}

}  // namespace mediapeek
