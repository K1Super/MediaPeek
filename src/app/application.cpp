#include "app/application.h"

#include <windows.h>

#include <chrono>
#include <utility>

#include "foundation/diagnostics/perf_log.h"
#include "foundation/shell/association.h"

namespace mediapeek {
namespace {

double ElapsedMs(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

}  // namespace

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

    // 先启动管道服务，再执行窗口与视频待机引擎的重初始化。
    // 否则冷启动期间第二个实例会因管道尚不存在而丢失打开请求。
    singleInstance_.StartServer(nullptr);

    window_ = std::make_unique<MainWindow>();
    if (!window_->Create(instance, initialPath)) {
        return 1;
    }
    singleInstance_.SetNotifyWindow(window_->hwnd());

    // 关联维护在窗口可见前完成：即使需要刷新 Shell，也不会落在用户正在使用的画面上。
    const auto associationStart = std::chrono::steady_clock::now();
    const AssociationSyncResult association = EnsureMediaAssociations();
    PerfLogEvent("association_ensure", ElapsedMs(associationStart));
    PerfLogInteger("association_writes", association.writes);
    PerfLogInteger("association_deletes", association.deletes);
    PerfLogInteger("association_failures", association.failures);
    PerfLogInteger("association_notify", association.notifyRequired ? 1 : 0);

    window_->Show();

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    singleInstance_.SetNotifyWindow(nullptr);
    window_.reset();
    PerfFlushMetrics();
    return static_cast<int>(message.wParam);
}

}  // namespace mediapeek
