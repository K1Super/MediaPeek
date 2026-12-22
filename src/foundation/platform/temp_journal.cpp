#include "foundation/platform/temp_journal.h"

#include <windows.h>

#include <algorithm>
#include <vector>

#include "foundation/platform/path_utils.h"
#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

std::wstring JournalPath() {
    wchar_t localAppData[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }
    const std::wstring directory = std::wstring(localAppData) + L"\\MediaPeek";
    CreateDirectoryW(directory.c_str(), nullptr);
    return directory + L"\\temp-journal.txt";
}

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                           static_cast<int>(text.size()), nullptr, 0, nullptr,
                                           nullptr);
    if (length <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring FromUtf8(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), length);
    return result;
}

std::vector<std::wstring> ReadEntries() {
    std::vector<std::wstring> entries;
    const std::wstring path = JournalPath();
    if (path.empty()) {
        return entries;
    }
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return entries;
    }
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0) {
        std::string content(static_cast<size_t>(size.QuadPart), '\0');
        DWORD read = 0;
        if (ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &read, nullptr)) {
            content.resize(read);
            size_t start = 0;
            while (start < content.size()) {
                const size_t end = content.find('\n', start);
                std::string line = content.substr(start, end == std::string::npos
                                                            ? std::string::npos
                                                            : end - start);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (!line.empty()) {
                    entries.push_back(FromUtf8(line));
                }
                if (end == std::string::npos) {
                    break;
                }
                start = end + 1;
            }
        }
    }
    CloseHandle(file);
    return entries;
}

void WriteEntries(const std::vector<std::wstring>& entries) {
    const std::wstring path = JournalPath();
    if (path.empty()) {
        return;
    }
    const std::wstring temp = path + L".new";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    for (const std::wstring& entry : entries) {
        const std::string line = ToUtf8(entry) + "\r\n";
        DWORD written = 0;
        WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
    FlushFileBuffers(file);
    CloseHandle(file);
    MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

bool LooksLikeOurTemp(const std::wstring& path) {
    const std::wstring name = GetFileName(path);
    if (name.size() <= 20) {
        return false;
    }
    return name.rfind(L".mediapeek-edit-", 0) == 0 || name.rfind(L".mediapeek-bak-", 0) == 0;
}

}  // namespace

void TempJournal::CleanupStale() {
    const std::vector<std::wstring> entries = ReadEntries();
    for (const std::wstring& entry : entries) {
        if (!LooksLikeOurTemp(entry)) {
            continue;
        }
        const DWORD attributes = GetFileAttributesW(entry.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        DeleteFileW(entry.c_str());
    }
    WriteEntries({});
}

bool TempJournal::Record(const std::wstring& path, std::wstring& error) {
    const std::wstring journal = JournalPath();
    if (journal.empty()) {
        error = L"无法定位临时文件日志目录";
        return false;
    }
    HANDLE file = CreateFileW(journal.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法写入临时文件日志（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    const std::string line = ToUtf8(path) + "\r\n";
    DWORD written = 0;
    const BOOL ok = WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written,
                              nullptr);
    const DWORD lastError = GetLastError();
    FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok || written != line.size()) {
        error = L"临时文件日志写入失败（" + FormatWin32Error(lastError) + L"）";
        return false;
    }
    return true;
}

void TempJournal::Forget(const std::wstring& path) {
    std::vector<std::wstring> entries = ReadEntries();
    entries.erase(std::remove(entries.begin(), entries.end(), path), entries.end());
    WriteEntries(entries);
}

}  // namespace mediapeek
