#pragma once

#include <cstdint>

namespace mediapeek::interaction {

// 交互策略唯一常量源：时间、状态与路由判定集中于此，各模块不得自行硬编码。
constexpr unsigned kHoverHintDelayMs = 1000;
constexpr unsigned kWheelSettleMs = 120;
constexpr unsigned kEditTransitionMs = 260;
constexpr unsigned kVideoBarIdleMs = 3000;
constexpr unsigned kVideoBarAnimMs = 200;
constexpr unsigned kPlayModeAnimMs = 420;
constexpr unsigned kToastHoldMs = 2000;
constexpr unsigned kToastFadeInMs = 160;
constexpr unsigned kToastFadeOutMs = 220;
constexpr unsigned kCounterHoldMs = 1000;
constexpr unsigned kCounterFadeOutMs = 200;

enum class State {
    Default,
    Hover,
    Pressed,
    Selected,
    Dragging,
    Disabled,
    Busy,
};

constexpr bool IsActionable(State state) {
    return state == State::Default || state == State::Hover || state == State::Pressed ||
           state == State::Selected || state == State::Dragging;
}

enum class EscAction {
    CloseLayer,
    CancelDrag,
    ExitFullscreen,
    CloseWindow,
    Consumed,
};

// Esc 路由判定纯函数：供窗口路由与单元测试共用，保证各状态语义一致。
constexpr EscAction ResolveEsc(bool layerOpen, bool dragging, bool fullscreen, bool inputLocked) {
    if (layerOpen) {
        return EscAction::CloseLayer;
    }
    if (dragging) {
        return EscAction::CancelDrag;
    }
    if (inputLocked) {
        return EscAction::Consumed;
    }
    if (fullscreen) {
        return EscAction::ExitFullscreen;
    }
    return EscAction::CloseWindow;
}

}  // namespace mediapeek::interaction
