#include "app/application.h"

#include <windows.h>

#include <utility>

#include "diagnostics/perf_log.h"
#include "shell/association.h"

namespace mediapeek {

int Application::Run(HINSTANCE instance, const std::vector<std::wstring>& arguments) {
    std::wstring initialPath;
    for (size_t index = 1; index < arguments.size(); ++index) {
        if (!arguments[index].empty() && arguments[index][0] != L'-') {
            initialPath = arguments[index];
            break;
        }
    }

    if (!singleInstance_.Initialize()) {
        if (!singleInstance_.SendOpenRequest(initialPath)) {
            MessageBoxW(nullptr, L"无法连接到已运行的 MediaPeek 实例", L"MediaPeek",
                        MB_ICONERROR | MB_OK);
            return 1;
        }
        return 0;
    }

    window_ = std::make_unique<MainWindow>();
    if (!window_->Create(instance, initialPath)) {
        return 1;
    }
    singleInstance_.StartServer(window_->hwnd());

    // 只有主实例可以改写“打开方式”注册，避免副实例启动时把命令路径改成自身副本。
    // 放在 StartServer 之后，缩短副实例在本实例启动阶段的连接等待。
    RefreshMediaAssociations();

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    window_.reset();
    PerfFlushMetrics();
    return static_cast<int>(message.wParam);
}

}  // namespace mediapeek
