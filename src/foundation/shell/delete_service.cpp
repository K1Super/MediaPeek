#include "foundation/shell/delete_service.h"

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

FileIdentity CaptureFileIdentity(const std::wstring& path) {
    FileIdentity identity;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        identity.size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
                        static_cast<uint64_t>(data.nFileSizeLow);
        identity.lastWrite = data.ftLastWriteTime;
        identity.valid = true;
    }
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileInformationByHandle(file, &info)) {
            identity.volumeSerial = info.dwVolumeSerialNumber;
            identity.fileIndex = (static_cast<uint64_t>(info.nFileIndexHigh) << 32) |
                                 static_cast<uint64_t>(info.nFileIndexLow);
            identity.size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) |
                            static_cast<uint64_t>(info.nFileSizeLow);
            identity.lastWrite = info.ftLastWriteTime;
            identity.valid = true;
        }
        CloseHandle(file);
    }
    return identity;
}

bool IdentityMatches(const FileIdentity& expected, const FileIdentity& actual) {
    if (!expected.valid || !actual.valid) {
        // 无法建立完整身份时不阻断删除；至少保留 shell 的失败结果。
        return true;
    }
    if (expected.volumeSerial != 0 && actual.volumeSerial != 0 &&
        expected.volumeSerial != actual.volumeSerial) {
        return false;
    }
    if (expected.fileIndex != 0 && actual.fileIndex != 0 &&
        expected.fileIndex != actual.fileIndex) {
        return false;
    }
    return expected.size == actual.size &&
           CompareFileTime(&expected.lastWrite, &actual.lastWrite) == 0;
}

HRESULT DeleteWithShell(const std::wstring& path, DeleteMode mode, bool& aborted) {
    aborted = false;
    ComPtr<IFileOperation> operation;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL,
                                  IID_PPV_ARGS(&operation));
    if (FAILED(hr)) {
        return hr;
    }
    // 删除是静默后台操作；不绑定 owner 窗口，避免窗口销毁时 SendMessage 互锁。
    operation->SetOwnerWindow(nullptr);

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
    workerExitedEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent_ == nullptr || workerExitedEvent_ == nullptr) {
        return;
    }
    worker_ = std::jthread([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
}

DeleteService::~DeleteService() {
    Shutdown();
    if (!abandoned_ && stopEvent_ != nullptr) {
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
    Request request;
    request.token = token;
    request.mode = mode;
    request.identity = CaptureFileIdentity(path);
    request.path = std::move(path);
    {
        std::lock_guard lock(mutex_);
        if (shuttingDown_.load()) {
            return;
        }
        queue_.push_back(std::move(request));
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
    if (workerExitedEvent_ != nullptr) {
        const DWORD wait = WaitForSingleObject(workerExitedEvent_, 2000);
        if (wait == WAIT_OBJECT_0) {
            if (worker_.joinable()) {
                worker_.join();
            }
            CloseHandle(workerExitedEvent_);
            workerExitedEvent_ = nullptr;
            return;
        }
    }
    // shell 在途时无法强制终止线程；放弃所有权并泄漏对象，避免 UAF/挂起。
    abandoned_ = true;
    notifyWindow_ = nullptr;
    if (worker_.joinable()) {
        worker_.detach();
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
        if (workerExitedEvent_ != nullptr) {
            SetEvent(workerExitedEvent_);
        }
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
        if (workerExitedEvent_ != nullptr) {
            SetEvent(workerExitedEvent_);
        }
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
    if (workerExitedEvent_ != nullptr) {
        SetEvent(workerExitedEvent_);
    }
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

    const auto postResult = [&]() {
        const HWND window = notifyWindow_.load();
        if (window != nullptr &&
            PostMessageW(window, resultMessage_, 0, reinterpret_cast<LPARAM>(result.get()))) {
            result.release();
        }
    };

    DeleteMode effectiveMode = request.mode;
    if (effectiveMode == DeleteMode::Auto) {
        if (!CanRecycle(request.path)) {
            result->needsPermanentConfirm = true;
            postResult();
            return;
        }
        effectiveMode = DeleteMode::Recycle;
    }

    FileIdentity baseline = request.identity;
    if (!baseline.valid) {
        baseline = CaptureFileIdentity(request.path);
    }

    // 引擎销毁票据已保证本进程句柄关闭；共享冲突只做短退避，绝不阻塞后续删除。
    constexpr int kDeleteAttempts = 3;
    bool aborted = false;
    HRESULT deleteResult = E_FAIL;
    for (int attempt = 0; attempt < kDeleteAttempts; ++attempt) {
        const FileIdentity current = CaptureFileIdentity(request.path);
        if (baseline.valid && !IdentityMatches(baseline, current)) {
            result->identityChanged = true;
            result->hr = HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
            break;
        }
        aborted = false;
        deleteResult = DeleteWithShell(request.path, effectiveMode, aborted);
        if (SUCCEEDED(deleteResult) && !aborted) {
            const DWORD attributes = GetFileAttributesW(request.path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                break;
            }
            const FileIdentity after = CaptureFileIdentity(request.path);
            if (baseline.valid && after.valid && !IdentityMatches(baseline, after)) {
                result->identityChanged = true;
                result->hr = HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
                break;
            }
            // shell 报告成功但原文件仍在：按失败处理，不伪造成功。
            deleteResult = E_FAIL;
            break;
        }
        const bool sharingViolation =
            deleteResult == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ||
            deleteResult == HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION);
        if (!sharingViolation || attempt + 1 >= kDeleteAttempts) {
            break;
        }
        const DWORD delay = 20u << attempt;  // 20/40/80ms
        if (WaitForSingleObject(stopEvent_, delay) == WAIT_OBJECT_0) {
            break;
        }
    }
    result->hr = deleteResult;
    result->aborted = aborted;
    result->mode = effectiveMode;
    postResult();
}

}  // namespace mediapeek
