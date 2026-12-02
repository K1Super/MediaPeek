#pragma once

#include <cstdint>
#include <string>

namespace mediapeek {

// 仅当设置环境变量 MEDIAPEEK_PERF_LOG 时写入性能日志，用于发布前门禁测量。
// 日志只包含事件名、序号与数值，不写入文件路径或用户内容。
bool PerfLogEnabled();
void PerfLogEvent(const char* eventName, double milliseconds);
// 带序号的耗时事件，用于把一次切换的多个阶段关联起来。
void PerfLogTagged(const char* eventName, uint64_t tag, double milliseconds);
void PerfLogInteger(const char* eventName, long long value);
// 只用于白名单内的短枚举文本（如 hwdec 名称），调用方保证不含路径与用户内容。
void PerfLogText(const char* eventName, const char* value);
// 全样本记录：退出时统一输出 p50/p95/p99/p99.9/max，避免只看阈值超标样本。
void PerfRecordSample(const char* metricName, double value);
void PerfFlushMetrics();

}  // namespace mediapeek
