#include "foundation/diagnostics/perf_log.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mediapeek {
namespace {

constexpr size_t kMaxSamplesPerMetric = 200000;

struct MetricSamples {
    std::vector<double> values;
    bool truncated = false;
};

std::mutex& MetricsMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<std::string, MetricSamples>& Metrics() {
    static std::unordered_map<std::string, MetricSamples> metrics;
    return metrics;
}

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

namespace {

void AppendLine(const std::string& line) {
    static std::mutex mutex;
    const std::wstring path = PerfLogPath();
    if (path.empty()) {
        return;
    }
    std::lock_guard lock(mutex);
    std::ofstream stream(std::filesystem::path(path), std::ios::app);
    if (!stream) {
        return;
    }
    stream << line << "\n";
}

}  // namespace

void PerfLogEvent(const char* eventName, double milliseconds) {
    if (eventName == nullptr) {
        return;
    }
    std::string line(eventName);
    line += "=";
    line += std::to_string(milliseconds);
    AppendLine(line);
}

void PerfLogTagged(const char* eventName, uint64_t tag, double milliseconds) {
    if (eventName == nullptr) {
        return;
    }
    std::string line(eventName);
    line += "#";
    line += std::to_string(tag);
    line += "=";
    line += std::to_string(milliseconds);
    AppendLine(line);
}

void PerfLogInteger(const char* eventName, long long value) {
    if (eventName == nullptr) {
        return;
    }
    std::string line(eventName);
    line += "=";
    line += std::to_string(value);
    AppendLine(line);
}

void PerfLogText(const char* eventName, const char* value) {
    if (eventName == nullptr || value == nullptr || *value == '\0') {
        return;
    }
    std::string text(value);
    // 防止日志被写入换行或路径分隔符等不可控内容。
    for (char& ch : text) {
        if (ch == '\n' || ch == '\r' || ch == '\\' || ch == '/') {
            ch = '_';
        }
    }
    if (text.size() > 64) {
        text.resize(64);
    }
    std::string line(eventName);
    line += "=";
    line += text;
    AppendLine(line);
}

void PerfRecordSample(const char* metricName, double value) {
    if (!PerfLogEnabled() || metricName == nullptr || !std::isfinite(value)) {
        return;
    }
    std::lock_guard lock(MetricsMutex());
    MetricSamples& metric = Metrics()[metricName];
    if (metric.values.size() >= kMaxSamplesPerMetric) {
        metric.truncated = true;
        return;
    }
    metric.values.push_back(value);
}

void PerfFlushMetrics() {
    if (!PerfLogEnabled()) {
        return;
    }
    std::unordered_map<std::string, MetricSamples> metrics;
    {
        std::lock_guard lock(MetricsMutex());
        metrics.swap(Metrics());
    }
    const auto percentile = [](const std::vector<double>& sorted, double ratio) {
        if (sorted.empty()) {
            return 0.0;
        }
        const double position = ratio * static_cast<double>(sorted.size() - 1);
        const size_t lower = static_cast<size_t>(std::floor(position));
        const size_t upper = static_cast<size_t>(std::ceil(position));
        if (lower == upper) {
            return sorted[lower];
        }
        const double weight = position - static_cast<double>(lower);
        return sorted[lower] * (1.0 - weight) + sorted[upper] * weight;
    };
    for (auto& [name, metric] : metrics) {
        std::vector<double>& values = metric.values;
        if (values.empty()) {
            continue;
        }
        std::sort(values.begin(), values.end());
        PerfLogInteger((name + "#count").c_str(), static_cast<long long>(values.size()));
        PerfLogInteger((name + "#truncated").c_str(), metric.truncated ? 1 : 0);
        PerfLogEvent((name + "#p50").c_str(), percentile(values, 0.50));
        PerfLogEvent((name + "#p95").c_str(), percentile(values, 0.95));
        PerfLogEvent((name + "#p99").c_str(), percentile(values, 0.99));
        PerfLogEvent((name + "#p999").c_str(), percentile(values, 0.999));
        PerfLogEvent((name + "#max").c_str(), values.back());
    }
}

}  // namespace mediapeek
