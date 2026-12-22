#pragma once

#include <atomic>

#include "domain/video/export/video_export_plan.h"

namespace mediapeek {

// 在调用线程同步执行转码，仅写入 request.tempPath。
// 取消或失败时删除临时文件；成功后由调用方执行原子替换。
bool ExecuteVideoTranscode(const VideoExportRequest& request,
                           const std::atomic<bool>& cancelled,
                           const VideoExportProgress& progress,
                           VideoExportOutcome& outcome);

}  // namespace mediapeek
