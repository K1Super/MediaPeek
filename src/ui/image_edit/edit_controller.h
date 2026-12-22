#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include "foundation/diagnostics/perf.h"
#include "domain/edit/crop_geometry.h"
#include "domain/edit/edit_geometry.h"
#include "domain/image/image_data.h"
#include "presentation/design/edit_overlay_layout.h"
#include "ui/widgets/hover_hint.h"
#include "ui/session/media_session.h"
#include "ui/widgets/modal_dialog.h"
#include "presentation/interaction/view_state.h"

namespace mediapeek {

// 照片编辑控制器：不设独立编辑页面，工具条常驻于画面顶部，裁剪为独立模式。
class EditController {
public:
    EditController(HWND hwnd, MediaSession& session, ViewState& viewState);
    ~EditController();

    EditController(const EditController&) = delete;
    EditController& operator=(const EditController&) = delete;

    bool Initialize(HINSTANCE instance, ID2D1DeviceContext* context,
                    std::function<void()> requestRender,
                    std::function<void(std::wstring, bool)> setStatus,
                    ShowDialogCallback showDialog,
                    std::function<void()> onSaved);
    void Shutdown();
    void SetDpiScale(float scale);
    bool Reinitialize(ID2D1DeviceContext* context);

    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    // 新图像就绪 / 保存后静默重载完成。
    void OnImageReady();
    void OnImageReloaded();
    // 切换媒体时立即失效旧图来源，避免解码失败等场景沿用上一张照片的编辑态。
    void OnMediaOpened();

    bool saving() const { return saving_; }
    bool cropping() const { return cropping_; }
    bool dirty() const { return dirty_; }
    bool has_source() const { return hasSource_; }
    // 正在编辑或等待确认时禁止滚轮切换媒体。
    bool Busy() const { return saving_ || cropping_ || popup_ != EditPopup::None; }
    // 裁剪底栏占用的窗口底部高度，裁剪时画面视口需上移让出空间。
    float CropReservedPixels() const;

    // 离开当前图像前确认未保存修改；返回 true 表示允许立即继续。
    bool CanLeave(std::function<void()> proceed);
    bool RequestClose();
    void PrepareForShutdown();

    bool HasPreview() const;
    D2D1_MATRIX_3X2_F PreviewMatrix() const;
    // 预览输出画布尺寸；绘制时必须裁剪到该矩形，否则裁剪预览会显示画布外原图。
    bool PreviewOutputSize(uint32_t& width, uint32_t& height) const;
    void DrawOverlay(ID2D1DeviceContext* context, float width, float height, float topBar);
    // 进入裁剪的画布过渡：由主窗口渲染循环逐帧推进，与呈现节拍同步。
    void UpdateTransition();
    bool TransitionActive() const { return transitionActive_; }
    // 过渡期间返回插值后的纹理→屏幕总变换；返回 false 表示按常规预览矩阵绘制。
    bool AnimatedPreviewTransform(const D2D1_MATRIX_3X2_F& viewTransform,
                                  D2D1_MATRIX_3X2_F& transform) const;

private:
    struct SaveResult;
    struct SaveTaskState;

    // 相似变换分解结果：用于进入裁剪时平滑插值缩放、旋转与平移。
    struct TransitionTransform {
        float angle = 0.0f;
        float scale = 1.0f;
        float dx = 0.0f;
        float dy = 0.0f;
        bool mirrored = false;
    };

    void BeginCropTransition();
    void EndCropTransition();
    static void DecomposeTransition(const D2D1_MATRIX_3X2_F& matrix, TransitionTransform& out);
    static D2D1_MATRIX_3X2_F ComposeTransition(const TransitionTransform& params);
    static D2D1_MATRIX_3X2_F InvertMatrix(const D2D1_MATRIX_3X2_F& matrix);
    static float EaseOutCubic(float t);
    static float SmoothStep(float t);
    bool InterpolateTransition(const D2D1_MATRIX_3X2_F& viewTransform,
                               D2D1_MATRIX_3X2_F& transform) const;
    // 裁剪内容坐标到屏幕的变换；过渡期间与照片绘制使用同一插值结果。
    D2D1_MATRIX_3X2_F CropDisplayTransform() const;

    void RefreshSource();
    // 工具条常驻：只要当前是非视频媒体就展示，不可编辑的格式仅弱化对应按钮。
    bool HasCurrentMedia() const;
    bool ToolbarBusy() const;
    bool ToolbarActionEnabled(EditAction action) const;
    void ResetState();
    void RecomputeDirty();
    void SyncViewToState();
    void RequestRender();
    void ApplyAction(EditAction action);

    void Rotate(int quarters);
    void Flip(bool horizontal);
    void EnterCrop();
    void ExitCrop(bool apply);
    void ApplyCropPreset(int preset);

    void RequestSave();
    void RequestSaveAs();
    void StartOverwriteSave(bool allowLossy);
    void StartSaveAs(const std::wstring& targetPath, bool allowLossy);
    void BeginSave(const std::wstring& sourcePath, const std::wstring& destinationPath,
                   bool overwrite, bool allowLossy, const std::wstring& finalTarget);
    void HandleSaveFinished(SaveResult* result);
    void DiscardPendingSaveResult();
    void OnLeaveDialogResult(int index, std::function<void()> proceed);
    void CancelSaveAndClose();
    bool SkipConfirmation() const;
    void PersistSkipConfirmation(bool value);
    bool RequiresJpegReencode() const;
    bool WithinMemoryBudget() const;
    std::wstring DefaultSaveName(const std::wstring& extension) const;

    bool HandleToolbarMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool HandleCropMessage(UINT message, WPARAM wParam, LPARAM lParam);
    EditOverlayLayout Layout() const;
    void UpdateHover(float x, float y);
    void SetAngleFromTrack(const EditOverlayLayout& layout, float x);
    void SetAngleDegrees(double degrees);
    void RefreshCropCanvas();
    void ClampCropRectToCanvas();

    void CreateVisuals();
    void ShutdownVisuals();
    void CreateTextFormats();
    void DrawToolbar(ID2D1DeviceContext* context, const EditOverlayLayout& layout,
                     float opacity = 1.0f);
    void DrawSaveBar(ID2D1DeviceContext* context, const EditOverlayLayout& layout);
    void DrawAnglePopup(ID2D1DeviceContext* context, const EditOverlayLayout& layout);
    void DrawConfirmPopup(ID2D1DeviceContext* context, const EditOverlayLayout& layout);
    void DrawCropOverlay(ID2D1DeviceContext* context, const EditOverlayLayout& layout,
                         float opacity);
    void DrawCropBar(ID2D1DeviceContext* context, const EditOverlayLayout& layout,
                     float opacity);
    const ImageBitmap* CurrentImage() const;

    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    MediaSession& session_;
    ViewState& viewState_;
    std::function<void()> requestRender_;
    std::function<void(std::wstring, bool)> setStatus_;
    std::function<void()> onSaved_;
    ShowDialogCallback showDialog_;
    // 保存成功后要继续执行的媒体切换；取消保存或离开流程时清空。
    std::function<void()> pendingLeaveAction_;

    SourceCaps caps_{};
    EditState state_{};
    bool hasSource_ = false;
    bool dirty_ = false;
    // 覆盖保存成功后到静默重载完成前，继续显示已保存的变换，避免闪回旧画面。
    bool savedPreview_ = false;

    EditPopup popup_ = EditPopup::None;
    bool skipConfirmation_ = false;
    bool popupSkip_ = false;
    bool angleDragging_ = false;

    bool cropping_ = false;
    // 进入裁剪前的已提交状态；取消裁剪时整体回滚，避免会话内的旋转、翻转与角度残留。
    EditState cropSessionState_{};
    // 进入裁剪的画布过渡：raw 为线性时间进度，transitionEase_ 为缓动后的几何进度。
    static constexpr ULONGLONG kCropTransitionMs = 260;
    bool transitionActive_ = false;
    ULONGLONG transitionStartMs_ = 0;
    float transitionRaw_ = 0.0f;
    float transitionEase_ = 0.0f;
    TransitionTransform transitionFrom_{};
    CropRect cropRect_{};
    float cropCanvasWidth_ = 0.0f;
    float cropCanvasHeight_ = 0.0f;
    int cropPreset_ = 0;
    bool cropDragging_ = false;
    CropHit cropDragHit_ = CropHit::None;
    D2D1_POINT_2F cropDragLast_{};

    EditAction hoverAction_ = EditAction::None;
    EditAction pressedAction_ = EditAction::None;
    CropHit hoverCropHit_ = CropHit::None;
    int hoverCropTransform_ = -1;
    int hoverCropRatio_ = -1;
    int hoverCropButton_ = 0;  // 0 无、1 取消、2 应用
    bool hoverSaveCancel_ = false;
    HoverHintGate hoverHint_;
    float topBarHeight_ = 56.0f;

    bool saving_ = false;
    int savePercent_ = 0;
    std::wstring saveStatus_;
    bool closeAfterSave_ = false;
    std::thread saveThread_;
    std::atomic<bool> saveCancel_{false};
    Stopwatch saveStopwatch_;

    Microsoft::WRL::ComPtr<ID2D1DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hairlineBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pressedBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> buttonHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> surfaceBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glassPanelBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glassBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glassHoverBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glassStrongBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glassBorderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glassBorderStrongBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> inverseBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dimBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> gridBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> errorBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> disabledBrush_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> labelFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> valueFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> buttonFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> smallFormat_;
    float dpiScale_ = 1.0f;
};

}  // namespace mediapeek
