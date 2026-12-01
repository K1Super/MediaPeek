#include "edit/save_pipeline.h"

#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <vector>

#include "image/exif_transform.h"
#include "image/jpeg_lossless.h"
#include "image/metadata_fixer.h"
#include "image/save_render.h"
#include "image/wic_transform.h"
#include "platform/path_utils.h"

namespace mediapeek {
namespace {

// 保存任务可能运行在未初始化 COM 的工作线程；WIC 编码依赖 COM，统一在此作用域初始化。
struct ComScope {
    ComScope() : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComScope() {
        if (result == S_OK || result == S_FALSE) {
            CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    HRESULT result;
};

SourceContainer ContainerFromPath(const std::wstring& path, SourceContainer fallback) {
    std::wstring extension = GetExtension(path);
    std::transform(extension.begin(), extension.end(), extension.begin(), towlower);
    if (extension == L".jpg" || extension == L".jpeg" || extension == L".jpe" ||
        extension == L".jfif") {
        return SourceContainer::Jpeg;
    }
    if (extension == L".png") {
        return SourceContainer::Png;
    }
    if (extension == L".bmp" || extension == L".dib") {
        return SourceContainer::Bmp;
    }
    if (extension == L".tif" || extension == L".tiff") {
        return SourceContainer::Tiff;
    }
    return fallback;
}

Dihedral UserDihedral(const EditState& state) {
    Dihedral transform = Dihedral::Identity;
    if (state.flipHorizontal) {
        transform = ComposeDihedral(Dihedral::FlipHorizontal, transform);
    }
    if (state.flipVertical) {
        transform = ComposeDihedral(Dihedral::FlipVertical, transform);
    }
    for (int turn = 0; turn < state.rotationQuarterTurns; ++turn) {
        transform = ComposeDihedral(Dihedral::Rotate90, transform);
    }
    return transform;
}

bool Cancelled(const std::atomic<bool>& cancelled, SaveOutcome& outcome) {
    if (cancelled.load()) {
        outcome.error = L"已取消";
        return true;
    }
    return false;
}

void Report(const SaveProgress& progress, int percent) {
    if (progress) {
        progress(percent);
    }
}

bool CropBitmap(const RgbaBitmap& source, uint32_t x, uint32_t y, uint32_t width,
                uint32_t height, RgbaBitmap& output, std::wstring& error) {
    if (width == 0 || height == 0 || x + width > source.width || y + height > source.height) {
        error = L"裁剪区域无效";
        return false;
    }
    output = RgbaBitmap{};
    output.width = width;
    output.height = height;
    output.stride = width * 4;
    output.hasAlpha = source.hasAlpha;
    output.isGrayscale = source.isGrayscale;
    output.pixels.resize(static_cast<size_t>(output.stride) * height);
    for (uint32_t row = 0; row < height; ++row) {
        const uint8_t* sourceRow =
            source.pixels.data() +
            static_cast<size_t>(y + row) * source.stride + static_cast<size_t>(x) * 4;
        uint8_t* destinationRow = output.pixels.data() + static_cast<size_t>(row) * output.stride;
        std::memcpy(destinationRow, sourceRow, output.stride);
    }
    return true;
}

}  // namespace

SaveOutcome ExecuteSaveTask(const SaveTask& task, const std::atomic<bool>& cancelled,
                            const SaveProgress& progress) {
    ComScope com;
    SaveOutcome outcome;
    if (task.sourcePath.empty() || task.destinationPath.empty()) {
        outcome.error = L"保存路径无效";
        return outcome;
    }
    if (Cancelled(cancelled, outcome)) {
        return outcome;
    }
    const SourceContainer container = ContainerFromPath(task.sourcePath, task.caps.container);
    // 另存为时目标扩展名决定实际编码格式；覆盖保存的临时文件扩展名为 .tmp，沿用源容器。
    const SourceContainer outputContainer = ContainerFromPath(task.destinationPath, container);
    if (container == SourceContainer::Unknown || outputContainer == SourceContainer::Unknown) {
        outcome.error = L"不支持保存该格式";
        return outcome;
    }
    EditState state = task.state;
    NormalizeEditState(state);
    const uint32_t logicalWidth =
        task.caps.logicalWidth > 0 ? task.caps.logicalWidth : task.caps.storedWidth;
    const uint32_t logicalHeight =
        task.caps.logicalHeight > 0 ? task.caps.logicalHeight : task.caps.storedHeight;
    if (logicalWidth == 0 || logicalHeight == 0) {
        outcome.error = L"源图像尺寸无效";
        return outcome;
    }

    const bool hasCrop = EditStateHasCrop(state);
    const bool hasAngle = std::abs(state.angleDegrees) >= 0.0001;
    const bool swaps = state.rotationQuarterTurns % 2 == 1;
    const uint32_t displayWidth = swaps ? logicalHeight : logicalWidth;
    const uint32_t displayHeight = swaps ? logicalWidth : logicalHeight;

    if (container == SourceContainer::Jpeg && outputContainer == SourceContainer::Jpeg &&
        task.caps.jpegHeaderValid && !task.caps.isCmyk && !task.caps.hasMpf && !hasCrop &&
        !hasAngle) {
        Report(progress, 10);
        std::vector<uint8_t> sourceBytes;
        std::wstring error;
        if (!ReadWholeFile(task.sourcePath, sourceBytes, error)) {
            outcome.error = error;
            return outcome;
        }
        if (Cancelled(cancelled, outcome)) {
            return outcome;
        }
        const Dihedral composed = ComposeDihedral(
            UserDihedral(state), ToDihedral(task.caps.orientation));
        std::vector<uint8_t> transformed;
        bool perfect = false;
        if (!TransformJpegBytes(sourceBytes, composed, transformed, perfect, error)) {
            outcome.error = error;
            return outcome;
        }
        if (perfect) {
            if (!WriteWholeFile(task.destinationPath, transformed.data(), transformed.size(),
                                error)) {
                outcome.error = error;
                return outcome;
            }
            if (!FixJpegMetadataFile(task.destinationPath, displayWidth, displayHeight,
                                     error)) {
                outcome.error = error;
                return outcome;
            }
            outcome.ok = true;
            outcome.lossy = false;
            outcome.width = displayWidth;
            outcome.height = displayHeight;
            Report(progress, 100);
            return outcome;
        }
        if (!task.allowLossyJpeg) {
            outcome.nonPerfect = true;
            outcome.error = L"该 JPEG 无法在保持尺寸与全部像素的前提下无损旋转";
            return outcome;
        }
    }

    if (outputContainer == SourceContainer::Jpeg && !task.allowLossyJpeg) {
        outcome.nonPerfect = true;
        outcome.error = L"该 JPEG 需要重新编码，请选择无损另存或高质量重编码";
        return outcome;
    }

    Report(progress, 15);
    RgbaBitmap oriented;
    std::wstring error;
    if (!LoadOrientedRgba(task.sourcePath, task.caps, oriented, error)) {
        outcome.error = error;
        return outcome;
    }
    if (Cancelled(cancelled, outcome)) {
        return outcome;
    }
    Report(progress, 35);
    RgbaBitmap transformed;
    if (!ApplyD4Transform(oriented, state.rotationQuarterTurns, state.flipHorizontal,
                          state.flipVertical, transformed, error)) {
        outcome.error = error;
        return outcome;
    }
    if (Cancelled(cancelled, outcome)) {
        return outcome;
    }
    Report(progress, 50);

    RgbaBitmap output = std::move(transformed);
    if (hasAngle) {
        // 任意角度与裁剪合成到同一次高质量渲染，输出即裁剪结果。
        EditState angleState = state;
        angleState.rotationQuarterTurns = 0;
        angleState.flipHorizontal = false;
        angleState.flipVertical = false;
        const EditGeometry geometry =
            ComputeEditGeometry(angleState, output.width, output.height, output.width,
                                output.height);
        RgbaBitmap rendered;
        const bool opaque = outputContainer == SourceContainer::Jpeg ||
                            outputContainer == SourceContainer::Bmp;
        if (!RenderWithMatrix(output, geometry.textureToOutput, geometry.outputWidth,
                              geometry.outputHeight, opaque, rendered, error)) {
            outcome.error = error;
            return outcome;
        }
        output = std::move(rendered);
    } else if (hasCrop) {
        EditState cropState = state;
        cropState.rotationQuarterTurns = 0;
        cropState.flipHorizontal = false;
        cropState.flipVertical = false;
        const EditGeometry geometry =
            ComputeEditGeometry(cropState, output.width, output.height, output.width,
                                output.height);
        RgbaBitmap cropped;
        if (!CropBitmap(output, geometry.cropX, geometry.cropY, geometry.cropWidth,
                        geometry.cropHeight, cropped, error)) {
            outcome.error = error;
            return outcome;
        }
        output = std::move(cropped);
    }
    if (Cancelled(cancelled, outcome)) {
        return outcome;
    }
    Report(progress, 75);

    if (!EncodeRgba(task.sourcePath, task.destinationPath, output, outputContainer, 0.95,
                    error)) {
        outcome.error = error;
        return outcome;
    }
    if (outputContainer == SourceContainer::Jpeg) {
        if (!FixJpegMetadataFile(task.destinationPath, output.width, output.height, error)) {
            outcome.error = error;
            return outcome;
        }
    } else if (outputContainer == SourceContainer::Tiff && task.caps.orientation > 1) {
        // TIFF 输出不继承源元数据块，这里确认方向已归位，防止再次打开时二次旋转。
        uint16_t orientation = 1;
        if (!ReadOrientationFromFile(task.destinationPath, orientation, error)) {
            outcome.error = error;
            return outcome;
        }
        if (orientation != 1) {
            outcome.error = L"无法重置 TIFF 方向元数据";
            return outcome;
        }
    }
    outcome.ok = true;
    outcome.lossy = outputContainer == SourceContainer::Jpeg;
    outcome.width = output.width;
    outcome.height = output.height;
    Report(progress, 100);
    return outcome;
}

}  // namespace mediapeek
