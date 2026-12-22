#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace mediapeek {

struct FileFingerprint {
    uint64_t volumeSerial = 0;
    uint64_t fileId = 0;
    uint64_t size = 0;
    FILETIME lastWrite{};
    uint64_t headHash = 0;
    uint64_t tailHash = 0;
    bool hasFileId = false;
};

// 保存期间持有源文件句柄：共享 READ|DELETE，不共享 WRITE，阻止外部写入。
class SourceLock {
public:
    SourceLock() = default;
    ~SourceLock();
    SourceLock(const SourceLock&) = delete;
    SourceLock& operator=(const SourceLock&) = delete;
    SourceLock(SourceLock&& other) noexcept;
    SourceLock& operator=(SourceLock&& other) noexcept;

    bool Open(const std::wstring& path, std::wstring& error);
    void Close();
    bool valid() const { return handle_ != INVALID_HANDLE_VALUE; }
    const std::wstring& path() const { return path_; }
    const FileFingerprint& fingerprint() const { return fingerprint_; }
    bool VerifyPathIdentity(std::wstring& error) const;
    bool VerifyFingerprint(std::wstring& error) const;

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::wstring path_;
    FileFingerprint fingerprint_{};
};

bool ComputeFileFingerprint(const std::wstring& path, bool includeFileId,
                            FileFingerprint& fingerprint, std::wstring& error);
bool FingerprintMatches(const FileFingerprint& expected, const FileFingerprint& actual,
                        bool compareFileId);
bool BackupStillMatches(const std::wstring& backupPath, const FileFingerprint& original,
                        std::wstring& error);

// 判断两个路径是否指向同一文件：先比较规范化路径，再比较卷序列号与文件 ID。
// 任一侧不存在时返回成功且 same=false；无法读取标识时返回 false 并给出 error。
bool SameFileIdentity(const std::wstring& left, const std::wstring& right, bool& same,
                      std::wstring& error);

// 生成同目录临时路径；不创建文件。
std::wstring MakeSiblingTempPath(const std::wstring& sourcePath, const wchar_t* tag,
                                 const wchar_t* extension);

// 用 tempPath 原子替换 sourcePath。成功时删除临时 backup；失败时恢复原文件。
bool CommitOverwrite(SourceLock& sourceLock, const std::wstring& tempPath,
                     std::wstring& error);

bool CommitNewFile(const std::wstring& tempPath, const std::wstring& targetPath,
                   std::wstring& error);

}  // namespace mediapeek
