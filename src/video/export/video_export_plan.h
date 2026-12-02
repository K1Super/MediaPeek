#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "video/edit/video_edit_state.h"
#include "video/edit/video_probe.h"

namespace mediapeek {

struct VideoExportRequest {
    std::wstring sourcePath;
    std::wstring targetPath;  // 用户选择的目标；覆盖时为源路径
    std::wstring tempPath;    // 由调用方填充为同目录 .mediapeek-edit-*.mp4
    bool overwrite = false;
    VideoProbeInfo probe;  // 必须来自导出版锁定后的重新探测
    VideoEditState state;
};

struct VideoExportOutcome {
    bool ok = false;
    bool cancelled = false;
    std::wstring error;
    int outputWidth = 0;
    int outputHeight = 0;
    double outputDuration = 0.0;
    uint64_t outputBytes = 0;
};

using VideoExportProgress = std::function<void(int percent)>;

// 判断两个路径是否指向同一文件：先比较规范化路径，再比较卷序列号与文件 ID。
bool SameFileIdentity(const std::wstring& left, const std::wstring& right, bool& same,
                      std::wstring& error);

// 覆盖前预检，与 CommitOverwrite 的能力保持一致：本地固定磁盘、NTFS、非只读、
// 无硬链接、非重解析点。
bool EnsureOverwriteSupported(const std::wstring& sourcePath, std::wstring& error);

// 目标目录所在卷的可用空间必须覆盖输出预估的 1.2 倍再加 64 MB。
bool EnsureDiskSpace(const std::wstring& targetDirectory, uint64_t estimatedBytes,
                     std::wstring& error);

// 码率下限按像素率估算，同时不低于源码率的 1.1 倍；结果限制在 2–50 Mbps。
int64_t ComputeVideoTargetBitrate(int width, int height, double frameRate,
                                  int64_t sourceBitrate);

// 输出体积预估，仅用于磁盘空间校验，不作为精确产物大小承诺。
int64_t EstimateVideoExportBytes(const VideoProbeInfo& probe, const VideoEditState& state);

// 校验探测、编辑状态与目标路径，生成导出请求；tempPath 由调用方填写。
bool BuildVideoExportRequest(const std::wstring& sourcePath,
                             const std::wstring& targetPath,
                             const VideoProbeInfo& exportTimeProbe,
                             const VideoEditState& state, VideoExportRequest& request,
                             std::wstring& error);

}  // namespace mediapeek
