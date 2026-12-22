#include "ui/session/media_session.h"

#include <cwchar>
#include <optional>
#include <utility>

#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/diagnostics/video_switch_trace.h"
#include "foundation/platform/path_utils.h"
#include "foundation/platform/win32_error.h"

namespace mediapeek {

MediaSession::MediaSession(HWND notifyWindow, D3DContext& renderer)
    : notifyWindow_(notifyWindow), renderer_(renderer) {}

MediaSession::~MediaSession() {
    Shutdown();
}

void MediaSession::Initialize(StatusCallback statusCallback, RenderCallback renderCallback,
                              EventCallback eventCallback, ShowDialogCallback showDialog) {
    statusCallback_ = std::move(statusCallback);
    renderCallback_ = std::move(renderCallback);
    eventCallback_ = std::move(eventCallback);
    showDialog_ = std::move(showDialog);
    videoPresenter_ = std::make_unique<VideoPresenter>(
        notifyWindow_, renderer_,
        [this](std::wstring text, bool error) { SetStatus(std::move(text), error); },
        [this] { RequestRender(); });
    videoPresenter_->SetFrameCallback([this](int64_t delayUs) {
        if (frameCallback_) {
            frameCallback_(delayUs);
        }
    });
    folderIndex_ = std::make_unique<FolderIndex>(notifyWindow_, WM_APP_INDEX_READY);
    imageLoader_ = std::make_unique<ImageLoader>(notifyWindow_, WM_APP_IMAGE_READY);
    deleteService_ = std::make_unique<DeleteService>(notifyWindow_, WM_APP_DELETE_RESULT);
    initialized_ = true;
}

void MediaSession::PrepareVideoStandby() {
    if (videoPresenter_) {
        videoPresenter_->PrepareStandbyEngine();
    }
}

void MediaSession::Shutdown() {
    initialized_ = false;
    // 解码与目录枚举都可能卡在不可取消的文件 I/O；有界等待失败时放弃所有权，
    // 让后台线程自然结束，避免窗口线程在退出阶段长时间阻塞。
    if (imageLoader_) {
        if (!imageLoader_->Shutdown()) {
            imageLoader_.release();
        } else {
            imageLoader_.reset();
        }
    }
    if (folderIndex_) {
        if (!folderIndex_->Shutdown()) {
            folderIndex_.release();
        } else {
            folderIndex_.reset();
        }
    }
    if (videoPresenter_) {
        videoPresenter_->CancelPendingCallbacks();
    }
    // 先停删除服务，避免其等待引擎销毁票据时与本对象析构形成环。
    if (deleteService_) {
        deleteService_->Shutdown();
        if (deleteService_->abandoned()) {
            // shell 在途无法终止：泄漏服务对象到进程退出，确保 worker 不访问已析构 this。
            deleteService_.release();
        } else {
            deleteService_.reset();
        }
    }
    videoPresenter_.reset();
    imageBitmap_.reset();
    currentPath_.clear();
    currentVideoRequestId_ = kInvalidVideoRequestId;
    reloadSilently_ = false;
    sourceCapsStale_ = false;
}

void MediaSession::Clear() {
    if (!initialized_) {
        return;
    }
    if (videoPresenter_) {
        videoPresenter_->Stop();
        ClearPreloadTargets();
    }
    if (imageLoader_) {
        imageLoader_->Cancel();
    }
    if (folderIndex_) {
        folderIndex_->Reset();
    }
    imageBitmap_.reset();
    sourceCaps_ = SourceCaps{};
    currentPath_.clear();
    currentVideoRequestId_ = kInvalidVideoRequestId;
    reloadingVideo_ = false;
    reloadSilently_ = false;
    sourceCapsStale_ = false;
    deleteStopwatches_.clear();
    Emit(Event::ContentCleared);
    RequestRender();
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
                videoPresenter_->OnFrameMessage(static_cast<VideoRequestId>(wParam));
            }
            return true;
        case WM_APP_VIDEO_EVENT: {
            std::unique_ptr<VideoEngineEvent> event(
                reinterpret_cast<VideoEngineEvent*>(lParam));
            if (videoPresenter_ && event) {
                videoPresenter_->OnEventMessage(*event);
            }
            return true;
        }
        case WM_APP_VIDEO_ENGINE_RETIRED:
            if (videoPresenter_) {
                videoPresenter_->OnEngineRetired(static_cast<uint64_t>(wParam));
            }
            return true;
        case WM_APP_VIDEO_PRELOAD_READY: {
            std::unique_ptr<PreloadEngineReady> result(
                reinterpret_cast<PreloadEngineReady*>(lParam));
            if (videoPresenter_ && result) {
                videoPresenter_->OnPreloadCoreReady(result.release());
            }
            return true;
        }
        default:
            return false;
    }
}

void MediaSession::Open(const std::wstring& path, bool rescanDirectory) {
    if (!initialized_ || !folderIndex_ || !imageLoader_) {
        return;
    }
    if (!navigationGuard_) {
        OpenInternal(path, rescanDirectory);
        return;
    }
    const NavigationAction action = [this, path, rescanDirectory] {
        OpenInternal(path, rescanDirectory);
    };
    if (navigationGuard_(action)) {
        action();
    }
}

void MediaSession::OpenInternal(const std::wstring& path, bool rescanDirectory) {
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
    // 音频由独立音频会话处理；重定向到窗口层，绝不回落到图片加载。
    if (kind == MediaKind::Audio) {
        if (audioOpenCallback_) {
            audioOpenCallback_(normalized);
            return;
        }
        // 正常路径下窗口层已注入重定向；这里是防止音频误入图片链路的最后一道门。
        SetStatus(L"音频播放会话不可用", true);
        return;
    }

    mediaOpenStopwatch_.Restart();

    // 先让索引进入加载态，避免目录切换期间仍能对旧目录执行删除或导航。
    if (rescanDirectory || !folderIndex_->ContainsPath(normalized)) {
        folderIndex_->Open(normalized);
    }
    currentPath_ = normalized;
    reloadSilently_ = false;
    sourceCapsStale_ = false;
    if (kind == MediaKind::Video) {
        currentVideoRequestId_ = ++nextVideoRequestId_;
    } else {
        currentVideoRequestId_ = kInvalidVideoRequestId;
    }
    Emit(Event::Opened);

    if (kind == MediaKind::Video) {
        imageBitmap_.reset();
        sourceCaps_ = SourceCaps{};
        if (videoPresenter_) {
            videoPresenter_->Open(normalized, currentVideoRequestId_);
            RefreshVideoPreloads();
        } else {
            SetStatus(L"视频引擎不可用", true);
        }
        RequestRender();
        return;
    }

    if (videoPresenter_) {
        videoPresenter_->Stop();
        ClearPreloadTargets();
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
    if (CurrentIsVideo()) {
        RefreshVideoPreloads();
    }
    Emit(Event::IndexReady);
}

void MediaSession::OnDeleteResult(std::unique_ptr<DeleteResult> result) {
    if (!result || !folderIndex_ || !deleteService_) {
        return;
    }
    // 内容已清空或 token 已失效时丢弃迟到结果，避免在空内容态恢复旧画面。
    if (!folderIndex_->GetPathByToken(result->token)) {
        return;
    }
    const auto metric = deleteStopwatches_.find(result->token);
    if (metric != deleteStopwatches_.end()) {
        PerfRecordSample("delete_intent_to_result_ms", metric->second.ElapsedMs());
        deleteStopwatches_.erase(metric);
    }
    PerfLogInteger("delete_result_ok",
                   FAILED(result->hr) || result->aborted || result->needsPermanentConfirm ? 0 : 1);
    if (result->needsPermanentConfirm) {
        const uint64_t token = result->token;
        const std::wstring path = result->path;
        DialogRequest request;
        request.message = L"永久删除该文件";
        request.detail = L"当前位置不支持回收站，删除后不可恢复";
        request.buttons = {
            {L"永久删除", DialogButtonStyle::Danger},
            {L"取消", DialogButtonStyle::Secondary},
        };
        request.defaultButton = 1;
        request.cancelButton = 1;
        const bool shown =
            showDialog_ && showDialog_(std::move(request), [this, token, path](int index) {
                if (index == 0) {
                    SetStatus(L"正在永久删除…", false);
                    deleteService_->Delete(token, path, DeleteMode::Permanent);
                } else {
                    RollbackPermanentDelete(token);
                    SetStatus(L"已取消删除", false);
                }
            });
        if (!shown) {
            RollbackPermanentDelete(token);
            SetStatus(L"已取消删除", true);
        }
        return;
    }
    if (result->identityChanged) {
        folderIndex_->RollbackDelete(result->token);
        RestoreCurrentAfterRollback();
        RefreshVideoPreloads();
        SetStatus(L"文件已被外部修改，删除已取消", true);
        Emit(Event::DeleteFinished);
        return;
    }
    if (FAILED(result->hr) || result->aborted) {
        folderIndex_->RollbackDelete(result->token);
        RestoreCurrentAfterRollback();
        RefreshVideoPreloads();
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
            currentVideoRequestId_ = kInvalidVideoRequestId;
            ClearPreloadTargets();
            SetStatus(L"没有更多项目", false);
            cleared = true;
        }
    }
    if (!cleared) {
        // 重新扫描进行中时只更新状态，不能据 loading 期间的 VisibleCount=0 清空当前画面。
        RefreshVideoPreloads();
        SetStatus(result->mode == DeleteMode::Recycle ? L"已移至回收站" : L"已永久删除", false);
    }
    Emit(cleared ? Event::ContentCleared : Event::DeleteFinished);
}

void MediaSession::GoNext() {
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", false);
        return;
    }
    if (!navigationGuard_) {
        GoNextInternal();
        return;
    }
    const NavigationAction action = [this] { GoNextInternal(); };
    if (navigationGuard_(action)) {
        action();
    }
}

void MediaSession::GoNextInternal() {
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
    VideoSwitchTrace::BeginNavigation();
    OpenInternal(*path, false);
}

void MediaSession::GoPrevious() {
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", false);
        return;
    }
    if (!navigationGuard_) {
        GoPreviousInternal();
        return;
    }
    const NavigationAction action = [this] { GoPreviousInternal(); };
    if (navigationGuard_(action)) {
        action();
    }
}

void MediaSession::GoPreviousInternal() {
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
    VideoSwitchTrace::BeginNavigation();
    OpenInternal(*path, false);
}

void MediaSession::NavigateBySteps(int steps) {
    if (steps == 0) {
        return;
    }
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", false);
        return;
    }
    if (!navigationGuard_) {
        NavigateByStepsInternal(steps);
        return;
    }
    const NavigationAction action = [this, steps] { NavigateByStepsInternal(steps); };
    if (navigationGuard_(action)) {
        action();
    }
}

void MediaSession::NavigateByStepsInternal(int steps) {
    if (!folderIndex_ || steps == 0) {
        return;
    }
    if (folderIndex_->IsLoading()) {
        SetStatus(L"目录索引尚未就绪", true);
        return;
    }
    std::optional<std::wstring> target;
    if (steps > 0) {
        for (int index = 0; index < steps; ++index) {
            std::optional<std::wstring> path = folderIndex_->Next();
            if (!path) {
                break;
            }
            target = std::move(path);
        }
    } else {
        for (int index = 0; index < -steps; ++index) {
            std::optional<std::wstring> path = folderIndex_->Previous();
            if (!path) {
                break;
            }
            target = std::move(path);
        }
    }
    if (!target) {
        SetStatus(steps > 0 ? L"没有更多项目" : L"已是第一个项目", false);
        return;
    }
    // 中间索引只移动不打开，预载与视频请求只按最终目标刷新一次。
    VideoSwitchTrace::BeginNavigation();
    OpenInternal(*target, false);
}

void MediaSession::DeleteCurrent(bool permanent) {
    if (reloadSilently_) {
        SetStatus(L"正在更新预览，请稍候", true);
        return;
    }
    if (!navigationGuard_) {
        DeleteCurrentInternal(permanent);
        return;
    }
    const NavigationAction action = [this, permanent] {
        DeleteCurrentInternal(permanent);
    };
    if (navigationGuard_(action)) {
        action();
    }
}

void MediaSession::DeleteCurrentInternal(bool permanent) {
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
    if (permanent) {
        RequestPermanentDeleteConfirm();
        return;
    }
    StartDelete(DeleteMode::Auto);
}

void MediaSession::RequestPermanentDeleteConfirm() {
    DialogRequest request;
    request.message = L"永久删除当前文件";
    request.detail = L"此操作不可撤销";
    request.buttons = {
        {L"永久删除", DialogButtonStyle::Danger},
        {L"取消", DialogButtonStyle::Secondary},
    };
    request.defaultButton = 1;
    request.cancelButton = 1;
    if (!showDialog_ || !showDialog_(std::move(request), [this](int index) {
            if (index == 0) {
                StartDelete(DeleteMode::Permanent);
            }
        })) {
        SetStatus(L"无法显示确认弹窗，已取消删除", true);
    }
}

void MediaSession::StartDelete(DeleteMode mode) {
    if (reloadSilently_ || !folderIndex_ || !deleteService_) {
        SetStatus(L"正在更新预览，请稍候", true);
        return;
    }
    if (currentPath_.empty()) {
        return;
    }
    const bool wasVideo = CurrentIsVideo();
    const Stopwatch intentStopwatch;
    const std::optional<PendingDeleteInfo> pending = folderIndex_->MarkCurrentPendingDelete();
    if (!pending) {
        return;
    }
    const uint64_t token = pending->token;
    const std::wstring path = pending->path;

    const auto issueDelete = [this, token, path, mode, intentStopwatch]() {
        const double elapsed = intentStopwatch.ElapsedMs();
        PerfRecordSample("delete_intent_to_request_ms", elapsed);
        deleteStopwatches_[token] = Stopwatch{};
        SetStatus(mode == DeleteMode::Permanent
                      ? L"正在永久删除…"
                      : (mode == DeleteMode::Auto ? L"正在删除…" : L"正在移至回收站…"),
                  false);
        deleteService_->Delete(token, path, mode);
    };

    // 先乐观切换界面，再异步退役播放核心；删除只在核心销毁、句柄关闭后发起。
    if (wasVideo && videoPresenter_) {
        const bool accepted = videoPresenter_->RetireCurrentEngine(
            [this, token, issueDelete](bool ok) {
                if (!ok) {
                    folderIndex_->RollbackDelete(token);
                    RestoreCurrentAfterRollback();
                    SetStatus(L"无法释放视频文件，删除已取消", true);
                    Emit(Event::DeleteFinished);
                    return;
                }
                issueDelete();
            });
        if (!accepted) {
            folderIndex_->RollbackDelete(token);
            SetStatus(L"视频正在释放，请稍候再删除", true);
            Emit(Event::DeleteFinished);
            return;
        }
    } else {
        issueDelete();
    }

    if (pending->hasNext) {
        if (const MediaItem* next = folderIndex_->CurrentItem()) {
            OpenInternal(next->path, false);
        }
    } else if (const std::optional<std::wstring> previous = folderIndex_->Previous()) {
        OpenInternal(*previous, false);
    } else {
        if (videoPresenter_) {
            videoPresenter_->Stop();
            ClearPreloadTargets();
        }
        imageBitmap_.reset();
        currentPath_.clear();
        currentVideoRequestId_ = kInvalidVideoRequestId;
        Emit(Event::ContentCleared);
    }
    PerfRecordSample("delete_intent_to_switch_ms", intentStopwatch.ElapsedMs());
}

void MediaSession::RollbackPermanentDelete(uint64_t token) {
    if (!folderIndex_) {
        return;
    }
    folderIndex_->RollbackDelete(token);
    RestoreCurrentAfterRollback();
    RefreshVideoPreloads();
    Emit(Event::DeleteFinished);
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
        // 导出冻结期间由视频编辑控制器在导出结束后恢复，避免重新占用源文件。
        if (!videoPresenter_->Frozen()) {
            if (currentVideoRequestId_ == kInvalidVideoRequestId) {
                currentVideoRequestId_ = ++nextVideoRequestId_;
            }
            videoPresenter_->ReopenAfterDeviceLost(currentVideoRequestId_);
            RefreshVideoPreloads();
        } else {
            // 冻结期间只同步预载目标；恢复播放后由呈现层按目标重新装载。
            RefreshVideoPreloads();
        }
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

bool MediaSession::CurrentIsVideo() const {
    return ClassifyMediaExtension(currentPath_) == MediaKind::Video;
}

void MediaSession::RefreshVideoPreloads() {
    if (!videoPresenter_) {
        return;
    }
    if (!folderIndex_ || folderIndex_->IsLoading() || !CurrentIsVideo()) {
        ClearPreloadTargets();
        return;
    }
    const auto update = [this](const std::optional<std::wstring>& path,
                               PreloadSlotState& slot) {
        if (!path || ClassifyMediaExtension(*path) != MediaKind::Video) {
            slot = PreloadSlotState{};
            return;
        }
        if (slot.path != *path) {
            slot.path = *path;
            slot.requestId = ++nextVideoRequestId_;
        }
    };
    update(folderIndex_->PeekPrevious(), preloadPrevious_);
    update(folderIndex_->PeekNext(), preloadNext_);
    videoPresenter_->SetPreloadTargets(preloadPrevious_.path, preloadPrevious_.requestId,
                                       preloadNext_.path, preloadNext_.requestId);
}

void MediaSession::ClearPreloadTargets() {
    preloadPrevious_ = PreloadSlotState{};
    preloadNext_ = PreloadSlotState{};
    if (videoPresenter_) {
        videoPresenter_->SetPreloadTargets(std::wstring(), kInvalidVideoRequestId,
                                           std::wstring(), kInvalidVideoRequestId);
    }
}

void MediaSession::RestoreCurrentAfterRollback() {
    if (!currentPath_.empty() || !folderIndex_) {
        return;
    }
    if (const MediaItem* item = folderIndex_->CurrentItem()) {
        OpenInternal(item->path, false);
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
