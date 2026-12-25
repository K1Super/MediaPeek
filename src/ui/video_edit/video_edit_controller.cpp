#include "ui/video_edit/video_edit_controller.h"

#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <utility>

#include "foundation/messages/app_messages.h"
#include "presentation/design/components/interaction_policy.h"
#include "foundation/diagnostics/perf.h"
#include "foundation/diagnostics/perf_log.h"
#include "foundation/platform/file_commit.h"
#include "foundation/platform/path_utils.h"
#include "foundation/platform/temp_journal.h"
#include "foundation/shell/file_dialog.h"
#include "ui/session/media_session.h"
#include "presentation/design/ui_theme.h"
#include "ui/video/video_presenter.h"
#include "domain/video/edit/video_edit_state.h"
#include "domain/video/export/encoder_select.h"
#include "domain/video/export/video_transcoder.h"

namespace mediapeek {
namespace {

std::wstring StemOf(const std::wstring& path) {
    const std::wstring name = GetFileName(path);
    const size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

// 未导出确认卡片的按钮顺序与结果索引一一对应。
enum UnsavedDialogChoice {
    kUnsavedSave = 0,
    kUnsavedDiscard = 1,
    kUnsavedBack = 2,
};

DialogRequest UnsavedDialogRequest() {
    DialogRequest request;
    request.message = L"视频编辑尚未导出";
    request.detail = L"未导出的编辑将丢失";
    request.buttons = {
        {L"另存", DialogButtonStyle::Primary},
        {L"放弃", DialogButtonStyle::Danger},
        {L"返回", DialogButtonStyle::Secondary},
    };
    request.defaultButton = kUnsavedSave;
    request.cancelButton = kUnsavedBack;
    return request;
}

}  // namespace

VideoEditController::VideoEditController(HWND hwnd, MediaSession& session)
    : hwnd_(hwnd), session_(session) {}

VideoEditController::~VideoEditController() { Shutdown(); }

bool VideoEditController::Initialize(ID2D1DeviceContext* context,
                                     RenderCallback requestRender,
                                     StatusCallback setStatus,
                                     ShowDialogCallback showDialog) {
    context_ = context;
    requestRender_ = std::move(requestRender);
    setStatus_ = std::move(setStatus);
    showDialog_ = std::move(showDialog);
    hoverHint_.Attach(hwnd_, kVideoEditHintTimerId, [this] { RequestRender(); });
    dpiScale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    if (dpiScale_ < 1.0f) {
        dpiScale_ = 1.0f;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(
                                       dwriteFactory_.GetAddressOf())))) {
        return false;
    }
    CreateVisuals();
    CreateTextFormats();
    if (!HasVisuals()) {
        return false;
    }
    probeContext_ = std::make_shared<ProbeContext>();
    probeContext_->hwnd = hwnd_;
    probeThread_ = std::thread(ProbeWorker, probeContext_);
    return true;
}

void VideoEditController::Shutdown() {
    StopResumeTimeout();
    if (VideoPresenter* video = session_.video()) {
        video->CancelPendingCallbacks();
    }
    if (exportContext_) {
        exportContext_->cancel.store(true);
        WaitForThread(exportThread_, exportContext_->done, 3000);
        exportContext_.reset();
    }
    exporting_ = false;
    exportPhase_ = ExportPhase::None;
    pendingExportResult_.reset();
    mode_ = Mode::None;
    if (probeContext_) {
        probeContext_->stop.store(true);
        {
            std::lock_guard<std::mutex> lock(probeContext_->requestMutex);
            if (probeContext_->activeCancel) {
                probeContext_->activeCancel->store(true);
            }
            if (probeContext_->request) {
                probeContext_->request->cancel->store(true);
            }
        }
        probeContext_->requestCv.notify_all();
        WaitForThread(probeThread_, probeContext_->done, 1000);
        probeContext_.reset();
    }
    ShutdownVisuals();
    dwriteFactory_.Reset();
    context_.Reset();
    state_ = {};
    dirty_ = false;
    probe_ = {};
    probeReady_ = false;
    currentPath_.clear();
    hoverAction_ = VideoDockAction::None;
    pressedAction_ = VideoDockAction::None;
    hoverHint_.Reset();
    EndTransition();
}

bool VideoEditController::WaitForThread(std::thread& thread, const std::atomic<bool>& done,
                                        int timeoutMs) {
    if (!thread.joinable()) {
        return true;
    }
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!done.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (done.load()) {
        thread.join();
        return true;
    }
    // 超时后分离线程：工作线程只持有共享上下文，不再访问控制器。
    thread.detach();
    return false;
}

void VideoEditController::ResetSessionState() {
    state_ = {};
    dirty_ = false;
    mode_ = Mode::None;
    exportPhase_ = ExportPhase::None;
    pendingExportResult_.reset();
    EndTransition();
    popup_ = Popup::None;
    cropRect_ = {};
    cropPreset_ = 0;
    cropTarget_ = CropTarget::None;
    cropDragging_ = false;
    hoverCropLength_ = false;
    trimDragging_ = false;
    trimInDragging_ = false;
    trimPanel_ = false;
    trimHover_ = TrimPart::None;
    trimPressed_ = TrimPart::None;
    resumePlaybackOnCancel_ = false;
    hoverAction_ = VideoDockAction::None;
    pressedAction_ = VideoDockAction::None;
    hoverHint_.Reset();
    hoverCropRatio_ = -1;
    hoverCropButton_ = 0;
    pressedCropButton_ = 0;
    hoverExportCancel_ = false;
    hoverConfirm_ = ConfirmPart::None;
    pressedConfirm_ = ConfirmPart::None;
    pendingExportTarget_.clear();
    afterExportAction_ = nullptr;
}

// 探针生命周期位于 video_edit_controller_probe.cpp。

bool VideoEditController::HandleExportProgress(WPARAM wParam) {
    if (!exporting_ || exportPhase_ != ExportPhase::Running) {
        return true;
    }
    exportPercent_ = std::clamp(static_cast<int>(wParam), 0, 100);
    RequestRender();
    return true;
}

bool VideoEditController::CanEdit() const {
    return probeReady_ && probe_.editable && mode_ == Mode::None;
}

bool VideoEditController::CanSave() const {
    return probeReady_ && probe_.editable && probe_.overwriteCompatible && dirty_ &&
           mode_ == Mode::None;
}

bool VideoEditController::CanSaveAs() const {
    return probeReady_ && probe_.editable && dirty_ && mode_ == Mode::None;
}

std::wstring VideoEditController::DisabledReason(VideoDockAction action) const {
    if (exporting_ || mode_ == Mode::Exporting) {
        return L"正在导出，请稍候";
    }
    if (!probeReady_) {
        return L"正在读取视频信息";
    }
    if (!probe_.editable) {
        return probe_.rejectDetail.empty() ? L"当前视频不支持编辑" : probe_.rejectDetail;
    }
    if (action == VideoDockAction::Save && !probe_.overwriteCompatible) {
        return probe_.overwriteRejectDetail.empty() ? L"当前文件不支持覆盖保存"
                                                    : probe_.overwriteRejectDetail;
    }
    if ((action == VideoDockAction::Save || action == VideoDockAction::SaveAs) && !dirty_) {
        return L"没有可导出的编辑";
    }
    if (action == VideoDockAction::Reset && !dirty_) {
        return L"没有可重置的编辑";
    }
    return {};
}

void VideoEditController::ApplyDockAction(VideoDockAction action) {
    switch (action) {
        case VideoDockAction::Edit:
            if (CanEdit()) {
                EnterEdit();
            } else {
                SetStatus(DisabledReason(action), true);
            }
            break;
        case VideoDockAction::Reset:
            if (dirty_ && mode_ == Mode::None) {
                ResetEdits();
            } else {
                SetStatus(DisabledReason(action), true);
            }
            break;
        case VideoDockAction::Save:
            if (CanSave()) {
                RequestOverwriteExport();
            } else {
                SetStatus(DisabledReason(action), true);
            }
            break;
        case VideoDockAction::SaveAs:
            if (CanSaveAs()) {
                RequestSaveAsExport(nullptr);
            } else {
                SetStatus(DisabledReason(action), true);
            }
            break;
        case VideoDockAction::Delete:
            if (!exporting_ && !session_.reload_pending()) {
                session_.DeleteCurrent(false);
            }
            break;
        case VideoDockAction::None:
            break;
    }
}

void VideoEditController::EnterEdit() {
    if (!CanEdit()) {
        return;
    }
    VideoPresenter* video = session_.video();
    if (video == nullptr || !video->Active()) {
        SetStatus(L"视频尚未就绪", true);
        return;
    }
    resumePlaybackOnCancel_ = !video->Paused();
    // 进入编辑固定从裁剪工具开始，先清掉旧截取状态再取终点帧，保证起点与终点同一基准。
    trimPanel_ = false;
    trimDragging_ = false;
    trimInDragging_ = false;
    // 起点取当前显示帧：进入前可能已有裁剪或仍在退出过渡中，都能从当前画面连续收敛。
    BeginTransition(TransitionPhase::Entering, EditCanvasFrame());
    mode_ = Mode::Editing;
    video->SetPaused(true);
    video->SetCropCanvas(true);
    popup_ = Popup::None;
    hoverAction_ = VideoDockAction::None;
    pressedAction_ = VideoDockAction::None;
    hoverHint_.Reset();
    cropTarget_ = CropTarget::None;
    cropDragging_ = false;
    hoverCropRatio_ = -1;
    hoverCropButton_ = 0;
    pressedCropButton_ = 0;
    hoverCropLength_ = false;
    cropPreset_ = 0;
    cropRect_ = state_.hasCrop ? state_.crop : VideoCropRect{};
    trimIn_ = state_.hasTrim ? state_.trimIn : 0.0;
    trimOut_ = state_.hasTrim ? state_.trimOut : probe_.duration;
    RequestRender();
}

void VideoEditController::BeginTransition(TransitionPhase phase,
                                          const VideoCanvasFrame& target) {
    transitionFrom_ = CurrentCanvasFrame();
    transitionTo_ = target;
    transitionPhase_ = phase;
    transitionStartMs_ = GetTickCount64();
    transitionRaw_ = 0.0f;
    transitionEase_ = 0.0f;
    RECT client{};
    GetClientRect(hwnd_, &client);
    transitionClientWidth_ = static_cast<float>(client.right - client.left);
    transitionClientHeight_ = static_cast<float>(client.bottom - client.top);
}

void VideoEditController::EndTransition() {
    transitionPhase_ = TransitionPhase::None;
    transitionStartMs_ = 0;
    transitionRaw_ = 0.0f;
    transitionEase_ = 0.0f;
    transitionFrom_ = {};
    transitionTo_ = {};
    transitionClientWidth_ = 0.0f;
    transitionClientHeight_ = 0.0f;
    exitTrimPanel_ = false;
}

VideoCanvasFrame VideoEditController::BrowseCanvasFrame() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const VideoCropRect* crop = state_.hasCrop ? &state_.crop : nullptr;
    return ComputeVideoBrowseFrame(static_cast<float>(client.right - client.left),
                                   static_cast<float>(client.bottom - client.top),
                                   topBarHeight_, probe_.displayWidth, probe_.displayHeight,
                                   crop);
}

VideoCanvasFrame VideoEditController::EditCanvasFrame() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const float scale = std::max(1.0f, dpiScale_);
    // 时长工具使用 64 DIP 高的截取条，让出高度需覆盖截取条。
    const float bottomInset = trimPanel_ ? 64.0f * scale : VideoCropReservedPixels(scale);
    return ComputeVideoEditFrame(static_cast<float>(client.right - client.left),
                                 static_cast<float>(client.bottom - client.top), topBarHeight_,
                                 bottomInset, probe_.displayWidth, probe_.displayHeight);
}

VideoCanvasFrame VideoEditController::CurrentCanvasFrame() const {
    if (transitionPhase_ != TransitionPhase::None) {
        return LerpVideoCanvasFrame(transitionFrom_, transitionTo_, transitionEase_);
    }
    if (mode_ == Mode::Editing) {
        return EditCanvasFrame();
    }
    return BrowseCanvasFrame();
}

bool VideoEditController::TransitionDrawFrame(VideoCanvasFrame& frame) const {
    if (transitionPhase_ == TransitionPhase::None) {
        return false;
    }
    frame = LerpVideoCanvasFrame(transitionFrom_, transitionTo_, transitionEase_);
    return true;
}

float VideoEditController::EaseOutCubic(float t) {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const float inverse = 1.0f - clamped;
    return 1.0f - inverse * inverse * inverse;
}

float VideoEditController::SmoothStep(float t) {
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    return clamped * clamped * (3.0f - 2.0f * clamped);
}

void VideoEditController::UpdateTransition() {
    if (transitionPhase_ == TransitionPhase::None) {
        return;
    }
    RECT client{};
    GetClientRect(hwnd_, &client);
    const float clientWidth = static_cast<float>(client.right - client.left);
    const float clientHeight = static_cast<float>(client.bottom - client.top);
    if (clientWidth != transitionClientWidth_ || clientHeight != transitionClientHeight_) {
        // 窗口尺寸变化时立即收束过渡，避免冻结帧与窗口几何错位。
        transitionRaw_ = 1.0f;
        transitionEase_ = 1.0f;
    } else {
        const ULONGLONG elapsed = GetTickCount64() - transitionStartMs_;
        transitionRaw_ = std::clamp(
            static_cast<float>(elapsed) / static_cast<float>(interaction::kEditTransitionMs), 0.0f,
            1.0f);
        transitionEase_ = EaseOutCubic(transitionRaw_);
    }
    if (transitionRaw_ < 1.0f) {
        return;
    }
    const TransitionPhase finished = transitionPhase_;
    EndTransition();
    if (finished == TransitionPhase::Exiting) {
        // 退出收束后再切回浏览绘制路径：切换瞬间两套几何完全一致，画面无跳变。
        if (VideoPresenter* video = session_.video()) {
            video->SetCropCanvas(false);
        }
    }
}

void VideoEditController::ExitEdit(bool apply) {
    if (mode_ != Mode::Editing) {
        return;
    }
    VideoPresenter* video = session_.video();
    if (apply) {
        std::wstring error;
        const double frameRate =
            probe_.averageFrameRate > 0.0 ? probe_.averageFrameRate : 30.0;
        if (!ValidateTrimRange(trimIn_, trimOut_, probe_.duration, frameRate, error)) {
            SetStatus(error, true);
            return;
        }
        const bool nextHasTrim =
            !(trimIn_ <= 0.001 && trimOut_ >= probe_.duration - 0.001);
        const bool trimChanged =
            state_.hasTrim != nextHasTrim ||
            (nextHasTrim && (std::abs(state_.trimIn - trimIn_) > 1e-6 ||
                             std::abs(state_.trimOut - trimOut_) > 1e-6));
        const bool fullSelection =
            cropRect_.left <= 0.0001f && cropRect_.top <= 0.0001f &&
            cropRect_.right >= 0.9999f && cropRect_.bottom >= 0.9999f;
        const PixelCrop pixelCrop = SnapCropToEvenPixels(
            cropRect_, probe_.displayWidth, probe_.displayHeight);
        if (pixelCrop.width <= 0 || pixelCrop.height <= 0) {
            SetStatus(L"裁剪区域无效", true);
            return;
        }
        const float displayWidth = static_cast<float>(probe_.displayWidth);
        const float displayHeight = static_cast<float>(probe_.displayHeight);
        state_.crop = VideoCropRect{
            static_cast<float>(pixelCrop.x) / displayWidth,
            static_cast<float>(pixelCrop.y) / displayHeight,
            static_cast<float>(pixelCrop.x + pixelCrop.width) / displayWidth,
            static_cast<float>(pixelCrop.y + pixelCrop.height) / displayHeight};
        state_.hasCrop = !fullSelection;
        state_.hasTrim = nextHasTrim;
        state_.trimIn = trimIn_;
        state_.trimOut = trimOut_;
        dirty_ = state_.hasCrop || state_.hasTrim;
        ApplyTrimRangeToPresenter();
        if (video != nullptr && state_.hasTrim && trimChanged) {
            video->SeekTo(trimIn_);
        }
        if (video != nullptr) {
            video->SetPaused(true);
        }
    } else if (video != nullptr && resumePlaybackOnCancel_) {
        video->SetPaused(false);
    }
    // 退出沿用与进入对称的画布过渡：起点是当前显示的编辑画布帧，
    // 终点按退出后的状态取浏览帧（有裁剪时收敛到裁剪放大预览，否则回到整幅铺满）。
    // 起点必须在清掉截取工具状态前记录，保证时长工具退出的首帧画面不跳动。
    exitTrimPanel_ = trimPanel_;
    BeginTransition(TransitionPhase::Exiting, BrowseCanvasFrame());
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    trimPanel_ = false;
    trimDragging_ = false;
    trimInDragging_ = false;
    mode_ = Mode::None;
    hoverAction_ = VideoDockAction::None;
    pressedAction_ = VideoDockAction::None;
    hoverHint_.Reset();
    cropDragging_ = false;
    cropTarget_ = CropTarget::None;
    hoverCropRatio_ = -1;
    hoverCropButton_ = 0;
    pressedCropButton_ = 0;
    hoverCropLength_ = false;
    trimHover_ = TrimPart::None;
    trimPressed_ = TrimPart::None;
    RequestRender();
}

void VideoEditController::ResetEdits() {
    if (mode_ != Mode::None || exporting_) {
        return;
    }
    state_ = {};
    dirty_ = false;
    cropRect_ = {};
    cropPreset_ = 0;
    trimIn_ = 0.0;
    trimOut_ = probe_.duration;
    if (VideoPresenter* video = session_.video()) {
        video->ClearPlaybackRange();
    }
    RequestRender();
}

void VideoEditController::ShowTrimTool() {
    if (mode_ != Mode::Editing || trimPanel_) {
        return;
    }
    trimPanel_ = true;
    trimDragging_ = false;
    trimInDragging_ = false;
    trimHover_ = TrimPart::None;
    trimPressed_ = TrimPart::None;
    if (VideoPresenter* video = session_.video()) {
        video->SetPaused(true);
        video->SeekTo(trimIn_);
    }
    RequestRender();
}

void VideoEditController::ShowCropTool() {
    if (mode_ != Mode::Editing || !trimPanel_) {
        return;
    }
    trimPanel_ = false;
    trimDragging_ = false;
    trimInDragging_ = false;
    trimHover_ = TrimPart::None;
    trimPressed_ = TrimPart::None;
    if (VideoPresenter* video = session_.video()) {
        video->SetPaused(true);
    }
    RequestRender();
}

void VideoEditController::ApplyTrimRangeToPresenter() {
    VideoPresenter* video = session_.video();
    if (video == nullptr) {
        return;
    }
    if (state_.hasTrim) {
        video->SetPlaybackRange(
            VideoPresenter::PlaybackRange{true, state_.trimIn, state_.trimOut});
    } else {
        video->ClearPlaybackRange();
    }
}

void VideoEditController::ApplyCropPreset(int preset) {
    cropPreset_ = std::clamp(preset, 0, 5);
    if (cropPreset_ == 0 || probe_.displayWidth <= 0 || probe_.displayHeight <= 0) {
        RequestRender();
        return;
    }
    const float videoAspect = static_cast<float>(probe_.displayWidth) /
                              static_cast<float>(probe_.displayHeight);
    float targetAspect = videoAspect;
    switch (cropPreset_) {
        case 2:
            targetAspect = 1.0f;
            break;
        case 3:
            targetAspect = 4.0f / 3.0f;
            break;
        case 4:
            targetAspect = 3.0f / 2.0f;
            break;
        case 5:
            targetAspect = 16.0f / 9.0f;
            break;
        default:
            break;
    }
    float width = 1.0f;
    float height = 1.0f;
    if (targetAspect >= videoAspect) {
        height = videoAspect / targetAspect;
    } else {
        width = targetAspect / videoAspect;
    }
    const float left = (1.0f - width) * 0.5f;
    const float top = (1.0f - height) * 0.5f;
    cropRect_ = VideoCropRect{left, top, left + width, top + height};
    RequestRender();
}

void VideoEditController::RequestOverwriteExport() {
    pressedAction_ = VideoDockAction::None;
    popup_ = Popup::Overwrite;
    RequestRender();
}

void VideoEditController::RequestSaveAsExport(std::function<void()> afterExport) {
    if (!CanSaveAs()) {
        SetStatus(DisabledReason(VideoDockAction::SaveAs), true);
        return;
    }
    pressedAction_ = VideoDockAction::None;
    const std::optional<std::wstring> path =
        PromptSaveVideoFile(hwnd_, StemOf(currentPath_) + L"-edited.mp4");
    if (!path) {
        return;
    }
    // 必须让保存框的覆盖确认与实际写入目标完全一致；不接受非 .mp4 名称后静默改名。
    if (_wcsicmp(GetExtension(*path).c_str(), L".mp4") != 0) {
        SetStatus(L"请使用 .mp4 扩展名保存视频", true);
        return;
    }
    const std::wstring& target = *path;
    if (!DroppedContentSummary().empty()) {
        afterExportAction_ = std::move(afterExport);
        pendingExportTarget_ = target;
        popup_ = Popup::DropItems;
        RequestRender();
        return;
    }
    afterExportAction_ = std::move(afterExport);
    StartExport(false, target);
}

std::wstring VideoEditController::DroppedContentSummary() const {
    std::wstring summary;
    const auto append = [&summary](const wchar_t* text) {
        if (!summary.empty()) {
            summary += L"、";
        }
        summary += text;
    };
    if (probe_.videoStreams > 1) {
        append(L"额外视频流（仅保留主视频流）");
    }
    if (probe_.audioStreams > 1) {
        append(L"多音轨（仅保留首条）");
    }
    if (probe_.audioChannels > 8) {
        append(L"超过 8 声道的音轨（将降混为 5.1）");
    }
    if (probe_.subtitleStreams > 0) {
        append(L"字幕");
    }
    if (probe_.attachments > 0) {
        append(L"附件");
    }
    if (probe_.chapters > 0) {
        append(L"章节");
    }
    return summary;
}

void VideoEditController::StartExport(bool overwrite, const std::wstring& target) {
    if (exporting_ || !dirty_ || !probe_.editable || mode_ != Mode::None) {
        afterExportAction_ = nullptr;
        return;
    }
    VideoPresenter* video = session_.video();
    if (video == nullptr || !video->Active() ||
        video->DisplayedPath() != video->CurrentPath()) {
        afterExportAction_ = nullptr;
        SetStatus(L"视频尚未就绪", true);
        return;
    }
    const VideoEditGeometry geometry = ComputeVideoEditGeometry(
        state_, probe_.displayWidth, probe_.displayHeight, probe_.duration,
        probe_.averageFrameRate);
    std::wstring encoderError;
    if (!HasH264MfEncoderForSize(geometry.outputWidth, geometry.outputHeight,
                                 encoderError)) {
        afterExportAction_ = nullptr;
        SetStatus(encoderError.empty() ? L"系统缺少可用的 H.264 编码器" : encoderError,
                  true);
        return;
    }
    // 导出面板接管界面：残留的进出编辑过渡立即收束，画面回到当前编辑状态的稳定预览。
    if (transitionPhase_ != TransitionPhase::None) {
        EndTransition();
        video->SetCropCanvas(false);
    }
    exportResumePosition_ = video->Position();
    exportResumePlaying_ = !video->Paused();
    freezeOverwrite_ = overwrite;
    freezeTarget_ = target;
    exporting_ = true;
    exportPhase_ = ExportPhase::Preparing;
    mode_ = Mode::Exporting;
    popup_ = Popup::None;
    exportPercent_ = 0;
    SetStatus(L"正在准备导出…", false);
    RequestRender();
    if (!video->RequestFreezeForExport([this](bool ok) { HandleFreezeDone(ok); })) {
        exporting_ = false;
        exportPhase_ = ExportPhase::None;
        mode_ = Mode::None;
        afterExportAction_ = nullptr;
        SetStatus(L"无法冻结当前画面，导出已取消", true);
        RequestRender();
    }
}

void VideoEditController::CancelExportWithConfirm() {
    if (!exporting_) {
        return;
    }
    if (exportPhase_ != ExportPhase::Running) {
        SetStatus(L"正在准备导出，请稍候", false);
        return;
    }
    if (!showDialog_) {
        return;
    }
    DialogRequest request;
    request.message = L"取消导出";
    request.detail = L"本次导出将被中断";
    request.buttons = {
        {L"取消导出", DialogButtonStyle::Danger},
        {L"继续", DialogButtonStyle::Secondary},
    };
    request.defaultButton = 1;
    request.cancelButton = 1;
    showDialog_(std::move(request), [this](int index) {
        if (index == 0 && exportContext_) {
            exportContext_->cancel.store(true);
            RequestRender();
        }
    });
}

bool VideoEditController::CanLeave(std::function<void()> proceed) {
    if (exporting_) {
        SetStatus(L"正在导出视频，请稍候", false);
        return false;
    }
    if (!dirty_) {
        if (mode_ == Mode::Editing) {
            ExitEdit(false);
        }
        return true;
    }
    // 已修改：先询问保存/放弃/返回；选择「返回」必须保留当前编辑工具与状态。
    if (!showDialog_ || !showDialog_(UnsavedDialogRequest(),
                                     [this, proceed](int index) {
                                         OnUnsavedLeaveResult(index, proceed);
                                     })) {
        SetStatus(L"无法显示确认弹窗，请先保存或重置编辑", true);
    }
    return false;
}

bool VideoEditController::RequestClose() {
    if (exporting_ && exportPhase_ != ExportPhase::Running) {
        SetStatus(L"正在准备导出，请稍候", true);
        return false;
    }
    if (exporting_) {
        DialogRequest request;
        request.message = L"正在导出视频";
        request.detail = L"退出将取消本次导出";
        request.buttons = {
            {L"退出", DialogButtonStyle::Danger},
            {L"返回", DialogButtonStyle::Secondary},
        };
        request.defaultButton = 1;
        request.cancelButton = 1;
        if (!showDialog_ || !showDialog_(std::move(request), [this](int index) {
                if (index == 0) {
                    CancelExportAndClose();
                }
            })) {
            SetStatus(L"正在导出视频，请稍候", true);
        }
        return false;
    }
    if (popup_ != Popup::None) {
        popup_ = Popup::None;
        afterExportAction_ = nullptr;
        RequestRender();
        return false;
    }
    if (!dirty_) {
        if (mode_ == Mode::Editing) {
            ExitEdit(false);
        }
        return true;
    }
    if (!showDialog_ || !showDialog_(UnsavedDialogRequest(), [this](int index) {
            OnUnsavedCloseResult(index);
        })) {
        SetStatus(L"无法显示确认弹窗，请先保存或重置编辑", true);
    }
    return false;
}

void VideoEditController::OnUnsavedCloseResult(int index) {
    if (index == kUnsavedSave) {
        if (mode_ == Mode::Editing) {
            ExitEdit(true);
            if (mode_ == Mode::Editing) {
                return;
            }
        }
        RequestSaveAsExport([this] { PostMessageW(hwnd_, WM_CLOSE, 0, 0); });
    } else if (index == kUnsavedDiscard) {
        if (mode_ == Mode::Editing) {
            ExitEdit(false);
        }
        DiscardEditsAndClose();
    }
}

void VideoEditController::OnUnsavedLeaveResult(int index, std::function<void()> proceed) {
    if (index == kUnsavedSave) {
        if (mode_ == Mode::Editing) {
            ExitEdit(true);
            if (mode_ == Mode::Editing) {
                return;
            }
        }
        RequestSaveAsExport(std::move(proceed));
    } else if (index == kUnsavedDiscard) {
        if (mode_ == Mode::Editing) {
            ExitEdit(false);
        }
        ResetSessionState();
        ApplyTrimRangeToPresenter();
        RequestRender();
        if (proceed) {
            proceed();
        }
    }
}

void VideoEditController::CancelExportAndClose() {
    if (exportContext_) {
        exportContext_->cancel.store(true);
        WaitForThread(exportThread_, exportContext_->done, 3000);
        exportContext_.reset();
    }
    exporting_ = false;
    mode_ = Mode::None;
    DiscardEditsAndClose();
}

void VideoEditController::DiscardEditsAndClose() {
    ResetSessionState();
    ApplyTrimRangeToPresenter();
    RequestRender();
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

void VideoEditController::PrepareForShutdown() {
    if (!exporting_) {
        return;
    }
    StopResumeTimeout();
    if (VideoPresenter* video = session_.video()) {
        video->CancelPendingCallbacks();
    }
    if (exportContext_) {
        exportContext_->cancel.store(true);
        WaitForThread(exportThread_, exportContext_->done, 3000);
        exportContext_.reset();
    }
    exporting_ = false;
    exportPhase_ = ExportPhase::None;
    pendingExportResult_.reset();
    afterExportAction_ = nullptr;
    mode_ = Mode::None;
    RequestRender();
}

void VideoEditController::OnVideoRestored() {
    if (mode_ != Mode::Editing) {
        return;
    }
    if (VideoPresenter* video = session_.video()) {
        video->SetPaused(true);
        video->SetCropCanvas(true);
        ApplyTrimRangeToPresenter();
        if (trimPanel_) {
            video->SeekTo(trimIn_);
        }
    }
}

bool VideoEditController::IsEditing() const {
    return mode_ != Mode::None || popup_ != Popup::None;
}

bool VideoEditController::IsExporting() const { return exporting_; }

bool VideoEditController::EditCanvasActive() const {
    // 退出过渡期间画面仍从编辑画布收敛，背景保持编辑画布直到过渡收束。
    return IsEditing() || exporting_ || transitionPhase_ == TransitionPhase::Exiting;
}

float VideoEditController::CropReservedPixels() const {
    if (mode_ != Mode::Editing) {
        return 0.0f;
    }
    // 时长工具使用 64 DIP 高的截取条，让出高度需覆盖截取条。
    const float barHeight = trimPanel_ ? 64.0f * dpiScale_ : 0.0f;
    return std::max(VideoCropReservedPixels(dpiScale_), barHeight);
}

bool VideoEditController::SuppressStandardBar() const {
    return mode_ == Mode::Editing || exporting_;
}

const VideoCropRect* VideoEditController::PreviewCrop() const {
    return state_.hasCrop && mode_ != Mode::Editing ? &state_.crop : nullptr;
}

void VideoEditController::SetDpiScale(float scale) {
    dpiScale_ = std::max(1.0f, scale);
    CreateTextFormats();
    RequestRender();
}

bool VideoEditController::Reinitialize(ID2D1DeviceContext* context) {
    ShutdownVisuals();
    context_ = context;
    if (!dwriteFactory_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(
                                           dwriteFactory_.GetAddressOf())))) {
            return false;
        }
    }
    CreateVisuals();
    CreateTextFormats();
    if (!HasVisuals()) {
        return false;
    }
    RequestRender();
    return true;
}

void VideoEditController::RequestRender() {
    if (requestRender_) {
        requestRender_();
    }
}

void VideoEditController::SetStatus(std::wstring text, bool error) {
    if (setStatus_) {
        setStatus_(std::move(text), error);
    }
}

}  // namespace mediapeek
