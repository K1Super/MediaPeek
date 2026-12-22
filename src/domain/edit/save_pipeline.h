#pragma once

#include <atomic>
#include <functional>
#include <string>

#include "domain/edit/edit_geometry.h"
#include "domain/image/image_data.h"

namespace mediapeek {

struct SaveTask {
    std::wstring sourcePath;
    std::wstring destinationPath;  // 临时文件；调用方负责原子替换
    SourceCaps caps;
    EditState state;
    bool allowLossyJpeg = false;
};

struct SaveOutcome {
    bool ok = false;
    bool nonPerfect = false;
    bool lossy = false;
    uint32_t width = 0;
    uint32_t height = 0;
    std::wstring error;
};

using SaveProgress = std::function<void(int percent)>;

SaveOutcome ExecuteSaveTask(const SaveTask& task, const std::atomic<bool>& cancelled,
                            const SaveProgress& progress);

}  // namespace mediapeek
