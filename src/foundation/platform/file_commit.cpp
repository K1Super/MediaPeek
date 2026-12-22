#include "foundation/platform/file_commit.h"

#include <objbase.h>

#include <algorithm>
#include <cwchar>
#include <vector>

#include "foundation/platform/path_utils.h"
#include "foundation/platform/temp_journal.h"
#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

constexpr DWORD kHashChunk = 64 * 1024;

uint64_t Fnv1a(const uint8_t* data, size_t size, uint64_t seed = 1469598103934665603ull) {
    uint64_t hash = seed;
    for (size_t index = 0; index < size; ++index) {
        hash ^= data[index];
        hash *= 1099511628211ull;
    }
    return hash;
}

bool ReadChunk(HANDLE file, uint64_t offset, DWORD size, std::vector<uint8_t>& buffer) {
    buffer.resize(size);
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, position, nullptr, FILE_BEGIN)) {
        return false;
    }
    DWORD read = 0;
    return ReadFile(file, buffer.data(), size, &read, nullptr) && read == size;
}

bool HashHandle(HANDLE file, uint64_t size, FileFingerprint& fingerprint) {
    if (size == 0) {
        fingerprint.headHash = 0;
        fingerprint.tailHash = 0;
        return true;
    }
    const DWORD headSize = static_cast<DWORD>(std::min<uint64_t>(size, kHashChunk));
    std::vector<uint8_t> buffer;
    if (!ReadChunk(file, 0, headSize, buffer)) {
        return false;
    }
    fingerprint.headHash = Fnv1a(buffer.data(), buffer.size());
    if (size <= kHashChunk) {
        fingerprint.tailHash = 0;
        return true;
    }
    const DWORD tailSize =
        static_cast<DWORD>(std::min<uint64_t>(kHashChunk, size - kHashChunk));
    if (!ReadChunk(file, size - tailSize, tailSize, buffer)) {
        return false;
    }
    fingerprint.tailHash = Fnv1a(buffer.data(), buffer.size());
    return true;
}

bool FillFingerprint(HANDLE file, bool includeFileId, FileFingerprint& fingerprint,
                     std::wstring& error) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info)) {
        error = L"无法读取文件信息（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0) {
        error = L"无法读取文件尺寸（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    fingerprint = FileFingerprint{};
    fingerprint.volumeSerial = static_cast<uint64_t>(info.dwVolumeSerialNumber);
    if (includeFileId) {
        fingerprint.fileId = (static_cast<uint64_t>(info.nFileIndexHigh) << 32) |
                             static_cast<uint64_t>(info.nFileIndexLow);
        fingerprint.hasFileId = true;
    }
    fingerprint.size = static_cast<uint64_t>(size.QuadPart);
    fingerprint.lastWrite = info.ftLastWriteTime;
    return HashHandle(file, fingerprint.size, fingerprint);
}

bool OpenReadShared(const std::wstring& path, DWORD shareMode, HANDLE& handle,
                    std::wstring& error) {
    handle = CreateFileW(path.c_str(), GENERIC_READ, shareMode, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = L"无法打开文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    return true;
}

bool QueryPathIdentity(const std::wstring& path, uint64_t& volumeSerial, uint64_t& fileId,
                       std::wstring& error) {
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法打开文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const BOOL ok = GetFileInformationByHandle(file, &info);
    const DWORD lastError = GetLastError();
    CloseHandle(file);
    if (!ok) {
        error = L"无法读取文件标识（" + FormatWin32Error(lastError) + L"）";
        return false;
    }
    volumeSerial = info.dwVolumeSerialNumber;
    fileId = (static_cast<uint64_t>(info.nFileIndexHigh) << 32) |
             static_cast<uint64_t>(info.nFileIndexLow);
    return true;
}

bool SamePathIdentity(HANDLE handle, const std::wstring& path, std::wstring& error) {
    BY_HANDLE_FILE_INFORMATION opened{};
    if (!GetFileInformationByHandle(handle, &opened)) {
        error = L"无法读取源文件信息（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    HANDLE current = INVALID_HANDLE_VALUE;
    if (!OpenReadShared(path, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, current,
                        error)) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION now{};
    const BOOL ok = GetFileInformationByHandle(current, &now);
    const DWORD lastError = GetLastError();
    CloseHandle(current);
    if (!ok) {
        error = L"无法校验源文件（" + FormatWin32Error(lastError) + L"）";
        return false;
    }
    if (opened.dwVolumeSerialNumber != now.dwVolumeSerialNumber ||
        opened.nFileIndexHigh != now.nFileIndexHigh ||
        opened.nFileIndexLow != now.nFileIndexLow) {
        error = L"源文件已被其他程序替换，已取消保存";
        return false;
    }
    return true;
}

std::wstring JoinPath(const std::wstring& directory, const std::wstring& name) {
    if (directory.empty()) {
        return name;
    }
    if (directory.back() == L'\\' || directory.back() == L'/') {
        return directory + name;
    }
    return directory + L"\\" + name;
}

bool RestoreBackup(const std::wstring& sourcePath, const std::wstring& backupPath,
                   std::wstring& error) {
    if (!MoveFileExW(backupPath.c_str(), sourcePath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = L"保存失败且无法恢复原文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    return true;
}

bool IsRetryableCommitError(DWORD error) {
    return error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED ||
           error == ERROR_LOCK_VIOLATION;
}

// 播放器、索引或安全软件可能短暂占用目标文件；提交做有界退避重试。
bool ReplaceFileWithRetry(const std::wstring& target, const std::wstring& temp,
                          const std::wstring& backup) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (ReplaceFileW(target.c_str(), temp.c_str(), backup.c_str(), 0, nullptr,
                         nullptr)) {
            return true;
        }
        const DWORD error = GetLastError();
        if (!IsRetryableCommitError(error)) {
            SetLastError(error);
            return false;
        }
        Sleep(50u * static_cast<DWORD>(attempt + 1));
    }
    return false;
}

bool MoveFileWithRetry(const std::wstring& from, const std::wstring& to, DWORD flags) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (MoveFileExW(from.c_str(), to.c_str(), flags)) {
            return true;
        }
        const DWORD error = GetLastError();
        if (!IsRetryableCommitError(error)) {
            SetLastError(error);
            return false;
        }
        Sleep(50u * static_cast<DWORD>(attempt + 1));
    }
    return false;
}

}  // namespace

bool SameFileIdentity(const std::wstring& left, const std::wstring& right, bool& same,
                      std::wstring& error) {
    same = false;
    if (left.empty() || right.empty()) {
        error = L"路径为空";
        return false;
    }
    const std::wstring normalizedLeft = NormalizePath(left);
    const std::wstring normalizedRight = NormalizePath(right);
    if (normalizedLeft.empty() || normalizedRight.empty()) {
        error = L"无法解析路径";
        return false;
    }
    if (_wcsicmp(normalizedLeft.c_str(), normalizedRight.c_str()) == 0) {
        same = true;
        return true;
    }
    // 任一侧不存在时不可能是同一文件；路径本身的有效性由后续流程校验。
    if (GetFileAttributesW(normalizedLeft.c_str()) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW(normalizedRight.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return true;
    }
    uint64_t leftVolume = 0;
    uint64_t leftId = 0;
    uint64_t rightVolume = 0;
    uint64_t rightId = 0;
    if (!QueryPathIdentity(normalizedLeft, leftVolume, leftId, error) ||
        !QueryPathIdentity(normalizedRight, rightVolume, rightId, error)) {
        return false;
    }
    same = leftVolume == rightVolume && leftId == rightId;
    return true;
}

SourceLock::~SourceLock() { Close(); }

SourceLock::SourceLock(SourceLock&& other) noexcept
    : handle_(other.handle_), path_(std::move(other.path_)), fingerprint_(other.fingerprint_) {
    other.handle_ = INVALID_HANDLE_VALUE;
}

SourceLock& SourceLock::operator=(SourceLock&& other) noexcept {
    if (this != &other) {
        Close();
        handle_ = other.handle_;
        path_ = std::move(other.path_);
        fingerprint_ = other.fingerprint_;
        other.handle_ = INVALID_HANDLE_VALUE;
    }
    return *this;
}

void SourceLock::Close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    path_.clear();
    fingerprint_ = FileFingerprint{};
}

bool SourceLock::Open(const std::wstring& path, std::wstring& error) {
    Close();
    path_ = path;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        error = L"无法读取源文件属性";
        return false;
    }
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        error = L"不支持覆盖符号链接或重解析点";
        return false;
    }
    if (!OpenReadShared(path, FILE_SHARE_READ | FILE_SHARE_DELETE, handle_, error)) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(handle_, &info) && info.nNumberOfLinks > 1) {
        error = L"不支持覆盖存在硬链接的文件";
        Close();
        return false;
    }
    if (!FillFingerprint(handle_, true, fingerprint_, error)) {
        Close();
        return false;
    }
    return true;
}

bool SourceLock::VerifyPathIdentity(std::wstring& error) const {
    if (handle_ == INVALID_HANDLE_VALUE) {
        error = L"源文件未锁定";
        return false;
    }
    return SamePathIdentity(handle_, path_, error);
}

bool SourceLock::VerifyFingerprint(std::wstring& error) const {
    if (handle_ == INVALID_HANDLE_VALUE) {
        error = L"源文件未锁定";
        return false;
    }
    FileFingerprint current;
    if (!FillFingerprint(handle_, true, current, error)) {
        return false;
    }
    if (!FingerprintMatches(fingerprint_, current, true) ||
        fingerprint_.lastWrite.dwLowDateTime != current.lastWrite.dwLowDateTime ||
        fingerprint_.lastWrite.dwHighDateTime != current.lastWrite.dwHighDateTime) {
        error = L"源文件已被其他程序修改，已取消保存";
        return false;
    }
    return true;
}

bool ComputeFileFingerprint(const std::wstring& path, bool includeFileId,
                            FileFingerprint& fingerprint, std::wstring& error) {
    HANDLE file = INVALID_HANDLE_VALUE;
    if (!OpenReadShared(path, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, file,
                        error)) {
        return false;
    }
    const bool ok = FillFingerprint(file, includeFileId, fingerprint, error);
    CloseHandle(file);
    return ok;
}

bool FingerprintMatches(const FileFingerprint& expected, const FileFingerprint& actual,
                        bool compareFileId) {
    if (expected.size != actual.size || expected.headHash != actual.headHash ||
        expected.tailHash != actual.tailHash) {
        return false;
    }
    if (compareFileId) {
        return expected.volumeSerial == actual.volumeSerial &&
               expected.fileId == actual.fileId;
    }
    return true;
}

bool BackupStillMatches(const std::wstring& backupPath, const FileFingerprint& original,
                        std::wstring& error) {
    FileFingerprint backup;
    if (!ComputeFileFingerprint(backupPath, false, backup, error)) {
        return false;
    }
    return FingerprintMatches(original, backup, false);
}

std::wstring MakeSiblingTempPath(const std::wstring& sourcePath, const wchar_t* tag,
                                 const wchar_t* extension) {
    const std::wstring directory = GetParentDirectory(sourcePath);
    GUID guid{};
    CoCreateGuid(&guid);
    wchar_t name[160]{};
    swprintf_s(name, L".mediapeek-%ls-%08lX%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X%ls",
               tag != nullptr ? tag : L"tmp", guid.Data1, guid.Data2, guid.Data3,
               guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3], guid.Data4[4],
               guid.Data4[5], guid.Data4[6], guid.Data4[7],
               extension != nullptr ? extension : L".tmp");
    return JoinPath(directory, name);
}

bool CommitOverwrite(SourceLock& sourceLock, const std::wstring& tempPath,
                     std::wstring& error) {
    if (!sourceLock.valid() || sourceLock.path().empty()) {
        error = L"源文件未锁定";
        return false;
    }
    if (!sourceLock.VerifyPathIdentity(error) || !sourceLock.VerifyFingerprint(error)) {
        return false;
    }
    const std::wstring& sourcePath = sourceLock.path();
    const DWORD attributes = GetFileAttributesW(sourcePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_READONLY) != 0) {
        error = L"文件为只读，无法覆盖保存";
        return false;
    }
    wchar_t volumePath[MAX_PATH]{};
    if (!GetVolumePathNameW(sourcePath.c_str(), volumePath, MAX_PATH) ||
        GetDriveTypeW(volumePath) != DRIVE_FIXED) {
        error = L"仅支持在本地固定磁盘上覆盖保存，请使用另存为";
        return false;
    }
    wchar_t fileSystem[32]{};
    if (!GetVolumeInformationW(volumePath, nullptr, 0, nullptr, nullptr, nullptr, fileSystem,
                               32) ||
        _wcsicmp(fileSystem, L"NTFS") != 0) {
        error = L"仅支持 NTFS 文件系统覆盖保存，请使用另存为";
        return false;
    }
    const std::wstring backup = MakeSiblingTempPath(sourcePath, L"bak", L".bak");
    // 尽力记录备份文件，崩溃后由启动清理移除残留；记录失败不影响保存主流程。
    std::wstring journalError;
    TempJournal::Record(backup, journalError);

    if (ReplaceFileWithRetry(sourcePath, tempPath, backup)) {
        if (!BackupStillMatches(backup, sourceLock.fingerprint(), error)) {
            RestoreBackup(sourcePath, backup, error);
            DeleteFileW(tempPath.c_str());
            TempJournal::Forget(backup);
            error = L"保存期间源文件被外部修改，已恢复原文件";
            return false;
        }
        DeleteFileW(backup.c_str());
        // 删除失败时保留日志条目，交由启动清理回收残留备份。
        if (GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES) {
            TempJournal::Forget(backup);
        }
        return true;
    }
    const DWORD replaceError = GetLastError();
    // 失败分支可能保留备份用于恢复；先移出清理日志，避免下次启动误删唯一副本。
    TempJournal::Forget(backup);
    const bool backupExists =
        GetFileAttributesW(backup.c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool sourceExists =
        GetFileAttributesW(sourcePath.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (backupExists) {
        if (RestoreBackup(sourcePath, backup, error)) {
            DeleteFileW(tempPath.c_str());
            error = L"覆盖保存失败，已恢复原文件（" +
                    FormatWin32Error(replaceError) + L"）";
        }
    } else if (sourceExists) {
        DeleteFileW(tempPath.c_str());
        error = L"覆盖保存失败（" + FormatWin32Error(replaceError) + L"）";
    } else if (GetFileAttributesW(tempPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (MoveFileWithRetry(tempPath, sourcePath, MOVEFILE_REPLACE_EXISTING)) {
            error = L"覆盖过程异常，已用新文件恢复原路径，请检查文件";
        } else {
            error = L"覆盖失败且无法恢复原路径，临时文件已保留";
        }
    } else {
        error = L"覆盖失败，原文件状态需要人工检查（" +
                FormatWin32Error(replaceError) + L"）";
    }
    return false;
}

bool CommitNewFile(const std::wstring& tempPath, const std::wstring& targetPath,
                   std::wstring& error) {
    if (!MoveFileWithRetry(tempPath, targetPath,
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = L"无法写入目标文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    return true;
}

}  // namespace mediapeek
