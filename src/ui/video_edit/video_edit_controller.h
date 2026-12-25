#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <wrl/client.h>

#include <condition_variable>

#include "domain/video/edit/video_edit_state.h"
#include "domain/video/edit/video_probe.h"
#include "domain/video/export/video_export_plan.h"
#include "ui/widgets/hover_hint.h"
#include "ui/widgets/modal_dialog.h"
#include "presentation/design/video_edit_layout.h"

namespace mediapeek {

class MediaSession;

// 视频编辑会话：探测、裁剪、截取、导出、守卫与恢复。
class VideoEditController {
public:
    using RenderCallback = std::function<void()>;
    using StatusCallback = std::function<void(std::wstring, bool)>;

    VideoEditController(HWND hwnd, MediaSession& session);
    ~VideoEditController();

    VideoEditController(const VideoEditController&) = delete;
    VideoEditController& operator=(const VideoEditController&) = delete;

    bool Initialize(ID2D1DeviceContext* context, RenderCallback requestRender,
                    StatusCallback setStatus, ShowDialogCallback showDialog);
    void Shutdown();
    void SetDpiScale(float scale);
    bool Reinitialize(ID2D1DeviceContext* context);

    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void DrawOverlay(ID2D1DeviceContext* context, float width, float height, float topBar);
    // 进出编辑会话的画布过渡：由主窗口渲染循环逐帧推进，与呈现节拍同步。
    void UpdateTransition();
    bool TransitionActive() const { return transitionPhase_ != TransitionPhase::None; }
    // 本帧画布过渡帧；返回 true 时视频绘制必须按该帧执行，保证与裁剪遮罩同源。
    bool TransitionDrawFrame(VideoCanvasFrame& frame) const;

    void OnMediaOpened();
    void OnMediaCleared();

    // 裁剪模式占用的窗口底部高度；其余模式为 0。
    float CropReservedPixels() const;
    // 标准视频控制条是否让位给裁剪底栏、截取条或导出进度。
    bool SuppressStandardBar() const;
    bool IsEditing() const;
    bool IsExporting() const;
    // 退出过渡期间仍占用编辑画布背景，直到画面收敛回浏览态。
    bool EditCanvasActive() const;

    // 已应用裁剪的预览子矩形；未裁剪或正在裁剪编辑时返回 nullptr。
    const VideoCropRect* PreviewCrop() const;

    bool CanLeave(std::function<void()> proceed);
    bool RequestClose();
    void PrepareForShutdown();
    // 设备恢复后按当前模式恢复暂停与区间预览。
    void OnVideoRestored();

private:
    enum class Mode { None, Editing, Exporting };
    enum class ExportPhase { None, Preparing, Running, Resuming };
    enum class Popup { None, Overwrite, DropItems };
    enum class TransitionPhase { None, Entering, Exiting };
    enum class CropTarget {
        None,
        Move,
        Left,
        Right,
        Top,
        Bottom,
        TopLeft,
        TopRight,
        BottomLeft,
        BottomRight,
    };
    enum class TrimPart { None, Play, Track, InHandle, OutHandle, CropTool, Cancel, Apply };
    enum class ConfirmPart { None, Primary, Cancel };

    struct ExportResult {
        bool ok = false;
        bool cancelled = false;
        bool overwrite = false;
        std::wstring target;
        std::wstring error;
    };

    // 进出编辑会话的过渡时长统一取自 interaction_policy.h（kEditTransitionMs）。

    struct ProbeRequest {
        std::wstring path;
        uint64_t generation = 0;
        std::chrono::steady_clock::time_point readyAt{};
        std::shared_ptr<std::atomic<bool>> cancel;
    };

    // 工作线程只持有该共享状态，控制器销毁后仍可安全收尾。
    struct ProbeContext {
        HWND hwnd = nullptr;
        std::mutex requestMutex;
        std::condition_variable requestCv;
        std::optional<ProbeRequest> request;
        std::shared_ptr<std::atomic<bool>> activeCancel;
        std::atomic<bool> stop{false};
        std::mutex resultMutex;
        VideoProbeInfo result;
        bool resultReady = false;
        std::atomic<bool> done{false};
    };

    struct ExportContext {
        HWND hwnd = nullptr;
        std::wstring sourcePath;
        uint64_t generation = 0;
        bool overwrite = false;
        std::wstring target;
        VideoEditState state;
        std::atomic<bool> cancel{false};
        std::mutex resultMutex;
        ExportResult result;
        bool resultReady = false;
        std::atomic<bool> done{false};
    };

    bool HandleProbeMessage();
    bool HandleExportProgress(WPARAM wParam);
    void HandleFreezeDone(bool ok);
    void HandleResumeDone(bool ok);
    void StopResumeTimeout();
    void QueueProbe(const std::wstring& path, uint64_t generation, uint64_t delayMs = 0);
    static void ProbeWorker(std::shared_ptr<ProbeContext> context);
    static void ExportWorker(std::shared_ptr<ExportContext> context);
    static bool WaitForThread(std::thread& thread, const std::atomic<bool>& done,
                              int timeoutMs);

    bool HandleDockMessage(UINT message, LPARAM lParam);
    bool HandleCropMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandleTrimMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandleExportingMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandlePopupMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void ApplyDockAction(VideoDockAction action);
    void EnterEdit();
    void ExitEdit(bool apply);
    // 过渡以画布帧插值推进：起点取当前显示帧，终点取进入编辑或退出后的目标帧。
    void BeginTransition(TransitionPhase phase, const VideoCanvasFrame& target);
    void EndTransition();
    VideoCanvasFrame BrowseCanvasFrame() const;
    VideoCanvasFrame EditCanvasFrame() const;
    VideoCanvasFrame CurrentCanvasFrame() const;
    static float EaseOutCubic(float t);
    static float SmoothStep(float t);
    void ResetEdits();
    void ShowTrimTool();
    void ShowCropTool();
    void ApplyCropPreset(int preset);

    void RequestOverwriteExport();
    void RequestSaveAsExport(std::function<void()> afterExport);
    void OnUnsavedCloseResult(int index);
    void OnUnsavedLeaveResult(int index, std::function<void()> proceed);
    void CancelExportAndClose();
    void DiscardEditsAndClose();
    void StartExport(bool overwrite, const std::wstring& target);
    void HandleExportFinished();
    void CancelExportWithConfirm();
    void ApplyTrimRangeToPresenter();
    std::wstring DroppedContentSummary() const;

    bool CanEdit() const;
    bool CanSave() const;
    bool CanSaveAs() const;
    std::wstring DisabledReason(VideoDockAction action) const;

    VideoEditLayout Layout() const;
    VideoCropLayout CropLayout() const;
    VideoTrimLayout TrimLayout() const;
    VideoExportLayout ExportLayout() const;
    VideoConfirmLayout ConfirmLayout() const;
    D2D1_RECT_F VideoContentRect() const;

    CropTarget HitTestCrop(float x, float y) const;
    void UpdateCropDrag(float x, float y);
    void ClampCropRect();
    PixelCrop CurrentPixelCrop() const;

    void DrawDock(ID2D1DeviceContext* context, float opacity = 1.0f);
    void DrawCropMode(ID2D1DeviceContext* context);
    void DrawTrimMode(ID2D1DeviceContext* context, float opacity = 1.0f);
    void DrawExporting(ID2D1DeviceContext* context);
    void DrawConfirmPopup(ID2D1DeviceContext* context);
    void DrawCropFrame(ID2D1DeviceContext* context, const D2D1_RECT_F& video,
                       const D2D1_RECT_F& frame, float opacity);
    void DrawGlassChip(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
                       bool highlighted, bool strong, float opacity = 1.0f);
    // 裁剪底栏整组绘制前统一设置透明度，保证玻璃与文字同步淡入淡出。
    void SetCropBarOpacity(float opacity);

    void CreateVisuals();
    // 设备相关画刷必须全部创建成功，否则界面会静默缺失且仍可命中。
    bool HasVisuals() const;
    void ShutdownVisuals();
    void CreateTextFormats();
    void RequestRender();
    void SetStatus(std::wstring text, bool error);
    void ResetSessionState();

    HWND hwnd_ = nullptr;
    MediaSession& session_;
    RenderCallback requestRender_;
    StatusCallback setStatus_;
    ShowDialogCallback showDialog_;

    VideoProbeInfo probe_;
    bool probeReady_ = false;
    uint64_t generation_ = 0;
    std::wstring currentPath_;

    std::shared_ptr<ProbeContext> probeContext_;
    std::thread probeThread_;

    VideoEditState state_;
    bool dirty_ = false;
    Mode mode_ = Mode::None;
    Popup popup_ = Popup::None;
    // 导出成功后要执行的动作：关窗或继续被暂缓的媒体切换。
    std::function<void()> afterExportAction_;

    VideoCropRect cropRect_{};
    int cropPreset_ = 0;
    CropTarget cropTarget_ = CropTarget::None;
    D2D1_POINT_2F cropDragLast_{};
    // 拖拽起点快照：Esc 或捕获丢失时恢复按下前的裁剪框/时长区间。
    VideoCropRect cropDragStartRect_{};
    bool cropDragging_ = false;
    bool hoverCropLength_ = false;

    double trimIn_ = 0.0;
    double trimOut_ = 0.0;
    double trimDragStartIn_ = 0.0;
    double trimDragStartOut_ = 0.0;
    bool trimPanel_ = false;
    TrimPart trimHover_ = TrimPart::None;
    TrimPart trimPressed_ = TrimPart::None;
    bool trimDragging_ = false;
    bool trimInDragging_ = false;
    bool resumePlaybackOnCancel_ = false;

    bool exporting_ = false;
    ExportPhase exportPhase_ = ExportPhase::None;
    std::shared_ptr<ExportContext> exportContext_;
    std::thread exportThread_;
    int exportPercent_ = 0;
    std::wstring pendingExportTarget_;
    double exportResumePosition_ = 0.0;
    bool exportResumePlaying_ = false;
    bool freezeOverwrite_ = false;
    std::wstring freezeTarget_;
    std::optional<ExportResult> pendingExportResult_;
    std::jthread resumeTimeoutThread_;

    VideoDockAction hoverAction_ = VideoDockAction::None;
    VideoDockAction pressedAction_ = VideoDockAction::None;
    HoverHintGate hoverHint_;
    // 进出编辑的画布过渡状态：raw 为线性时间进度，ease 为缓动后的几何进度。
    TransitionPhase transitionPhase_ = TransitionPhase::None;
    ULONGLONG transitionStartMs_ = 0;
    float transitionRaw_ = 0.0f;
    float transitionEase_ = 0.0f;
    VideoCanvasFrame transitionFrom_{};
    VideoCanvasFrame transitionTo_{};
    // 退出过渡开始时的窗口客户区尺寸；尺寸变化时立即收束过渡，避免帧几何与窗口错位。
    float transitionClientWidth_ = 0.0f;
    float transitionClientHeight_ = 0.0f;
    // 退出时若停留在时长工具，底栏按截取条样式淡出而不是切回裁剪底栏。
    bool exitTrimPanel_ = false;
    int hoverCropRatio_ = -1;
    int hoverCropButton_ = 0;
    int pressedCropButton_ = 0;
    bool hoverExportCancel_ = false;
    ConfirmPart hoverConfirm_ = ConfirmPart::None;
    ConfirmPart pressedConfirm_ = ConfirmPart::None;

    float topBarHeight_ = 56.0f;
    float dpiScale_ = 1.0f;

    Microsoft::WRL::ComPtr<ID2D1DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hairlineBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dockHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dockPressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> buttonHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush_;
    // 亮场浅灰按钮（确认弹层主按钮）上的深色文字。
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkTextBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> inverseBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dimBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> gridBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> errorBrush_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> labelFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> valueFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> buttonFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> smallFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> detailFormat_;
};

}  // namespace mediapeek
