#include "ui/image_edit/edit_controller.h"

#include <algorithm>
#include <optional>
#include <utility>

#include <winreg.h>

#include "foundation/diagnostics/perf_log.h"
#include "domain/edit/save_pipeline.h"
#include "foundation/platform/file_commit.h"
#include "foundation/platform/path_utils.h"
#include "foundation/platform/temp_journal.h"
#include "foundation/shell/file_dialog.h"
#include "presentation/design/edit_icons.h"
#include "presentation/design/ui_theme.h"

namespace mediapeek {
namespace {

constexpr wchar_t kEditPreferencesKey[] = L"Software\\MediaPeek\\Edit";

bool ReadSkipOverwriteConfirmation() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kEditPreferencesKey, L"SkipOverwriteConfirmation",
                     RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return false;
    }
    return value != 0;
}

void WriteSkipOverwriteConfirmation(bool value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kEditPreferencesKey, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    const DWORD data = value ? 1 : 0;
    RegSetValueExW(key, L"SkipOverwriteConfirmation", 0, REG_DWORD,
                   reinterpret_cast<const BYTE*>(&data), sizeof(data));
    RegCloseKey(key);
}

std::wstring StemOf(const std::wstring& path) {
    const std::wstring name = GetFileName(path);
    const size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

std::wstring ContainerExtension(SourceContainer container) {
    switch (container) {
        case SourceContainer::Jpeg:
            return L".jpg";
        case SourceContainer::Bmp:
            return L".bmp";
        case SourceContainer::Tiff:
            return L".tif";
        default:
            return L".png";
    }
}

// 未保存确认卡片的按钮顺序与结果索引一一对应。
enum UnsavedDialogChoice {
    kUnsavedSave = 0,
    kUnsavedDiscard = 1,
    kUnsavedBack = 2,
};

DialogRequest UnsavedDialogRequest() {
    DialogRequest request;
    request.message = L"当前照片有未保存的修改";
    request.detail = L"未保存的修改将丢失";
    request.buttons = {
        {L"保存", DialogButtonStyle::Primary},
        {L"放弃", DialogButtonStyle::Danger},
        {L"返回", DialogButtonStyle::Secondary},
    };
    request.defaultButton = kUnsavedSave;
    request.cancelButton = kUnsavedBack;
    return request;
}

}  // namespace

EditController::EditController(HWND hwnd, MediaSession& session, ViewState& viewState)
    : hwnd_(hwnd), session_(session), viewState_(viewState) {}

EditController::~EditController() { Shutdown(); }

bool EditController::Initialize(HINSTANCE instance, ID2D1DeviceContext* context,
                                std::function<void()> requestRender,
                                std::function<void(std::wstring, bool)> setStatus,
                                ShowDialogCallback showDialog,
                                std::function<void()> onSaved) {
    instance_ = instance;
    TempJournal::CleanupStale();
    requestRender_ = std::move(requestRender);
    setStatus_ = std::move(setStatus);
    showDialog_ = std::move(showDialog);
    onSaved_ = std::move(onSaved);
    hoverHint_.Attach(hwnd_, kEditHintTimerId, [this] { RequestRender(); });
    skipConfirmation_ = ReadSkipOverwriteConfirmation();
    dpiScale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    if (dpiScale_ < 1.0f) {
        dpiScale_ = 1.0f;
    }
    context_ = context;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(
                                       dwriteFactory_.GetAddressOf())))) {
        return false;
    }
    CreateVisuals();
    CreateTextFormats();
    return HasVisuals();
}

void EditController::Shutdown() {
    saveCancel_.store(true);
    if (saveThread_.joinable()) {
        saveThread_.join();
    }
    DiscardPendingSaveResult();
    ShutdownVisuals();
    dwriteFactory_.Reset();
    context_.Reset();
    cropping_ = false;
    EndCropTransition();
    saving_ = false;
    dirty_ = false;
    hasSource_ = false;
}

void EditController::CreateVisuals() {
    if (!context_) {
        return;
    }
    const auto create = [this](uint32_t color, float alpha,
                               Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& brush) {
        context_->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush);
    };
    // 右侧 dock、裁剪底栏、保存条与弹层统一采用视频同款暗场玻璃，内部墨色切换为浅色。
    create(kDarkTextColor, kDarkTextAlpha, textBrush_);
    create(kDarkTextColor, kDarkSecondaryTextAlpha, secondaryBrush_);
    create(kDarkTextColor, kDarkHairlineAlpha, hairlineBrush_);
    create(kDarkTextColor, kDarkHoverFillAlpha, hoverBrush_);
    create(kDarkTextColor, kDarkPressedFillAlpha, pressedBrush_);
    create(kButtonPrimaryColor, 1.0f, buttonPrimaryBrush_);
    create(kButtonPrimaryHoverColor, 1.0f, buttonHoverBrush_);
    create(kTextColor, 1.0f, darkTextBrush_);
    create(kCanvasColor, 1.0f, inverseBrush_);
    create(0x000000, 0.32f, dimBrush_);
    create(kCanvasColor, 0.55f, gridBrush_);
    create(kDarkDangerColor, 1.0f, errorBrush_);
    create(kDarkTextColor, kDarkMutedTextAlpha, disabledBrush_);
}

void EditController::ShutdownVisuals() {
    labelFormat_.Reset();
    valueFormat_.Reset();
    buttonFormat_.Reset();
    smallFormat_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    hairlineBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    buttonPrimaryBrush_.Reset();
    buttonHoverBrush_.Reset();
    darkTextBrush_.Reset();
    inverseBrush_.Reset();
    dimBrush_.Reset();
    gridBrush_.Reset();
    errorBrush_.Reset();
    disabledBrush_.Reset();
}

void EditController::CreateTextFormats() {
    labelFormat_.Reset();
    valueFormat_.Reset();
    buttonFormat_.Reset();
    smallFormat_.Reset();
    if (!dwriteFactory_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &labelFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.5f * scale, L"zh-CN", &valueFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * scale, L"zh-CN", &buttonFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     11.0f * scale, L"zh-CN", &smallFormat_);
    const auto configure = [](IDWriteTextFormat* format, DWRITE_TEXT_ALIGNMENT alignment) {
        if (format != nullptr) {
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetTextAlignment(alignment);
        }
    };
    configure(labelFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
    configure(valueFormat_.Get(), DWRITE_TEXT_ALIGNMENT_TRAILING);
    configure(buttonFormat_.Get(), DWRITE_TEXT_ALIGNMENT_CENTER);
    configure(smallFormat_.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
}

void EditController::SetDpiScale(float scale) {
    dpiScale_ = std::max(1.0f, scale);
    CreateTextFormats();
    RequestRender();
}

bool EditController::Reinitialize(ID2D1DeviceContext* context) {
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

bool EditController::HasVisuals() const {
    return context_ && textBrush_ && secondaryBrush_ && hairlineBrush_ && hoverBrush_ &&
           pressedBrush_ && buttonPrimaryBrush_ && buttonHoverBrush_ && darkTextBrush_ &&
           inverseBrush_ && dimBrush_ && gridBrush_ && errorBrush_ && disabledBrush_ &&
           labelFormat_ && valueFormat_ && buttonFormat_ && smallFormat_;
}

void EditController::RequestRender() {
    if (requestRender_) {
        requestRender_();
    }
}

const ImageBitmap* EditController::CurrentImage() const { return session_.image(); }

float EditController::CropReservedPixels() const {
    return cropping_ ? 60.0f * std::max(1.0f, dpiScale_) : 0.0f;
}

bool EditController::EditCanvasActive() const {
    // 退出过渡期间画面仍从裁剪画布收敛，背景保持编辑画布直到过渡收束。
    return cropping_ || saving_ || (transitionActive_ && transitionExiting_);
}

float EditController::BackgroundDotOpacity() const {
    if (!transitionActive_) {
        return 1.0f;
    }
    if (transitionExiting_) {
        return 1.0f - SmoothStep(transitionRaw_ / 0.5f);
    }
    return SmoothStep((transitionRaw_ - 0.5f) / 0.5f);
}

float EditController::BackgroundDecorationOpacity() const {
    if (!transitionActive_) {
        return cropping_ ? 0.0f : 1.0f;
    }
    if (transitionExiting_) {
        return EaseOutCubic(transitionRaw_ / 0.45f);
    }
    return 1.0f - EaseOutCubic(transitionRaw_ / 0.45f);
}

void EditController::RefreshSource() {
    const ImageBitmap* image = CurrentImage();
    hasSource_ = image != nullptr && !session_.current_path().empty() &&
                 session_.CanEditCurrent();
    if (!hasSource_) {
        state_ = EditState{};
        dirty_ = false;
        cropping_ = false;
        popup_ = EditPopup::None;
        angleDragging_ = false;
        cropDragging_ = false;
        return;
    }
    caps_ = session_.source_caps();
    if (caps_.logicalWidth == 0 || caps_.logicalHeight == 0) {
        caps_.storedWidth = image->width;
        caps_.storedHeight = image->height;
        caps_.logicalWidth = image->width;
        caps_.logicalHeight = image->height;
        caps_.orientation = 1;
    }
}

void EditController::OnImageReady() {
    RefreshSource();
    ResetState();
    SyncViewToState();
}

void EditController::OnImageReloaded() {
    RefreshSource();
    ResetState();
    SyncViewToState();
}

void EditController::OnMediaOpened() {
    // 新文件可能解码失败，此时不会再有 OnImageReady；先整体失效旧来源与旧编辑态。
    hasSource_ = false;
    caps_ = SourceCaps{};
    ResetState();
}

bool EditController::HasCurrentMedia() const {
    return !session_.current_path().empty() && !session_.CurrentIsVideo();
}

bool EditController::ToolbarBusy() const { return saving_ || session_.reload_pending(); }

bool EditController::ToolbarActionEnabled(EditAction action) const {
    return EditToolbarActionEnabled(action, hasSource_, HasCurrentMedia(), ToolbarBusy());
}

bool EditController::SkipConfirmation() const { return skipConfirmation_; }

void EditController::PersistSkipConfirmation(bool value) { WriteSkipOverwriteConfirmation(value); }

std::wstring EditController::DefaultSaveName(const std::wstring& extension) const {
    return StemOf(session_.current_path()) + L"_edited" + extension;
}

void EditController::RequestSave() {
    if (!hasSource_ || saving_ || session_.reload_pending()) {
        return;
    }
    if (!dirty_) {
        if (setStatus_) {
            setStatus_(L"没有可保存的修改", false);
        }
        return;
    }
    if (!WithinMemoryBudget()) {
        return;
    }
    popup_ = EditPopup::None;
    if (skipConfirmation_) {
        StartOverwriteSave(RequiresJpegReencode());
    } else {
        popupSkip_ = false;
        popup_ = EditPopup::Overwrite;
        RequestRender();
    }
}

void EditController::RequestSaveAs() {
    if (!hasSource_ || saving_ || session_.reload_pending()) {
        return;
    }
    if (!dirty_) {
        if (setStatus_) {
            setStatus_(L"没有可保存的修改", false);
        }
        return;
    }
    if (!WithinMemoryBudget()) {
        return;
    }
    const std::wstring extension = ContainerExtension(caps_.container);
    const std::optional<std::wstring> path =
        PromptSaveImageFile(hwnd_, DefaultSaveName(extension), extension);
    if (path) {
        StartSaveAs(*path, true);
    } else {
        // 另存被取消时，任何等待保存后继续的切换或关窗都不应继续执行。
        pendingLeaveAction_ = nullptr;
        closeAfterSave_ = false;
    }
}

void EditController::StartOverwriteSave(bool allowLossy) {
    if (saving_ || !dirty_) {
        return;
    }
    const std::wstring source = session_.current_path();
    if (source.empty()) {
        return;
    }
    const std::wstring temp = MakeSiblingTempPath(source, L"edit", L".tmp");
    BeginSave(source, temp, true, allowLossy, L"");
}

void EditController::StartSaveAs(const std::wstring& targetPath, bool allowLossy) {
    if (saving_ || targetPath.empty()) {
        return;
    }
    const std::wstring source = session_.current_path();
    if (source.empty()) {
        return;
    }
    bool sameFile = false;
    std::wstring identityError;
    if (!SameFileIdentity(source, targetPath, sameFile, identityError)) {
        if (setStatus_) {
            setStatus_(L"无法校验保存目标：" + identityError, true);
        }
        return;
    }
    if (sameFile) {
        // 另存为选中源文件本身时按覆盖保存处理，复用 SourceLock、指纹校验与备份恢复。
        StartOverwriteSave(allowLossy);
        return;
    }
    const std::wstring temp =
        MakeSiblingTempPath(targetPath, L"edit", GetExtension(targetPath).c_str());
    BeginSave(source, temp, false, allowLossy, targetPath);
}

bool EditController::CanLeave(std::function<void()> proceed) {
    if (saving_) {
        if (setStatus_) {
            setStatus_(L"正在保存，请稍候", false);
        }
        return false;
    }
    if (popup_ != EditPopup::None) {
        popup_ = EditPopup::None;
        closeAfterSave_ = false;
        pendingLeaveAction_ = nullptr;
        RequestRender();
    }
    if (!dirty_) {
        if (cropping_) {
            ExitCrop(false);
        }
        return true;
    }
    // 已修改：先询问保存/放弃/返回；选择「返回」必须完整保留当前裁剪会话与工具。
    if (!showDialog_ || !showDialog_(UnsavedDialogRequest(), [this, proceed](int index) {
            OnLeaveDialogResult(index, proceed);
        })) {
        if (setStatus_) {
            setStatus_(L"无法显示确认弹窗，请先保存或重置修改", true);
        }
    }
    return false;
}

void EditController::OnLeaveDialogResult(int index, std::function<void()> proceed) {
    if (index == kUnsavedSave) {
        if (cropping_) {
            ExitCrop(true);
        }
        pendingLeaveAction_ = std::move(proceed);
        RequestSave();
        // 未真正进入保存流程（缺来源、重载中或内存不足）时不能留下悬挂的切换动作。
        if (!saving_ && popup_ == EditPopup::None) {
            pendingLeaveAction_ = nullptr;
        }
    } else if (index == kUnsavedDiscard) {
        if (cropping_) {
            ExitCrop(false);
        }
        pendingLeaveAction_ = nullptr;
        ResetState();
        SyncViewToState();
        if (proceed) {
            proceed();
        }
    }
}

bool EditController::RequestClose() {
    if (saving_) {
        DialogRequest request;
        request.message = L"正在保存";
        request.detail = L"退出将取消本次保存";
        request.buttons = {
            {L"取消并退出", DialogButtonStyle::Danger},
            {L"返回", DialogButtonStyle::Secondary},
        };
        request.defaultButton = 1;
        request.cancelButton = 1;
        if (!showDialog_ || !showDialog_(std::move(request), [this](int index) {
                if (index == 0) {
                    CancelSaveAndClose();
                }
            })) {
            if (setStatus_) {
                setStatus_(L"正在保存，请稍候", false);
            }
        }
        return false;
    }
    if (popup_ != EditPopup::None) {
        popup_ = EditPopup::None;
        closeAfterSave_ = false;
        pendingLeaveAction_ = nullptr;
        RequestRender();
    }
    if (!dirty_) {
        if (cropping_) {
            ExitCrop(false);
        }
        return true;
    }
    if (!showDialog_ || !showDialog_(UnsavedDialogRequest(), [this](int index) {
            if (index == kUnsavedSave) {
                if (cropping_) {
                    ExitCrop(true);
                }
                closeAfterSave_ = true;
                RequestSave();
                if (!saving_ && popup_ == EditPopup::None) {
                    closeAfterSave_ = false;
                }
            } else if (index == kUnsavedDiscard) {
                if (cropping_) {
                    ExitCrop(false);
                }
                ResetState();
                SyncViewToState();
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            }
        })) {
        if (setStatus_) {
            setStatus_(L"无法显示确认弹窗，请先保存或重置修改", true);
        }
    }
    return false;
}

void EditController::CancelSaveAndClose() {
    saveCancel_.store(true);
    if (saveThread_.joinable()) {
        saveThread_.join();
    }
    DiscardPendingSaveResult();
    saving_ = false;
    pendingLeaveAction_ = nullptr;
    ResetState();
    SyncViewToState();
    RequestRender();
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

void EditController::PrepareForShutdown() { saveCancel_.store(true); }

EditOverlayLayout EditController::Layout() const {
    RECT client{};
    GetClientRect(hwnd_, &client);
    return ComputeEditOverlayLayout(static_cast<float>(client.right - client.left),
                                    static_cast<float>(client.bottom - client.top),
                                    topBarHeight_, dpiScale_, saving_, cropping_);
}

void EditController::UpdateHover(float x, float y) {
    EditAction nextAction = EditAction::None;
    bool changed = false;
    if (!cropping_) {
        const EditOverlayLayout layout = Layout();
        const EditOverlayHit hit =
            HitTestEditOverlay(layout, popup_, saving_, x, y);
        nextAction = hit.action;
        // 工具条内不可用项不参与悬停高亮；弹层内动作不受工具条可用性约束。
        if (hit.insideToolbar && !hit.insidePopup && nextAction != EditAction::None &&
            !ToolbarActionEnabled(nextAction)) {
            nextAction = EditAction::None;
        }
        if (saving_) {
            const bool cancelHover =
                hit.action == EditAction::CancelSave && !saveCancel_.load();
            if (hoverSaveCancel_ != cancelHover) {
                hoverSaveCancel_ = cancelHover;
                changed = true;
            }
        }
        if (nextAction != hoverAction_) {
            hoverAction_ = nextAction;
            changed = true;
        }
        // 提示目标随模式切换：保存栏、工具条或弹层打开时统一重新计时。
        int hintTarget = -1;
        if (saving_) {
            hintTarget = hoverSaveCancel_ ? 1 : -1;
        } else if (popup_ == EditPopup::None) {
            const int index = edit_icons::ActionToIndex(hoverAction_);
            hintTarget = index >= 0 ? index : -1;
        }
        hoverHint_.SetTarget(hintTarget);
    }
    if (changed) {
        RequestRender();
    }
}

}  // namespace mediapeek
