#include "domain/edit/edit_geometry.h"

#include <algorithm>
#include <cmath>

#include "domain/edit/crop_geometry.h"

namespace mediapeek {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kAngleEpsilon = 0.0001;
constexpr float kCropEpsilon = 0.0005f;

float AbsFloat(float value) { return value < 0.0f ? -value : value; }

D2D1_POINT_2F TransformPoint(const D2D1_MATRIX_3X2_F& matrix, float x, float y) {
    return D2D1::Point2F(x * matrix._11 + y * matrix._21 + matrix._31,
                         x * matrix._12 + y * matrix._22 + matrix._32);
}

void AccumulateBounds(const D2D1_MATRIX_3X2_F& matrix, float width, float height,
                      float& minX, float& minY, float& maxX, float& maxY) {
    const D2D1_POINT_2F corners[] = {
        TransformPoint(matrix, 0.0f, 0.0f),
        TransformPoint(matrix, width, 0.0f),
        TransformPoint(matrix, 0.0f, height),
        TransformPoint(matrix, width, height),
    };
    minX = corners[0].x;
    maxX = corners[0].x;
    minY = corners[0].y;
    maxY = corners[0].y;
    for (const D2D1_POINT_2F& corner : corners) {
        minX = std::min(minX, corner.x);
        maxX = std::max(maxX, corner.x);
        minY = std::min(minY, corner.y);
        maxY = std::max(maxY, corner.y);
    }
}

D2D1_MATRIX_3X2_F RotationQuarterTurns(int turns, float width, float height) {
    switch (((turns % 4) + 4) % 4) {
        case 1:
            return D2D1::Matrix3x2F(0.0f, 1.0f, -1.0f, 0.0f, height, 0.0f);
        case 2:
            return D2D1::Matrix3x2F(-1.0f, 0.0f, 0.0f, -1.0f, width, height);
        case 3:
            return D2D1::Matrix3x2F(0.0f, -1.0f, 1.0f, 0.0f, 0.0f, width);
        default:
            return D2D1::Matrix3x2F::Identity();
    }
}

}  // namespace

void NormalizeEditState(EditState& state) {
    state.rotationQuarterTurns = ((state.rotationQuarterTurns % 4) + 4) % 4;
    state.angleDegrees = std::clamp(state.angleDegrees, -45.0, 45.0);
    if (!std::isfinite(state.angleDegrees)) {
        state.angleDegrees = 0.0;
    }
    state.cropLeft = std::clamp(state.cropLeft, 0.0f, 1.0f);
    state.cropTop = std::clamp(state.cropTop, 0.0f, 1.0f);
    state.cropRight = std::clamp(state.cropRight, 0.0f, 1.0f);
    state.cropBottom = std::clamp(state.cropBottom, 0.0f, 1.0f);
    if (state.cropRight <= state.cropLeft || state.cropBottom <= state.cropTop) {
        state.cropLeft = 0.0f;
        state.cropTop = 0.0f;
        state.cropRight = 1.0f;
        state.cropBottom = 1.0f;
    }
}

bool EditStateHasCrop(const EditState& input) {
    EditState state = input;
    NormalizeEditState(state);
    return state.cropLeft > kCropEpsilon || state.cropTop > kCropEpsilon ||
           state.cropRight < 1.0f - kCropEpsilon ||
           state.cropBottom < 1.0f - kCropEpsilon;
}

bool EditStateEquals(const EditState& left, const EditState& right) {
    return left.rotationQuarterTurns == right.rotationQuarterTurns &&
           left.flipHorizontal == right.flipHorizontal &&
           left.flipVertical == right.flipVertical &&
           std::abs(left.angleDegrees - right.angleDegrees) < kAngleEpsilon &&
           std::abs(left.cropLeft - right.cropLeft) < kCropEpsilon &&
           std::abs(left.cropTop - right.cropTop) < kCropEpsilon &&
           std::abs(left.cropRight - right.cropRight) < kCropEpsilon &&
           std::abs(left.cropBottom - right.cropBottom) < kCropEpsilon;
}

bool EditStateIsIdentity(const EditState& input, uint32_t sourceWidth, uint32_t sourceHeight) {
    (void)sourceWidth;
    (void)sourceHeight;
    EditState state = input;
    NormalizeEditState(state);
    return state.rotationQuarterTurns == 0 && !state.flipHorizontal && !state.flipVertical &&
           std::abs(state.angleDegrees) < kAngleEpsilon && !EditStateHasCrop(state);
}

EditGeometry ComputeEditGeometry(const EditState& input, uint32_t logicalWidth,
                                 uint32_t logicalHeight, uint32_t textureWidth,
                                 uint32_t textureHeight) {
    EditGeometry geometry;
    if (logicalWidth == 0 || logicalHeight == 0 || textureWidth == 0 || textureHeight == 0) {
        return geometry;
    }
    EditState state = input;
    NormalizeEditState(state);
    geometry.sourceWidth = logicalWidth;
    geometry.sourceHeight = logicalHeight;
    geometry.angleDegrees = state.angleDegrees;
    geometry.rotationQuarterTurns = state.rotationQuarterTurns;
    geometry.flipHorizontal = state.flipHorizontal;
    geometry.flipVertical = state.flipVertical;

    D2D1_MATRIX_3X2_F matrix = D2D1::Matrix3x2F::Scale(
        static_cast<float>(logicalWidth) / static_cast<float>(textureWidth),
        static_cast<float>(logicalHeight) / static_cast<float>(textureHeight));
    if (state.flipHorizontal) {
        matrix = matrix * D2D1::Matrix3x2F(-1.0f, 0.0f, 0.0f, 1.0f,
                                          static_cast<float>(logicalWidth), 0.0f);
    }
    if (state.flipVertical) {
        matrix = matrix * D2D1::Matrix3x2F(1.0f, 0.0f, 0.0f, -1.0f, 0.0f,
                                          static_cast<float>(logicalHeight));
    }
    matrix = matrix * RotationQuarterTurns(state.rotationQuarterTurns,
                                           static_cast<float>(logicalWidth),
                                           static_cast<float>(logicalHeight));

    const bool swaps = state.rotationQuarterTurns % 2 == 1;
    const float rotatedWidth = static_cast<float>(swaps ? logicalHeight : logicalWidth);
    const float rotatedHeight = static_cast<float>(swaps ? logicalWidth : logicalHeight);
    const float centerX = rotatedWidth * 0.5f;
    const float centerY = rotatedHeight * 0.5f;

    float canvasWidth = rotatedWidth;
    float canvasHeight = rotatedHeight;
    if (std::abs(state.angleDegrees) >= kAngleEpsilon) {
        const float radians = static_cast<float>(state.angleDegrees * kPi / 180.0);
        matrix = matrix *
                 D2D1::Matrix3x2F::Translation(centerX, centerY) *
                 D2D1::Matrix3x2F::Rotation(static_cast<float>(state.angleDegrees)) *
                 D2D1::Matrix3x2F::Translation(-centerX, -centerY);

        float minX = 0.0f;
        float minY = 0.0f;
        float maxX = 0.0f;
        float maxY = 0.0f;
        AccumulateBounds(matrix, rotatedWidth, rotatedHeight, minX, minY, maxX, maxY);
        matrix = matrix * D2D1::Matrix3x2F::Translation(-minX, -minY);
        canvasWidth = maxX - minX;
        canvasHeight = maxY - minY;

        // 任意角度先内接最大无黑边区域，用户裁剪在此基础上继续。
        const float cosValue = AbsFloat(std::cos(radians));
        const float sinValue = AbsFloat(std::sin(radians));
        const float scaleX =
            rotatedWidth / (rotatedWidth * cosValue + rotatedHeight * sinValue);
        const float scaleY =
            rotatedHeight / (rotatedWidth * sinValue + rotatedHeight * cosValue);
        const float scale = std::min(scaleX, scaleY);
        const float inscribedWidth = std::max(1.0f, std::floor(rotatedWidth * scale));
        const float inscribedHeight = std::max(1.0f, std::floor(rotatedHeight * scale));
        const float insetX = (canvasWidth - inscribedWidth) * 0.5f;
        const float insetY = (canvasHeight - inscribedHeight) * 0.5f;
        matrix = matrix * D2D1::Matrix3x2F::Translation(-insetX, -insetY);
        canvasWidth = inscribedWidth;
        canvasHeight = inscribedHeight;
    }

    geometry.canvasWidth = static_cast<uint32_t>(std::max(1.0f, std::floor(canvasWidth)));
    geometry.canvasHeight = static_cast<uint32_t>(std::max(1.0f, std::floor(canvasHeight)));

    const CropRect normalized{state.cropLeft, state.cropTop, state.cropRight,
                              state.cropBottom};
    CropRect pixelCrop{normalized.left * static_cast<float>(geometry.canvasWidth),
                       normalized.top * static_cast<float>(geometry.canvasHeight),
                       normalized.right * static_cast<float>(geometry.canvasWidth),
                       normalized.bottom * static_cast<float>(geometry.canvasHeight)};
    pixelCrop = ClampCropToCanvas(pixelCrop, static_cast<float>(geometry.canvasWidth),
                                  static_cast<float>(geometry.canvasHeight), 1.0f);
    uint32_t cropX = std::min(
        static_cast<uint32_t>(std::max(0.0f, std::floor(pixelCrop.left + 0.5f))),
        geometry.canvasWidth - 1);
    uint32_t cropY = std::min(
        static_cast<uint32_t>(std::max(0.0f, std::floor(pixelCrop.top + 0.5f))),
        geometry.canvasHeight - 1);
    uint32_t cropWidth = static_cast<uint32_t>(
        std::max(1.0f, std::floor(pixelCrop.right - pixelCrop.left + 0.5f)));
    uint32_t cropHeight = static_cast<uint32_t>(
        std::max(1.0f, std::floor(pixelCrop.bottom - pixelCrop.top + 0.5f)));
    cropWidth = std::min(cropWidth, geometry.canvasWidth - cropX);
    cropHeight = std::min(cropHeight, geometry.canvasHeight - cropY);

    geometry.cropX = cropX;
    geometry.cropY = cropY;
    geometry.cropWidth = cropWidth;
    geometry.cropHeight = cropHeight;
    geometry.outputWidth = cropWidth;
    geometry.outputHeight = cropHeight;
    geometry.textureToOutput =
        matrix * D2D1::Matrix3x2F::Translation(-static_cast<float>(cropX),
                                               -static_cast<float>(cropY));
    return geometry;
}

}  // namespace mediapeek
