#include "shell/delete_service.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <memory>
#include <utility>
#include <vector>

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

constexpr DWORD kCommonFlags =
    FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMATION | FOFX_EARLYFAILURE;
constexpr wchar_t kWorkerClass[] = L"MediaPeek.DeleteWorker";
constexpr UINT WM_APP_DELETE_TASK = WM_APP + 10;
constexpr UINT WM_APP_STOP = WM_APP + 11;

HRESULT DeleteWithShell(const std::wstring& path, DeleteMode mode, HWND ownerWindow,
                        bool& aborted) {
    aborted = false;
    ComPtr<IFileOperation> operation;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL,
                                  IID_PPV_ARGS(&operation));
    if (FAILED(hr)) {
        return hr;
    }
    operation->SetOwnerWindow(ownerWindow);

    DWORD flags = kCommonFlags;
    if (mode == DeleteMode::Recycle) {
        // WANTNUKEWARNING 在回收站不可用、Shell 准备永久删除时覆盖 NOCONFIRMATION，
        // 避免配额不足或策略禁用时静默永久删除。
        flags |= FOFX_ADDUNDORECORD | FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING;
    }
    hr = operation->SetOperationFlags(flags);
    if (FAILED(hr)) {
        return hr;
    }

    ComPtr<IShellItem> item;
    hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (FAILED(hr)) {
        return hr;
    }

    hr = operation->DeleteItem(item.Get(), nullptr);
    if (FAILED(hr)) {
        return hr;
    }

    hr = operation->PerformOperations();
    if (FAILED(hr)) {
        return hr;
    }

    BOOL wasAborted = FALSE;
    hr = operation->GetAnyOperationsAborted(&wasAborted);
    aborted = wasAborted != FALSE;
    if (SUCCEEDED(hr) && aborted) {
        return E_ABORT;
    }
    return hr;
}

}  // namespace

DeleteService::DeleteService(HWND notifyWindow, UINT resultMessage)
    : notifyWindow_(notifyWindow), resultMessage_(resultMessage) {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent_ == nullptr) {
        return;
    }
    worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
}

DeleteService::~DeleteService() {
    Shutdown();
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

bool DeleteService::CanRecycle(const std::wstring& path) {
    wchar_t volumePath[MAX_PATH]{};
    if (!GetVolumePathNameW(path.c_str(), volumePath, MAX_PATH)) {
        return false;
    }
    return GetDriveTypeW(volumePath) == DRIVE_FIXED;
}

void DeleteService::Delete(uint64_t token, std::wstring path, DeleteMode mode) {
    {
        std::lock_guard lock(mutex_);
        if (shuttingDown_.load()) {
            return;
        }
        queue_.push_back(Request{token, std::move(path), mode});
    }
    if (HWND window = workerWindow_.load()) {
        PostMessageW(window, WM_APP_DELETE_TASK, 0, 0);
    }
}

void DeleteService::Shutdown() {
    if (shuttingDown_.exchange(true)) {
        return;
    }
    if (stopEvent_ != nullptr) {
        SetEvent(stopEvent_);
    }
    if (HWND window = workerWindow_.load()) {
        PostMessageW(window, WM_APP_STOP, 0, 0);
    }
    worker_.request_stop();
    if (worker_.joinable()) {
        worker_.join();
    }
}

LRESULT CALLBACK DeleteService::WorkerWndProc(HWND hwnd, UINT message, WPARAM wParam,
                                             LPARAM lParam) {
    auto* self = reinterpret_cast<DeleteService*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<DeleteService*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self == nullptr) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    if (message == WM_APP_DELETE_TASK) {
        self->DrainTasks();
        return 0;
    }
    if (message == WM_APP_STOP) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void DeleteService::WorkerLoop(std::stop_token stopToken) {
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        return;
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WorkerWndProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = kWorkerClass;
    RegisterClassExW(&windowClass);

    HWND window = CreateWindowExW(0, kWorkerClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                  GetModuleHandleW(nullptr), this);
    workerWindow_ = window;
    if (window == nullptr) {
        CoUninitialize();
        return;
    }

    DrainTasks();

    MSG message{};
    bool quit = false;
    while (!quit && !stopToken.stop_requested() && !shuttingDown_.load()) {
        const DWORD waitResult = MsgWaitForMultipleObjectsEx(
            1, &stopEvent_, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }
        if (waitResult == WAIT_OBJECT_0 + 1) {
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) {
                    quit = true;
                    break;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
    }

    workerWindow_ = nullptr;
    DestroyWindow(window);
    CoUninitialize();
}

void DeleteService::DrainTasks() {
    for (;;) {
        Request request;
        {
            std::lock_guard lock(mutex_);
            if (queue_.empty()) {
                return;
            }
            request = std::move(queue_.front());
            queue_.erase(queue_.begin());
        }
        PerformDelete(request);
    }
}

void DeleteService::PerformDelete(const Request& request) {
    auto result = std::make_unique<DeleteResult>();
    result->token = request.token;
    result->path = request.path;
    result->mode = request.mode;

    DeleteMode effectiveMode = request.mode;
    if (effectiveMode == DeleteMode::Auto) {
        if (!CanRecycle(request.path)) {
            result->needsPermanentConfirm = true;
            if (PostMessageW(notifyWindow_, resultMessage_, 0,
                             reinterpret_cast<LPARAM>(result.get()))) {
                result.release();
            }
            return;
        }
        effectiveMode = DeleteMode::Recycle;
    }

    // 播放器停止是异步的；共享冲突时短暂重试，避免把“句柄尚未释放”误判为删除失败。
    bool aborted = false;
    HRESULT deleteResult = E_FAIL;
    for (int attempt = 0; attempt < 3; ++attempt) {
        aborted = false;
        deleteResult = DeleteWithShell(request.path, effectiveMode, notifyWindow_, aborted);
        if (SUCCEEDED(deleteResult) && !aborted) {
            break;
        }
        const bool sharingViolation =
            deleteResult == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ||
            deleteResult == HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION);
        if (!sharingViolation || attempt == 2) {
            break;
        }
        Sleep(150 * (attempt + 1));
    }
    result->hr = deleteResult;
    result->aborted = aborted;
    result->mode = effectiveMode;
    if (PostMessageW(notifyWindow_, resultMessage_, 0,
                     reinterpret_cast<LPARAM>(result.get()))) {
        result.release();
    }
}

}  // namespace mediapeek
