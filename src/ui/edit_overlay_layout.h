#pragma once

#include <d2d1.h>

namespace mediapeek {

enum class EditAction {
    None,
    RotateLeft,
    RotateRight,
    ToggleAngle,
    FlipHorizontal,
    FlipVertical,
    ToggleCrop,
    TrimVideo,
    Reset,
    Save,
    SaveAs,
    Delete,
    CancelSave,
    AngleReset,
    ConfirmOverwrite,
    ConfirmSaveAs,
    CancelPopup,
    ToggleSkip,
    NonPerfectPng,
    NonPerfectLossy,
    CropAspectFree,
    CropAspectOriginal,
    CropAspectSquare,
    CropAspectFourThree,
    CropAspectThreeTwo,
    CropAspectSixteenNine,
    CropApply,
    CropCancel,
};

enum class EditPopup {
    None,
    Angle,
    Overwrite,
    NonPerfect,
};

struct EditOverlayLayout {
    bool videoMode = false;
    D2D1_RECT_F toolbar{};
    D2D1_RECT_F toolbarItems[5]{};
    D2D1_RECT_F saveBar{};
    D2D1_RECT_F saveCancel{};
    D2D1_RECT_F anglePopup{};
    D2D1_RECT_F angleTrack{};
    D2D1_RECT_F angleReset{};
    D2D1_RECT_F confirmPopup{};
    D2D1_RECT_F confirmPrimary{};
    D2D1_RECT_F confirmSecondary{};
    D2D1_RECT_F confirmCancel{};
    D2D1_RECT_F confirmCheck{};
    D2D1_RECT_F cropBar{};
    D2D1_RECT_F cropTransforms[5]{};
    D2D1_RECT_F cropRatios[6]{};
    D2D1_RECT_F cropCancel{};
    D2D1_RECT_F cropApply{};
    D2D1_RECT_F content{};
};

struct EditOverlayHit {
    EditAction action = EditAction::None;
    bool insideToolbar = false;
    bool insidePopup = false;
    bool insideCropBar = false;
};

EditOverlayLayout ComputeEditOverlayLayout(float contentWidth, float contentHeight, float topBar,
                                           float dpiScale, bool saving, bool cropping,
                                           bool videoMode = false);

// 鼠标位置命中的工具条/弹层/裁剪条控件；inside* 用于判断是否应消费消息。
EditOverlayHit HitTestEditOverlay(const EditOverlayLayout& layout, EditPopup popup,
                                  bool saving, float x, float y);

bool PointInRect(const D2D1_RECT_F& rect, float x, float y);

}  // namespace mediapeek
