#include "app/single_instance.h"

#include <sddl.h>

#include <cstring>
#include <vector>

#include "foundation/messages/app_messages.h"

namespace mediapeek {
namespace {

constexpr DWORD kMaxMessageBytes = 32768;
constexpr DWORD kPipeBufferBytes = kMaxMessageBytes + sizeof(DWORD);
constexpr DWORD kGoTimeoutMs = 1000;
constexpr DWORD kClientIoTimeoutMs = 2000;

enum class WaitOutcome {
    Signaled,
    Stopped,
    Timeout,
    Error,
};

bool BuildCurrentUserSecurityDescriptor(PSECURITY_DESCRIPTOR& descriptor) {
    descriptor = nullptr;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }

    DWORD tokenSize = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &tokenSize);
    if (tokenSize == 0) {
        CloseHandle(token);
        return false;
    }
    std::vector<BYTE> tokenBuffer(tokenSize);
    if (!GetTokenInformation(token, TokenUser, tokenBuffer.data(), tokenSize, &tokenSize)) {
        CloseHandle(token);
        return false;
    }
    CloseHandle(token);

    const auto* user = reinterpret_cast<const TOKEN_USER*>(tokenBuffer.data());
    LPWSTR sidString = nullptr;
    if (!ConvertSidToStringSidW(user->User.Sid, &sidString)) {
        return false;
    }
    std::wstring sddl = L"D:(A;;GA;;;SY)(A;;GA;;;";
    sddl += sidString;
    sddl += L")";
    LocalFree(sidString);

    return ConvertStringSecurityDescriptorToSecurityDescriptorW(
        sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE;
}

WaitOutcome WaitForOverlapped(HANDLE pipe, OVERLAPPED* overlapped, HANDLE stopEvent,
                              DWORD timeoutMs, DWORD& transferred) {
    const HANDLE events[2] = {stopEvent, overlapped->hEvent};
    const DWORD waitResult = WaitForMultipleObjects(2, events, FALSE, timeoutMs);
    if (waitResult == WAIT_OBJECT_0) {
        CancelIoEx(pipe, overlapped);
        // 取消后必须等待 IRP 真正完成，否则调用方关闭事件或离开栈帧会让内核写入失效内存。
        DWORD ignored = 0;
        GetOverlappedResult(pipe, overlapped, &ignored, TRUE);
        return WaitOutcome::Stopped;
    }
    if (waitResult == WAIT_OBJECT_0 + 1) {
        DWORD bytes = 0;
        if (GetOverlappedResult(pipe, overlapped, &bytes, FALSE)) {
            transferred = bytes;
            return WaitOutcome::Signaled;
        }
        return GetLastError() == ERROR_OPERATION_ABORTED ? WaitOutcome::Stopped
                                                         : WaitOutcome::Error;
    }
    if (waitResult == WAIT_TIMEOUT || waitResult == WAIT_FAILED) {
        CancelIoEx(pipe, overlapped);
        DWORD ignored = 0;
        GetOverlappedResult(pipe, overlapped, &ignored, TRUE);
        return waitResult == WAIT_TIMEOUT ? WaitOutcome::Timeout : WaitOutcome::Error;
    }
    return WaitOutcome::Error;
}

WaitOutcome ReadPipeMessage(HANDLE pipe, HANDLE stopEvent, std::vector<BYTE>& buffer,
                            DWORD timeoutMs, DWORD& bytesRead) {
    bytesRead = 0;
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overlapped.hEvent == nullptr) {
        return WaitOutcome::Error;
    }

    DWORD bytes = 0;
    BOOL ok = ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, &overlapped);
    WaitOutcome outcome = WaitOutcome::Signaled;
    if (!ok) {
        const DWORD error = GetLastError();
        if (error == ERROR_IO_PENDING) {
            outcome = WaitForOverlapped(pipe, &overlapped, stopEvent, timeoutMs, bytes);
        } else {
            outcome = WaitOutcome::Error;
        }
    }
    if (outcome == WaitOutcome::Signaled) {
        bytesRead = bytes;
    }
    CloseHandle(overlapped.hEvent);
    return outcome;
}

bool WritePipeMessage(HANDLE pipe, HANDLE stopEvent, const void* data, DWORD size) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overlapped.hEvent == nullptr) {
        return false;
    }

    DWORD written = 0;
    BOOL ok = WriteFile(pipe, data, size, &written, &overlapped);
    WaitOutcome outcome = WaitOutcome::Signaled;
    if (!ok) {
        const DWORD error = GetLastError();
        outcome = error == ERROR_IO_PENDING
                      ? WaitForOverlapped(pipe, &overlapped, stopEvent, 2000, written)
                      : WaitOutcome::Error;
    }
    const bool success = outcome == WaitOutcome::Signaled && written == size;
    CloseHandle(overlapped.hEvent);
    return success;
}

bool WaitForClientIo(HANDLE pipe, OVERLAPPED& overlapped, DWORD timeoutMs,
                     DWORD& transferred) {
    transferred = 0;
    const DWORD waitResult = WaitForSingleObject(overlapped.hEvent, timeoutMs);
    if (waitResult == WAIT_OBJECT_0) {
        return GetOverlappedResult(pipe, &overlapped, &transferred, FALSE) != FALSE;
    }
    if (waitResult == WAIT_TIMEOUT || waitResult == WAIT_FAILED) {
        CancelIoEx(pipe, &overlapped);
        DWORD ignored = 0;
        GetOverlappedResult(pipe, &overlapped, &ignored, TRUE);
    }
    return false;
}

bool ReadExactWithTimeout(HANDLE pipe, void* data, DWORD size, DWORD timeoutMs) {
    auto* bytes = static_cast<BYTE*>(data);
    DWORD total = 0;
    while (total < size) {
        OVERLAPPED overlapped{};
        overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (overlapped.hEvent == nullptr) {
            return false;
        }
        DWORD chunk = 0;
        const BOOL ok = ReadFile(pipe, bytes + total, size - total, &chunk, &overlapped);
        bool success = false;
        if (ok) {
            success = true;
        } else if (GetLastError() == ERROR_IO_PENDING) {
            success = WaitForClientIo(pipe, overlapped, timeoutMs, chunk);
        }
        CloseHandle(overlapped.hEvent);
        if (!success || chunk == 0) {
            return false;
        }
        total += chunk;
    }
    return true;
}

bool WriteMessageWithTimeout(HANDLE pipe, const void* data, DWORD size, DWORD timeoutMs) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overlapped.hEvent == nullptr) {
        return false;
    }
    DWORD written = 0;
    const BOOL ok = WriteFile(pipe, data, size, &written, &overlapped);
    bool success = false;
    if (ok) {
        success = true;
    } else if (GetLastError() == ERROR_IO_PENDING) {
        success = WaitForClientIo(pipe, overlapped, timeoutMs, written);
    }
    CloseHandle(overlapped.hEvent);
    return success && written == size;
}

void PostOpenRequest(HWND target, std::wstring path) {
    if (target == nullptr) {
        return;
    }
    if (path.empty()) {
        PostMessageW(target, WM_APP_OPEN_PATH, 0, 0);
        return;
    }
    auto* payload = new std::wstring(std::move(path));
    if (!PostMessageW(target, WM_APP_OPEN_PATH, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
    }
}

}  // namespace

SingleInstance::~SingleInstance() {
    stopping_ = true;
    {
        std::lock_guard lock(pendingMutex_);
        notifyWindow_ = nullptr;
        pendingPaths_.clear();
    }
    if (stopEvent_ != nullptr) {
        SetEvent(stopEvent_);
    }
    {
        std::lock_guard lock(pipeMutex_);
        if (activePipe_ != nullptr) {
            CancelIoEx(activePipe_, nullptr);
        }
    }
    if (server_.joinable()) {
        server_.request_stop();
        server_.join();
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    if (mutex_ != nullptr) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

bool SingleInstance::Initialize() {
    mutex_ = CreateMutexW(nullptr, TRUE, L"Local\\MediaPeek.SingleInstance");
    if (mutex_ == nullptr) {
        return false;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
        primary_ = false;
        return false;
    }
    primary_ = true;
    return true;
}

bool SingleInstance::StartServer(HWND notifyWindow) {
    if (!primary_ || server_.joinable()) {
        return false;
    }
    {
        std::lock_guard lock(pendingMutex_);
        notifyWindow_ = notifyWindow;
    }
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent_ == nullptr) {
        return false;
    }
    stopping_ = false;
    server_ = std::jthread([this](std::stop_token stopToken) { ServerLoop(stopToken); });
    return true;
}

void SingleInstance::SetNotifyWindow(HWND notifyWindow) {
    std::lock_guard lock(pendingMutex_);
    notifyWindow_ = notifyWindow;
    if (notifyWindow == nullptr) {
        // 窗口销毁后不再保留请求，避免迟到投递到已释放的 HWND。
        pendingPaths_.clear();
        return;
    }
    // 持有锁补投，保证早到请求与随后到达的请求顺序一致。
    for (std::wstring& path : pendingPaths_) {
        PostOpenRequest(notifyWindow, std::move(path));
    }
    pendingPaths_.clear();
}

void SingleInstance::DeliverOpenRequest(std::wstring path) {
    std::lock_guard lock(pendingMutex_);
    if (notifyWindow_ == nullptr) {
        pendingPaths_.push_back(std::move(path));
        return;
    }
    PostOpenRequest(notifyWindow_, std::move(path));
}

std::wstring SingleInstance::PipeName() {
    DWORD sessionId = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &sessionId);
    return L"\\\\.\\pipe\\MediaPeek.Instance." + std::to_wstring(sessionId);
}

bool SingleInstance::SendOpenRequest(const std::wstring& path) const {
    const std::wstring pipeName = PipeName();
    HANDLE pipe = INVALID_HANDLE_VALUE;
    // 主实例的管道服务在窗口重初始化之前启动；这里仍保留约 3 秒退避，
    // 覆盖服务线程调度、杀软扫描或极慢启动，避免副实例过早放弃。
    for (int attempt = 0; attempt < 60; ++attempt) {
        pipe = CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            break;
        }
        Sleep(50);
    }
    if (pipe == INVALID_HANDLE_VALUE) {
        return false;
    }

    const DWORD pathBytes = static_cast<DWORD>(path.size() * sizeof(wchar_t));
    if (pathBytes > kMaxMessageBytes) {
        CloseHandle(pipe);
        return false;
    }
    std::vector<BYTE> message(sizeof(DWORD) + pathBytes);
    std::memcpy(message.data(), &pathBytes, sizeof(DWORD));
    if (pathBytes > 0) {
        std::memcpy(message.data() + sizeof(DWORD), path.data(), pathBytes);
    }
    if (!WriteMessageWithTimeout(pipe, message.data(), static_cast<DWORD>(message.size()),
                                 kClientIoTimeoutMs)) {
        CloseHandle(pipe);
        return false;
    }

    DWORD serverPid = 0;
    if (!ReadExactWithTimeout(pipe, &serverPid, sizeof(serverPid), kClientIoTimeoutMs)) {
        CloseHandle(pipe);
        return false;
    }
    AllowSetForegroundWindow(serverPid);
    const BYTE go = 1;
    if (!WriteMessageWithTimeout(pipe, &go, 1, kGoTimeoutMs)) {
        CloseHandle(pipe);
        return false;
    }
    CloseHandle(pipe);
    return true;
}

void SingleInstance::ServerLoop(std::stop_token stopToken) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!BuildCurrentUserSecurityDescriptor(descriptor)) {
        return;
    }
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.lpSecurityDescriptor = descriptor;
    attributes.bInheritHandle = FALSE;

    const auto closePipe = [this](HANDLE pipe) {
        {
            std::lock_guard lock(pipeMutex_);
            if (activePipe_ == pipe) {
                activePipe_ = nullptr;
            }
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    };

    const std::wstring pipeName = PipeName();
    bool firstInstance = true;
    while (!stopToken.stop_requested() && !stopping_) {
        const DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                               (firstInstance ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
        HANDLE pipe = CreateNamedPipeW(
            pipeName.c_str(), openMode,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
            kPipeBufferBytes, kPipeBufferBytes, 0, &attributes);
        firstInstance = false;
        if (pipe == INVALID_HANDLE_VALUE) {
            break;
        }
        {
            std::lock_guard lock(pipeMutex_);
            activePipe_ = pipe;
        }

        OVERLAPPED connectOverlapped{};
        connectOverlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        bool connected = false;
        if (connectOverlapped.hEvent != nullptr) {
            const BOOL connectResult = ConnectNamedPipe(pipe, &connectOverlapped);
            const DWORD connectError = GetLastError();
            if (connectResult) {
                connected = true;
            } else if (connectError == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (connectError == ERROR_IO_PENDING) {
                DWORD ignored = 0;
                const WaitOutcome outcome =
                    WaitForOverlapped(pipe, &connectOverlapped, stopEvent_, INFINITE, ignored);
                connected = outcome == WaitOutcome::Signaled;
            }
            CloseHandle(connectOverlapped.hEvent);
        }

        if (!connected) {
            closePipe(pipe);
            if (stopToken.stop_requested() || stopping_) {
                break;
            }
            continue;
        }

        std::vector<BYTE> message(kPipeBufferBytes);
        DWORD bytesRead = 0;
        const WaitOutcome readOutcome =
            ReadPipeMessage(pipe, stopEvent_, message, 2000, bytesRead);
        if (readOutcome != WaitOutcome::Signaled || bytesRead < sizeof(DWORD)) {
            closePipe(pipe);
            if (stopToken.stop_requested() || stopping_) {
                break;
            }
            continue;
        }

        DWORD pathBytes = 0;
        std::memcpy(&pathBytes, message.data(), sizeof(DWORD));
        if (pathBytes > kMaxMessageBytes || pathBytes % sizeof(wchar_t) != 0 ||
            bytesRead < sizeof(DWORD) + pathBytes) {
            closePipe(pipe);
            continue;
        }

        std::wstring path;
        if (pathBytes > 0) {
            path.assign(reinterpret_cast<const wchar_t*>(message.data() + sizeof(DWORD)),
                        pathBytes / sizeof(wchar_t));
        }

        const DWORD serverPid = GetCurrentProcessId();
        WritePipeMessage(pipe, stopEvent_, &serverPid, sizeof(serverPid));
        std::vector<BYTE> goBuffer(1);
        DWORD goBytes = 0;
        const WaitOutcome goOutcome =
            ReadPipeMessage(pipe, stopEvent_, goBuffer, kGoTimeoutMs, goBytes);

        closePipe(pipe);
        if (stopToken.stop_requested() || stopping_) {
            break;
        }
        if (goOutcome != WaitOutcome::Signaled) {
            continue;
        }

        // 窗口可能尚未创建：先在对象内缓存，SetNotifyWindow 后按顺序补投。
        DeliverOpenRequest(std::move(path));
    }
    LocalFree(descriptor);
}

}  // namespace mediapeek
