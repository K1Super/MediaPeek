#include "diagnostics/perf_log.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>

namespace mediapeek {
namespace {

std::wstring PerfLogPath() {
    wchar_t buffer[32768]{};
    const DWORD length = GetEnvironmentVariableW(L"MEDIAPEEK_PERF_LOG", buffer,
                                                 static_cast<DWORD>(std::size(buffer)));
    if (length == 0 || length >= std::size(buffer)) {
        return {};
    }
    return std::wstring(buffer, length);
}

}  // namespace

bool PerfLogEnabled() {
    return !PerfLogPath().empty();
}

void PerfLogEvent(const char* eventName, double milliseconds) {
    static std::mutex mutex;
    const std::wstring path = PerfLogPath();
    if (path.empty() || eventName == nullptr) {
        return;
    }
    std::lock_guard lock(mutex);
    std::ofstream stream(std::filesystem::path(path), std::ios::app);
    if (!stream) {
        return;
    }
    stream << eventName << "=" << milliseconds << "\n";
}

}  // namespace mediapeek
