#include "domain/video/export/video_export_plan.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "foundation/platform/file_commit.h"
#include "foundation/platform/path_utils.h"
#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

constexpr uint64_t kMiB = 1024ull * 1024ull;
constexpr uint64_t kDiskSafetyMargin = 64ull * kMiB;

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle) : handle_(handle) {}
    ~ScopedHandle() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    HANDLE get() const { return handle_; }
    bool valid() const { return handle_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

std::wstring FormatMegabytes(uint64_t bytes) {
    const uint64_t megabytes = (bytes + kMiB - 1) / kMiB;
    return std::to_wstring(megabytes);
}

}  // namespace

bool EnsureOverwriteSupported(const std::wstring& sourcePath, std::wstring& error) {
    if (sourcePath.empty()) {
        error = L"源文件路径为空";
        return false;
    }
    const DWORD attributes = GetFileAttributesW(sourcePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        error = L"无法读取源文件属性（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        error = L"源路径不是文件";
        return false;
    }
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        error = L"不支持覆盖符号链接或重解析点";
        return false;
    }
    if ((attributes & FILE_ATTRIBUTE_READONLY) != 0) {
        error = L"源文件为只读，无法覆盖保存";
        return false;
    }

    ScopedHandle file(CreateFileW(sourcePath.c_str(), FILE_READ_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) {
        error = L"无法锁定源文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info)) {
        error = L"无法读取源文件信息（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    if (info.nNumberOfLinks > 1) {
        error = L"源文件存在硬链接，无法覆盖保存";
        return false;
    }

    wchar_t volumePath[MAX_PATH]{};
    if (!GetVolumePathNameW(sourcePath.c_str(), volumePath, MAX_PATH)) {
        error = L"无法确定源文件所在卷（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    if (GetDriveTypeW(volumePath) != DRIVE_FIXED) {
        error = L"仅支持在本地固定磁盘上覆盖保存，请使用另存为";
        return false;
    }
    wchar_t fileSystem[16]{};
    if (!GetVolumeInformationW(volumePath, nullptr, 0, nullptr, nullptr, nullptr, fileSystem,
                               16)) {
        error = L"无法读取文件系统信息（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    if (_wcsicmp(fileSystem, L"NTFS") != 0) {
        error = L"仅支持 NTFS 文件系统覆盖保存，请使用另存为";
        return false;
    }
    return true;
}

bool EnsureDiskSpace(const std::wstring& targetDirectory, uint64_t estimatedBytes,
                     std::wstring& error) {
    if (targetDirectory.empty()) {
        error = L"目标目录为空";
        return false;
    }
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(targetDirectory.c_str(), &available, nullptr, nullptr)) {
        error = L"无法读取磁盘可用空间（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    const uint64_t margin = estimatedBytes / 5;
    uint64_t required = 0;
    if (estimatedBytes > UINT64_MAX - margin - kDiskSafetyMargin) {
        required = UINT64_MAX;
    } else {
        required = estimatedBytes + margin + kDiskSafetyMargin;
    }
    if (available.QuadPart < required) {
        error = L"磁盘空间不足：需要约 " + FormatMegabytes(required) + L" MB，可用 " +
                FormatMegabytes(available.QuadPart) + L" MB";
        return false;
    }
    return true;
}

int64_t ComputeVideoTargetBitrate(int width, int height, double frameRate,
                                  int64_t sourceBitrate) {
    if (width <= 0 || height <= 0) {
        return 0;
    }
    const double fps = std::clamp(frameRate > 0.0 ? frameRate : 30.0, 24.0, 60.0);
    const double floorBits =
        static_cast<double>(width) * static_cast<double>(height) * fps * 0.08;
    const double sourceBits = static_cast<double>(std::max<int64_t>(0, sourceBitrate));
    double target = std::max(sourceBits * 1.1, floorBits);
    target = std::clamp(target, 2'000'000.0, 50'000'000.0);
    return static_cast<int64_t>(target);
}

int64_t EstimateVideoExportBytes(const VideoProbeInfo& probe, const VideoEditState& state) {
    const VideoEditGeometry geometry =
        ComputeVideoEditGeometry(state, probe.displayWidth, probe.displayHeight,
                                 probe.duration, probe.averageFrameRate);
    if (geometry.outputWidth <= 0 || geometry.outputDuration <= 0.0) {
        return 0;
    }
    const int64_t videoBitrate =
        ComputeVideoTargetBitrate(geometry.outputWidth, geometry.outputHeight,
                                  probe.averageFrameRate, probe.sourceVideoBitrate);
    const int64_t audioBitrate =
        probe.audioStreams > 0 ? (probe.audioChannels > 2 ? 384'000 : 192'000) : 0;
    const double bytes = static_cast<double>(videoBitrate + audioBitrate) *
                         geometry.outputDuration / 8.0;
    if (!(bytes > 0.0)) {
        return 0;
    }
    return static_cast<int64_t>(bytes);
}

bool BuildVideoExportRequest(const std::wstring& sourcePath,
                             const std::wstring& targetPath,
                             const VideoProbeInfo& exportTimeProbe,
                             const VideoEditState& state, VideoExportRequest& request,
                             std::wstring& error) {
    request = {};
    if (sourcePath.empty() || targetPath.empty()) {
        error = L"源路径或目标路径为空";
        return false;
    }
    const DWORD sourceAttributes = GetFileAttributesW(sourcePath.c_str());
    if (sourceAttributes == INVALID_FILE_ATTRIBUTES ||
        (sourceAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        error = L"源文件不存在或不可访问";
        return false;
    }
    if (!exportTimeProbe.readable) {
        error = exportTimeProbe.rejectDetail.empty() ? L"无法读取视频信息"
                                                     : exportTimeProbe.rejectDetail;
        return false;
    }
    if (!exportTimeProbe.editable) {
        error = exportTimeProbe.rejectDetail.empty() ? L"当前视频不支持编辑"
                                                     : exportTimeProbe.rejectDetail;
        return false;
    }
    const VideoEditGeometry geometry =
        ComputeVideoEditGeometry(state, exportTimeProbe.displayWidth,
                                 exportTimeProbe.displayHeight, exportTimeProbe.duration,
                                 exportTimeProbe.averageFrameRate);
    if (geometry.outputWidth <= 0 || geometry.outputHeight <= 0) {
        error = L"导出尺寸无效";
        return false;
    }
    if (VideoEditStateIsIdentity(state, exportTimeProbe.duration)) {
        error = L"当前没有可导出的编辑";
        return false;
    }

    bool sameFile = false;
    if (!SameFileIdentity(sourcePath, targetPath, sameFile, error)) {
        return false;
    }
    if (sameFile) {
        if (!EnsureOverwriteSupported(sourcePath, error)) {
            return false;
        }
    } else {
        const std::wstring parent = GetParentDirectory(targetPath);
        const DWORD parentAttributes = GetFileAttributesW(parent.c_str());
        if (parentAttributes == INVALID_FILE_ATTRIBUTES ||
            (parentAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            error = L"目标目录不存在";
            return false;
        }
    }

    // 导出开始前按预估值校验目标卷空间，避免转码到一半才因磁盘不足失败。
    const int64_t estimatedBytes = EstimateVideoExportBytes(exportTimeProbe, state);
    if (!EnsureDiskSpace(GetParentDirectory(targetPath),
                         static_cast<uint64_t>(std::max<int64_t>(0, estimatedBytes)),
                         error)) {
        return false;
    }

    request.sourcePath = sourcePath;
    request.targetPath = targetPath;
    request.overwrite = sameFile;
    request.probe = exportTimeProbe;
    request.state = state;
    return true;
}

}  // namespace mediapeek
