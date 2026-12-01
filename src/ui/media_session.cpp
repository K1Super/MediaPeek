#include "ui/media_session.h"

#include <cwchar>
#include <optional>
#include <utility>

#include "app/app_messages.h"
#include "diagnostics/perf_log.h"
#include "platform/path_utils.h"
#include "platform/win32_error.h"

namespace mediapeek {

MediaSession::MediaSession(HWND notifyWindow, D3DContext& renderer)
    : notifyWindow_(notifyWindow), renderer_(renderer) {}

MediaSession::~MediaSession() {
    Shutdown();
}

void MediaSession::Initialize(StatusCallback statusCallback, RenderCallback renderCallback,
                              EventCallback eventCallback) {
    statusCallback_ = std::move(statusCallback);
    renderCallback_ = std::move(renderCallback);
    eventCallback_ = std::move(eventCallback);
    videoPresenter_ = std::make_unique<VideoPresenter>(
        notifyWindow_, renderer_,
        [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
        [this] { RequestRender(); });
    folderIndex_ = std::make_unique<FolderIndex>(notifyWindow_, WM_APP_INDEX_READY);
    imageLoader_ = std::make_unique<ImageLoader>(notifyWindow_, WM_APP_IMAGE_READY);
    deleteService_ = std::make_unique<DeleteService>(notifyWindow_, WM_APP_DELETE_RESULT);
    initialized_ = true;
}

void MediaSession::Shutdown() {
    initialized_ = false;
    imageLoader_.reset();
    folderIndex_.reset();
    deleteService_.reset();
    videoPresenter_.reset();
    imageBitmap_.reset();
    currentPath_.clear();
    reloadSilently_ = false;
    sourceCapsStale_ = false;
}

bool MediaSession::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_APP_IMAGE_READY: {
            std::unique_ptr<ImageLoadResult> result(
                reinterpret_cast<ImageLoadResult*>(lParam));
            OnImageReady(std::move(result));
            return true;
        }
        case WM_APP_INDEX_READY: {
            std::unique_ptr<FolderIndex::ScanResult> result(
                reinterpret_cast<FolderIndex::ScanResult*>(lParam));
            OnIndexReady(std::move(result));
            return true;
        }
        case WM_APP_DELETE_RESULT: {
            std::unique_ptr<DeleteResult> result(reinterpret_cast<DeleteResult*>(lParam));
            OnDeleteResult(std::move(result));
            return true;
        }
        case WM_APP_VIDEO_FRAME:
            if (videoPresenter_) {
                videoPresenter_->OnFrameMessage();
            }
            return true;
        case WM_APP_VIDEO_EVENT:
            if (videoPresenter_) {
                videoPresenter_->OnEventMessage(static_cast<int>(wParam));
            }
            return true;
        default:
            return false;
    }
}

void MediaSession::Open(const std::wstring& path, bool rescanDirectory) {
    if (!initialized_ || !folderIndex_ || !imageLoader_) {
        return;
    }
    if (navigationGuard_ && !navigationGuard_()) {
        return;
    }
    const std::wstring normalized = NormalizePath(path);
    if (normalized.empty()) {
        SetStatus(L"路径无效", true);
        return;
    }
    const MediaKind kind = ClassifyMediaExtension(normalized);
    if (kind == MediaKind::Unknown) {
        SetStatus(L"不支持的文件类型", true);
        return;
    }

    mediaOpenStopwatch_.Restart();

    // 先让索引进入加载态，避免目录切换期间仍能对旧目录执行删除或导航。
    if (rescanDirectory || !folderIndex_->ContainsPath(normalized)) {
        folderIndex_->Open(normalized);
    }
    currentPath_ = normalized;
    Emit(Event::Opened);

    reloadSilently_ = false;
    sourceCapsStale_ = false;
    if (kind == MediaKind::Video) {
        imageBitmap_.reset();
        sourceCaps_ = SourceCaps{};
        if (videoPresenter_) {
            videoPresenter_->Open(normalized);
        } else {
            SetStatus(L"视频引擎不可用", true);
        }
        RequestRender();
        return;
    }

    if (videoPresenter_) {
        videoPresenter_->Stop();
    }
    imageBitmap_.reset();
    sourceCaps_ = SourceCaps{};
    currentGeneration_ = imageLoader_->Load(normalized);
    RequestRender();
}

void MediaSession::OnImageReady(std::unique_ptr<ImageLoadResult> result) {
    if (!result || VideoActive() || result->generation != currentGeneration_ ||
        result->path != currentPath_) {
        return;
    }
    if (!result->image) {
        if (reloadSilently_) {
            reloadSilently_ = false;
            sourceCapsStale_ = true;
            SetStatus(result->error.empty() ? L"预览更新失败" : result->error, true);
            Emit(Event::ImageReloaded);
            return;
        }
        imageBitmap_.reset();
        sourceCaps_ = SourceCaps{};
        SetStatus(result->error.empty() ? L"图像加载失败" : result->error, true);
        return;
    }

    sourceCaps_ = result->image->sourceCaps;
    sourceCapsStale_ = false;
    std::wstring error;
    std::unique_ptr<ImageBitmap> bitmap = renderer_.CreateImageBitmap(*result->image, error);
    if (!bitmap) {
        if (reloadSilently_) {
            reloadSilently_ = false;
            sourceCapsStale_ = true;
            SetStatus(error, true);
            Emit(Event::ImageReloaded);
            return;
        }
        imageBitmap_.reset();
        SetStatus(error, true);
        return;
    }

    imageBitmap_ = std::move(bitmap);
    PerfLogEvent("image_media_ready", mediaOpenStopwatch_.ElapsedMs());
    PerfLogEvent("image_decode_ms", result->image->decodeMs);
    if (reloadSilently_) {
        reloadSilently_ = false;
        Emit(Event::ImageReloaded);
    } else {
        Emit(Event::ImageReady);
    }
}

void MediaSession::OnIndexReady(std::unique_ptr<FolderIndex::ScanResult> result) {
    if (!result || !folderIndex_) {
        return;
    }
    const std::wstring error = result->error;
    if (!folderIndex_->ApplyScanResult(std::move(result))) {
        return;
    }
    if (!error.empty()) {
        SetStatus(error, true);
    }
    Emit(Event::IndexReady);
}

void MediaSession::OnDeleteResult(std::unique_ptr<DeleteResult> result) {
    if (!result || !folderIndex_ || !deleteService_) {
        return;
    }
    if (result->needsPermanentConfirm) {
        const int answer = MessageBoxW(
            notifyWindow_, L"当前位置不支持回收站，是否永久删除该文件？\n此操作不可撤销。",
            L"MediaPeek", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        if (answer == IDYES) {
            SetStatus(L"正在永久删除…", false);
            deleteService_->Delete(result->token, result->path, DeleteMode::Permanent);
        } else {
            folderIndex_->RollbackDelete(result->token);
            RestoreCurrentAfterRollback();
            SetStatus(L"已取消删除", false);
            Emit(Event::DeleteFinished);
        }
        return;
    }
    if (FAILED(result->hr) || result->aborted) {
        folderIndex_->RollbackDelete(result->token);
        RestoreCurrentAfterRollback();
        SetStatus(result->aborted ? L"删除已取消"
                                  : L"删除失败：" + FormatHresult(result->hr),
                  true);
        Emit(Event::DeleteFinished);
        return;
    }

    folderIndex_->CommitDelete(result->token);
    bool cleared = false;
    if (!folderIndex_->IsLoading() && folderIndex_->VisibleCount() == 0) {
        // 迟到的删除结果可能对应已切走的目录，只有当前内容属于同一目录才能清空画面。
        const bool sameDirectory =
            currentPath_.empty() ||
            _wcsicmp(GetParentDirectory(currentPath_).c_str(),
                     GetParentDirectory(result->path).c_str()) == 0;
        if (sameDirectory) {
            imageBitmap_.reset();
            sourceCaps_ = SourceCaps{};
            currentPath_.clear();
            SetStatus(L"没有更多项目", false);
            cleared = true;
        }
    }
    if (!cleared) {
        // 重新扫描进行中时只更新状态，不能据 loading 期间的 VisibleCount=0 清空当前画面。
        SetStatus(result->mode == DeleteMode::Recycle ? L"已移至回收站" : L"已永久删除", false);
    }
    Emit(cleared ? Event::ContentCleared : Event::DeleteFinished);
}

void MediaSession::GoNext() {
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", false);
        return;
    }
    if (navigationGuard_ && !navigationGuard_()) {
        return;
    }
    if (!folderIndex_) {
        return;
    }
    if (folderIndex_->IsLoading()) {
        SetStatus(L"目录索引尚未就绪", true);
        return;
    }
    const std::optional<std::wstring> path = folderIndex_->Next();
    if (!path) {
        SetStatus(L"没有更多项目", false);
        return;
    }
    Open(*path, false);
}

void MediaSession::GoPrevious() {
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", false);
        return;
    }
    if (navigationGuard_ && !navigationGuard_()) {
        return;
    }
    if (!folderIndex_) {
        return;
    }
    if (folderIndex_->IsLoading()) {
        SetStatus(L"目录索引尚未就绪", true);
        return;
    }
    const std::optional<std::wstring> path = folderIndex_->Previous();
    if (!path) {
        SetStatus(L"已是第一个项目", false);
        return;
    }
    Open(*path, false);
}

void MediaSession::DeleteCurrent(bool permanent) {
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", true);
        return;
    }
    if (navigationGuard_ && !navigationGuard_()) {
        return;
    }
    if (!initialized_ || !folderIndex_ || !deleteService_ || currentPath_.empty()) {
        return;
    }
    const MediaItem* current = folderIndex_->CurrentItem();
    if (current == nullptr || _wcsicmp(current->path.c_str(), currentPath_.c_str()) != 0) {
        SetStatus(folderIndex_->IsLoading() ? L"目录索引尚未就绪，已取消删除"
                                            : L"当前文件不在目录索引中，已取消删除",
                  true);
        return;
    }

    DeleteMode mode = DeleteMode::Auto;
    if (permanent) {
        const int answer = MessageBoxW(notifyWindow_, L"确定永久删除当前文件？此操作不可撤销。",
                                       L"MediaPeek", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        if (answer != IDYES) {
            return;
        }
        mode = DeleteMode::Permanent;
    }

    if (videoPresenter_ && videoPresenter_->Active()) {
        videoPresenter_->Stop();
    }

    const std::optional<PendingDeleteInfo> pending = folderIndex_->MarkCurrentPendingDelete();
    if (!pending) {
        return;
    }

    if (pending->hasNext) {
        if (const MediaItem* next = folderIndex_->CurrentItem()) {
            Open(next->path, false);
        } else {
            imageBitmap_.reset();
            currentPath_.clear();
            Emit(Event::ContentCleared);
        }
    } else if (const std::optional<std::wstring> previous = folderIndex_->Previous()) {
        Open(*previous, false);
    } else {
        imageBitmap_.reset();
        currentPath_.clear();
        Emit(Event::ContentCleared);
    }

    SetStatus(mode == DeleteMode::Permanent
                  ? L"正在永久删除…"
                  : (mode == DeleteMode::Auto ? L"正在删除…" : L"正在移至回收站…"),
              false);
    deleteService_->Delete(pending->token, pending->path, mode);
}

void MediaSession::PrepareForDeviceReset() {
    // 按路径类型判断，视频打开失败时也要在设备重建后重试视频而不是交给图片解码。
    reloadingVideo_ = ClassifyMediaExtension(currentPath_) == MediaKind::Video;
    imageBitmap_.reset();
    if (videoPresenter_) {
        videoPresenter_->ResetForDeviceLost();
    }
}

void MediaSession::ReloadAfterDeviceReset() {
    if (currentPath_.empty()) {
        reloadingVideo_ = false;
        return;
    }
    if (reloadingVideo_ && videoPresenter_) {
        videoPresenter_->ReopenAfterDeviceLost();
    } else if (imageLoader_) {
        currentGeneration_ = imageLoader_->Load(currentPath_);
    }
    reloadingVideo_ = false;
}

bool MediaSession::CanEditCurrent() const {
    if (imageBitmap_ == nullptr || currentPath_.empty() || VideoActive() || reloadSilently_ ||
        sourceCapsStale_) {
        return false;
    }
    const SourceCaps& caps = sourceCaps_;
    const bool containerSupported =
        caps.container == SourceContainer::Jpeg || caps.container == SourceContainer::Png ||
        caps.container == SourceContainer::Bmp || caps.container == SourceContainer::Tiff;
    if (!containerSupported || caps.bitsPerComponent != 8 || caps.isIndexed || caps.isCmyk ||
        caps.hasMpf || caps.frameCount > 1) {
        return false;
    }
    if (caps.container == SourceContainer::Jpeg && !caps.jpegHeaderValid) {
        return false;
    }
    return caps.logicalWidth > 0 && caps.logicalHeight > 0;
}

void MediaSession::ReloadCurrentSilently() {
    if (!initialized_ || imageLoader_ == nullptr || currentPath_.empty() || VideoActive()) {
        return;
    }
    reloadSilently_ = true;
    currentGeneration_ = imageLoader_->Load(currentPath_);
}

bool MediaSession::VideoActive() const {
    return videoPresenter_ != nullptr && videoPresenter_->Active();
}

void MediaSession::RestoreCurrentAfterRollback() {
    if (!currentPath_.empty() || !folderIndex_) {
        return;
    }
    if (const MediaItem* item = folderIndex_->CurrentItem()) {
        Open(item->path, false);
    }
}

void MediaSession::SetStatus(std::wstring text, bool error) {
    if (statusCallback_) {
        statusCallback_(std::move(text), error);
    }
}

void MediaSession::RequestRender() {
    if (renderCallback_) {
        renderCallback_();
    }
}

void MediaSession::Emit(Event event) {
    if (eventCallback_) {
        eventCallback_(event);
    }
}

}  // namespace mediapeek
