#include "ui/widgets/modal_dialog.h"

#include <d2d1helper.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

bool PointInRect(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom;
}

}  // namespace

int DialogCancelIndex(const DialogRequest& request) {
    const int count = static_cast<int>(request.buttons.size());
    if (request.cancelButton >= 0 && request.cancelButton < count) {
        return request.cancelButton;
    }
    return count > 0 ? count - 1 : -1;
}

bool ModalDialog::Initialize(ID2D1DeviceContext* context) {
    context_ = context;
    if (!dwriteFactory_ &&
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(
                                       dwriteFactory_.GetAddressOf())))) {
        return false;
    }
    CreateVisuals();
    CreateTextFormats();
    return context_ != nullptr && textBrush_ && surfaceBrush_ && borderBrush_ &&
           messageFormat_ && detailFormat_ && buttonFormat_;
}

void ModalDialog::Shutdown() {
    ShutdownVisuals();
    dwriteFactory_.Reset();
    context_.Reset();
    active_ = false;
    hwnd_ = nullptr;
    requestRender_ = nullptr;
}

bool ModalDialog::Reinitialize(ID2D1DeviceContext* context) {
    ShutdownVisuals();
    context_ = context;
    if (!dwriteFactory_ &&
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(
                                       dwriteFactory_.GetAddressOf())))) {
        return false;
    }
    CreateVisuals();
    CreateTextFormats();
    if (active_ && requestRender_) {
        requestRender_();
    }
    return true;
}

void ModalDialog::SetDpiScale(float scale) {
    const float next = std::max(1.0f, scale);
    if (dpiScale_ == next) {
        return;
    }
    dpiScale_ = next;
    CreateTextFormats();
    if (active_ && requestRender_) {
        requestRender_();
    }
}

void ModalDialog::CreateVisuals() {
    if (!context_) {
        return;
    }
    const auto create = [this](uint32_t color, float alpha,
                               Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>& brush) {
        context_->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush);
    };
    create(0x1A1A1A, 1.0f, textBrush_);
    create(0x6E6E6E, 1.0f, secondaryBrush_);
    create(0xFFFFFF, 1.0f, surfaceBrush_);
    create(0xE0E0E0, 1.0f, borderBrush_);
    create(0xEDEDED, 1.0f, primaryBrush_);
    create(0xE2E2E2, 1.0f, primaryHoverBrush_);
    create(0xD8D8D8, 1.0f, primaryPressedBrush_);
    create(0xF4F4F4, 1.0f, secondaryHoverBrush_);
    create(0xB3261E, 1.0f, dangerBrush_);
    create(0xC42B1C, 1.0f, dangerHoverBrush_);
    create(0x000000, 0.22f, scrimBrush_);
}

void ModalDialog::ShutdownVisuals() {
    messageFormat_.Reset();
    detailFormat_.Reset();
    buttonFormat_.Reset();
    textBrush_.Reset();
    secondaryBrush_.Reset();
    surfaceBrush_.Reset();
    borderBrush_.Reset();
    primaryBrush_.Reset();
    primaryHoverBrush_.Reset();
    primaryPressedBrush_.Reset();
    secondaryHoverBrush_.Reset();
    dangerBrush_.Reset();
    dangerHoverBrush_.Reset();
    scrimBrush_.Reset();
}

void ModalDialog::CreateTextFormats() {
    messageFormat_.Reset();
    detailFormat_.Reset();
    buttonFormat_.Reset();
    if (!dwriteFactory_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr,
                                     DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 13.5f * scale, L"zh-CN",
                                     &messageFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr,
                                     DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.0f * scale, L"zh-CN",
                                     &detailFormat_);
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr,
                                     DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 12.5f * scale, L"zh-CN",
                                     &buttonFormat_);

    const auto configure = [](IDWriteTextFormat* format, DWRITE_WORD_WRAPPING wrapping,
                              DWRITE_TEXT_ALIGNMENT textAlignment,
                              DWRITE_PARAGRAPH_ALIGNMENT paragraphAlignment) {
        if (format != nullptr) {
            format->SetWordWrapping(wrapping);
            format->SetTextAlignment(textAlignment);
            format->SetParagraphAlignment(paragraphAlignment);
        }
    };
    configure(messageFormat_.Get(), DWRITE_WORD_WRAPPING_WRAP, DWRITE_TEXT_ALIGNMENT_LEADING,
              DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    configure(detailFormat_.Get(), DWRITE_WORD_WRAPPING_WRAP, DWRITE_TEXT_ALIGNMENT_LEADING,
              DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    configure(buttonFormat_.Get(), DWRITE_WORD_WRAPPING_NO_WRAP,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void ModalDialog::Begin(HWND hwnd, const DialogRequest& request,
                        std::function<void()> requestRender) {
    hwnd_ = hwnd;
    request_ = request;
    requestRender_ = std::move(requestRender);
    if (request_.buttons.empty()) {
        request_.buttons.push_back({L"确定", DialogButtonStyle::Primary});
    }
    if (request_.buttons.size() > 3) {
        request_.buttons.resize(3);
    }
    const int count = static_cast<int>(request_.buttons.size());
    request_.defaultButton = std::clamp(request_.defaultButton, 0, count - 1);
    if (request_.cancelButton >= count) {
        request_.cancelButton = -1;
    }
    active_ = true;
    result_ = -1;
    hover_ = -1;
    pressed_ = -1;
}

void ModalDialog::End() {
    active_ = false;
    if (hwnd_ != nullptr && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    hwnd_ = nullptr;
    requestRender_ = nullptr;
    request_ = DialogRequest{};
    hover_ = -1;
    pressed_ = -1;
}

float ModalDialog::MeasureWidth(IDWriteTextFormat* format, const std::wstring& text) const {
    if (format == nullptr || !dwriteFactory_ || text.empty()) {
        return 0.0f;
    }
    const float limit = 4096.0f * std::max(1.0f, dpiScale_);
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(),
                                                static_cast<UINT32>(text.size()), format, limit,
                                                limit, &layout))) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) {
        return 0.0f;
    }
    return metrics.widthIncludingTrailingWhitespace;
}

float ModalDialog::MeasureHeight(IDWriteTextFormat* format, const std::wstring& text,
                                 float maxWidth) const {
    if (format == nullptr || !dwriteFactory_ || text.empty() || maxWidth <= 0.0f) {
        return 0.0f;
    }
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(
            text.c_str(), static_cast<UINT32>(text.size()), format, maxWidth,
            4096.0f * std::max(1.0f, dpiScale_), &layout))) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) {
        return 0.0f;
    }
    return std::ceil(metrics.height);
}

ModalDialog::Layout ModalDialog::ComputeLayout(float width, float height) const {
    Layout layout;
    const float scale = std::max(1.0f, dpiScale_);
    const int count = std::min(static_cast<int>(request_.buttons.size()), 3);
    layout.buttonCount = count;
    if (count <= 0 || width <= 0.0f || height <= 0.0f) {
        return layout;
    }

    const float paddingX = 24.0f * scale;
    const float paddingTop = 22.0f * scale;
    const float paddingBottom = 20.0f * scale;
    const float buttonHeight = 32.0f * scale;
    const float buttonGap = 8.0f * scale;
    const float buttonRowGap = 22.0f * scale;

    float buttonWidths[3]{};
    float buttonsWidth = 0.0f;
    for (int index = 0; index < count; ++index) {
        const float textWidth =
            MeasureWidth(buttonFormat_.Get(), request_.buttons[index].label);
        // 按钮按内容收窄并整体右对齐，避免短标签被撑成横跨卡片的宽键。
        buttonWidths[index] =
            std::clamp(textWidth + 26.0f * scale, 60.0f * scale, 200.0f * scale);
        buttonsWidth += buttonWidths[index];
    }
    buttonsWidth += buttonGap * static_cast<float>(count - 1);

    const float available = std::max(240.0f * scale, width - 32.0f * scale);
    const float panelWidth =
        std::min(std::max(380.0f * scale, buttonsWidth + paddingX * 2.0f),
                 std::min(520.0f * scale, available));
    const float contentWidth = std::max(1.0f, panelWidth - paddingX * 2.0f);

    const float messageHeight =
        request_.message.empty()
            ? 0.0f
            : MeasureHeight(messageFormat_.Get(), request_.message, contentWidth) + 1.0f * scale;
    const float detailGap =
        (!request_.detail.empty() && messageHeight > 0.0f) ? 8.0f * scale : 0.0f;
    const float detailHeight =
        request_.detail.empty()
            ? 0.0f
            : MeasureHeight(detailFormat_.Get(), request_.detail, contentWidth) + 1.0f * scale;
    const float panelHeight = paddingTop + messageHeight + detailGap + detailHeight +
                              buttonRowGap + buttonHeight + paddingBottom;

    const float left = std::max(16.0f * scale, (width - panelWidth) * 0.5f);
    const float top = std::max(16.0f * scale, (height - panelHeight) * 0.5f);
    layout.panel = D2D1::RectF(left, top, left + panelWidth, top + panelHeight);

    float cursorY = layout.panel.top + paddingTop;
    if (messageHeight > 0.0f) {
        layout.message = D2D1::RectF(layout.panel.left + paddingX, cursorY,
                                     layout.panel.right - paddingX, cursorY + messageHeight);
        cursorY += messageHeight;
    }
    if (detailHeight > 0.0f) {
        cursorY += detailGap;
        layout.detail = D2D1::RectF(layout.panel.left + paddingX, cursorY,
                                    layout.panel.right - paddingX, cursorY + detailHeight);
    }

    const float buttonsTop = layout.panel.bottom - paddingBottom - buttonHeight;
    float buttonRight = layout.panel.right - paddingX;
    for (int index = count - 1; index >= 0; --index) {
        const float buttonLeft = buttonRight - buttonWidths[index];
        layout.buttons[index] = D2D1::RectF(buttonLeft, buttonsTop, buttonRight,
                                            buttonsTop + buttonHeight);
        buttonRight = buttonLeft - buttonGap;
    }
    return layout;
}

int ModalDialog::HitTestButton(const Layout& layout, float x, float y) const {
    for (int index = 0; index < layout.buttonCount; ++index) {
        if (PointInRect(layout.buttons[index], x, y)) {
            return index;
        }
    }
    return -1;
}

void ModalDialog::SetHover(int index) {
    if (hover_ == index) {
        return;
    }
    hover_ = index;
    if (requestRender_) {
        requestRender_();
    }
}

void ModalDialog::Finish(int index) {
    if (!active_ || index < 0 || index >= static_cast<int>(request_.buttons.size())) {
        return;
    }
    result_ = index;
    active_ = false;
    hover_ = -1;
    pressed_ = -1;
    if (hwnd_ != nullptr && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
}

void ModalDialog::Cancel() {
    int index = request_.cancelButton;
    if (index < 0 || index >= static_cast<int>(request_.buttons.size())) {
        index = request_.buttons.size() == 1 ? 0 : -1;
    }
    if (index >= 0) {
        Finish(index);
    }
}

bool ModalDialog::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (!active_) {
        return false;
    }
    const auto layout = [this] {
        RECT client{};
        GetClientRect(hwnd_, &client);
        return ComputeLayout(static_cast<float>(client.right), static_cast<float>(client.bottom));
    };
    switch (message) {
        case WM_MOUSEMOVE: {
            // 弹层接管输入期间主窗口不再登记离开追踪，由弹层自行保证悬停态可清除。
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd_;
            TrackMouseEvent(&track);
            const Layout current = layout();
            SetHover(HitTestButton(current, static_cast<float>(GET_X_LPARAM(lParam)),
                                   static_cast<float>(GET_Y_LPARAM(lParam))));
            return true;
        }
        case WM_LBUTTONDOWN: {
            const Layout current = layout();
            const int hit = HitTestButton(current, static_cast<float>(GET_X_LPARAM(lParam)),
                                          static_cast<float>(GET_Y_LPARAM(lParam)));
            if (hit >= 0) {
                pressed_ = hit;
                SetCapture(hwnd_);
                if (requestRender_) {
                    requestRender_();
                }
            }
            return true;
        }
        case WM_LBUTTONUP: {
            const Layout current = layout();
            const int hit = HitTestButton(current, static_cast<float>(GET_X_LPARAM(lParam)),
                                          static_cast<float>(GET_Y_LPARAM(lParam)));
            const int pressed = pressed_;
            pressed_ = -1;
            if (hit >= 0 && hit == pressed) {
                Finish(hit);
            } else if (requestRender_) {
                requestRender_();
            }
            return true;
        }
        case WM_CAPTURECHANGED:
            if (pressed_ >= 0) {
                pressed_ = -1;
                if (requestRender_) {
                    requestRender_();
                }
            }
            return true;
        case WM_MOUSELEAVE:
            SetHover(-1);
            return false;
        case WM_KEYDOWN:
            if (wParam == VK_RETURN || wParam == VK_SPACE) {
                Finish(request_.defaultButton);
            } else if (wParam == VK_ESCAPE) {
                Cancel();
            }
            return true;
        case WM_SYSKEYDOWN:
        case WM_CHAR:
        case WM_SYSCHAR:
        case WM_MOUSEWHEEL:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_CONTEXTMENU:
        case WM_DROPFILES:
            return true;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT point{};
                GetCursorPos(&point);
                ScreenToClient(hwnd_, &point);
                const Layout current = layout();
                const bool overButton =
                    HitTestButton(current, static_cast<float>(point.x),
                                  static_cast<float>(point.y)) >= 0;
                SetCursor(LoadCursorW(nullptr, overButton ? IDC_HAND : IDC_ARROW));
                return true;
            }
            return false;
        case WM_CLOSE:
            Cancel();
            return true;
        default:
            return false;
    }
}

void ModalDialog::Draw(ID2D1DeviceContext* context, float width, float height) {
    if (!active_ || context == nullptr || width <= 0.0f || height <= 0.0f) {
        return;
    }
    if (!scrimBrush_ || !surfaceBrush_ || !borderBrush_ || !textBrush_) {
        return;
    }
    const float scale = std::max(1.0f, dpiScale_);
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    context->FillRectangle(D2D1::RectF(0.0f, 0.0f, width, height), scrimBrush_.Get());

    const Layout layout = ComputeLayout(width, height);
    if (layout.buttonCount <= 0) {
        return;
    }
    const float panelRadius = 14.0f * scale;
    context->FillRoundedRectangle(
        D2D1::RoundedRect(layout.panel, panelRadius, panelRadius), surfaceBrush_.Get());
    context->DrawRoundedRectangle(
        D2D1::RoundedRect(layout.panel, panelRadius, panelRadius), borderBrush_.Get(), 1.0f);

    if (messageFormat_ && !request_.message.empty()) {
        context->DrawText(request_.message.c_str(),
                          static_cast<UINT32>(request_.message.size()), messageFormat_.Get(),
                          layout.message, textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP,
                          DWRITE_MEASURING_MODE_NATURAL);
    }
    if (detailFormat_ && !request_.detail.empty()) {
        context->DrawText(request_.detail.c_str(), static_cast<UINT32>(request_.detail.size()),
                          detailFormat_.Get(), layout.detail, secondaryBrush_.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }

    const float buttonRadius = 8.0f * scale;
    for (int index = 0; index < layout.buttonCount; ++index) {
        const DialogButton& button = request_.buttons[index];
        const bool hovered = hover_ == index || pressed_ == index;
        const bool pressed = pressed_ == index;
        ID2D1Brush* textBrush = textBrush_.Get();
        switch (button.style) {
            case DialogButtonStyle::Primary:
                context->FillRoundedRectangle(
                    D2D1::RoundedRect(layout.buttons[index], buttonRadius, buttonRadius),
                    pressed   ? primaryPressedBrush_.Get()
                    : hovered ? primaryHoverBrush_.Get()
                              : primaryBrush_.Get());
                break;
            case DialogButtonStyle::Secondary:
                context->FillRoundedRectangle(
                    D2D1::RoundedRect(layout.buttons[index], buttonRadius, buttonRadius),
                    hovered ? secondaryHoverBrush_.Get() : surfaceBrush_.Get());
                context->DrawRoundedRectangle(
                    D2D1::RoundedRect(layout.buttons[index], buttonRadius, buttonRadius),
                    borderBrush_.Get(), 1.0f);
                break;
            case DialogButtonStyle::Danger:
                context->FillRoundedRectangle(
                    D2D1::RoundedRect(layout.buttons[index], buttonRadius, buttonRadius),
                    pressed   ? primaryPressedBrush_.Get()
                    : hovered ? primaryHoverBrush_.Get()
                              : primaryBrush_.Get());
                textBrush = hovered ? dangerHoverBrush_.Get() : dangerBrush_.Get();
                break;
        }
        if (buttonFormat_ && !button.label.empty()) {
            context->DrawText(button.label.c_str(), static_cast<UINT32>(button.label.size()),
                              buttonFormat_.Get(), layout.buttons[index], textBrush,
                              D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
        }
    }
}

}  // namespace mediapeek
