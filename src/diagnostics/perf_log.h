#pragma once

#include <string>

namespace mediapeek {

// 仅当设置环境变量 MEDIAPEEK_PERF_LOG 时写入性能日志，用于发布前门禁测量。
// 日志只包含事件名与耗时，不写入文件路径或用户内容。
bool PerfLogEnabled();
void PerfLogEvent(const char* eventName, double milliseconds);

}  // namespace mediapeek
