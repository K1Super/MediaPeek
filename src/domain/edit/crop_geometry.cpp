#include "domain/edit/crop_geometry.h"

#include <algorithm>
#include <cmath>

namespace mediapeek {
namespace {

CropRect Sanitize(CropRect rect, float canvasWidth, float canvasHeight, float minSize) {
    if (rect.right < rect.left) {
        std::swap(rect.left, rect.right);
    }
    if (rect.bottom < rect.top) {
        std::swap(rect.top, rect.bottom);
    }
    const float minWidth = std::min(minSize, canvasWidth);
    const float minHeight = std::min(minSize, canvasHeight);
    rect.left = std::clamp(rect.left, 0.0f, canvasWidth - minWidth);
    rect.right = std::clamp(rect.right, rect.left + minWidth, canvasWidth);
    rect.top = std::clamp(rect.top, 0.0f, canvasHeight - minHeight);
    rect.bottom = std::clamp(rect.bottom, rect.top + minHeight, canvasHeight);
    return rect;
}

CropRect NormalizedRotateClockwise(const CropRect& r) {
    return CropRect{1.0f - r.bottom, r.left, 1.0f - r.top, r.right};
}

}  // namespace

float CropAspectPreset(int preset, float canvasWidth, float canvasHeight) {
    if (canvasWidth <= 0.0f || canvasHeight <= 0.0f) {
        return 0.0f;
    }
    switch (preset) {
        case 0:
            return 0.0f;
        case 1:
            return canvasWidth / canvasHeight;
        case 2:
            return 1.0f;
        case 3:
            return 4.0f / 3.0f;
        case 4:
            return 3.0f / 2.0f;
        case 5:
            return 16.0f / 9.0f;
        default:
            return 0.0f;
    }
}

CropRect MakeFullCrop(float canvasWidth, float canvasHeight) {
    return CropRect{0.0f, 0.0f, std::max(0.0f, canvasWidth), std::max(0.0f, canvasHeight)};
}

CropRect FitCropAspect(float canvasWidth, float canvasHeight, float aspect) {
    if (canvasWidth <= 0.0f || canvasHeight <= 0.0f) {
        return CropRect{};
    }
    if (aspect <= 0.0f) {
        return MakeFullCrop(canvasWidth, canvasHeight);
    }
    float width = canvasWidth;
    float height = width / aspect;
    if (height > canvasHeight) {
        height = canvasHeight;
        width = height * aspect;
    }
    const float left = (canvasWidth - width) * 0.5f;
    const float top = (canvasHeight - height) * 0.5f;
    return CropRect{left, top, left + width, top + height};
}

CropRect ClampCropToCanvas(const CropRect& rect, float canvasWidth, float canvasHeight,
                           float minSize) {
    if (canvasWidth <= 0.0f || canvasHeight <= 0.0f) {
        return CropRect{};
    }
    return Sanitize(rect, canvasWidth, canvasHeight, minSize);
}

CropRect MoveCrop(const CropRect& rect, float deltaX, float deltaY, float canvasWidth,
                  float canvasHeight) {
    const float width = rect.right - rect.left;
    const float height = rect.bottom - rect.top;
    float left = std::clamp(rect.left + deltaX, 0.0f, std::max(0.0f, canvasWidth - width));
    float top = std::clamp(rect.top + deltaY, 0.0f, std::max(0.0f, canvasHeight - height));
    return CropRect{left, top, left + width, top + height};
}

CropRect ScaleCropRect(const CropRect& rect, float oldCanvasWidth, float oldCanvasHeight,
                       float newCanvasWidth, float newCanvasHeight) {
    if (oldCanvasWidth <= 0.0f || oldCanvasHeight <= 0.0f || newCanvasWidth <= 0.0f ||
        newCanvasHeight <= 0.0f) {
        return rect;
    }
    const float scaleX = newCanvasWidth / oldCanvasWidth;
    const float scaleY = newCanvasHeight / oldCanvasHeight;
    return CropRect{rect.left * scaleX, rect.top * scaleY, rect.right * scaleX,
                    rect.bottom * scaleY};
}

CropRect ResizeCrop(const CropRect& rect, CropHit handle, float deltaX, float deltaY,
                    float aspect, float canvasWidth, float canvasHeight, float minSize) {
    if (handle == CropHit::None) {
        return ClampCropToCanvas(rect, canvasWidth, canvasHeight, minSize);
    }
    if (handle == CropHit::Move) {
        return MoveCrop(rect, deltaX, deltaY, canvasWidth, canvasHeight);
    }
    const bool movingLeft =
        handle == CropHit::Left || handle == CropHit::TopLeft || handle == CropHit::BottomLeft;
    const bool movingRight = handle == CropHit::Right || handle == CropHit::TopRight ||
                             handle == CropHit::BottomRight;
    const bool movingTop =
        handle == CropHit::Top || handle == CropHit::TopLeft || handle == CropHit::TopRight;
    const bool movingBottom = handle == CropHit::Bottom || handle == CropHit::BottomLeft ||
                              handle == CropHit::BottomRight;

    CropRect result = rect;
    if (aspect <= 0.0f) {
        if (movingLeft) {
            result.left = std::min(rect.left + deltaX, rect.right - minSize);
        }
        if (movingRight) {
            result.right = std::max(rect.right + deltaX, rect.left + minSize);
        }
        if (movingTop) {
            result.top = std::min(rect.top + deltaY, rect.bottom - minSize);
        }
        if (movingBottom) {
            result.bottom = std::max(rect.bottom + deltaY, rect.top + minSize);
        }
        return Sanitize(result, canvasWidth, canvasHeight, minSize);
    }

    // 固定比例：以对侧（角）或中线（边）为锚点缩放，角拖拽时跟随位移更大的方向。
    const float anchorX = movingLeft ? rect.right
                                     : (movingRight ? rect.left : (rect.left + rect.right) * 0.5f);
    const float anchorY = movingTop ? rect.bottom
                                    : (movingBottom ? rect.top : (rect.top + rect.bottom) * 0.5f);
    const float cursorX = movingLeft ? rect.left + deltaX
                                     : (movingRight ? rect.right + deltaX : anchorX);
    const float cursorY = movingTop ? rect.top + deltaY
                                    : (movingBottom ? rect.bottom + deltaY : anchorY);
    const float widthFromCursor = std::fabs(cursorX - anchorX);
    const float heightFromCursor = std::fabs(cursorY - anchorY);

    float width = 0.0f;
    float height = 0.0f;
    if ((movingLeft || movingRight) && (movingTop || movingBottom)) {
        width = widthFromCursor;
        height = width / aspect;
        if (height < heightFromCursor) {
            height = heightFromCursor;
            width = height * aspect;
        }
    } else if (movingLeft || movingRight) {
        width = widthFromCursor;
        height = width / aspect;
    } else {
        height = heightFromCursor;
        width = height * aspect;
    }

    float availableWidth = 0.0f;
    if (movingLeft) {
        availableWidth = anchorX;
    } else if (movingRight) {
        availableWidth = canvasWidth - anchorX;
    } else {
        availableWidth = 2.0f * std::min(anchorX, canvasWidth - anchorX);
    }
    float availableHeight = 0.0f;
    if (movingTop) {
        availableHeight = anchorY;
    } else if (movingBottom) {
        availableHeight = canvasHeight - anchorY;
    } else {
        availableHeight = 2.0f * std::min(anchorY, canvasHeight - anchorY);
    }
    if (width <= 0.0f || height <= 0.0f || availableWidth <= 0.0f ||
        availableHeight <= 0.0f) {
        return Sanitize(rect, canvasWidth, canvasHeight, minSize);
    }
    const float fit = std::min({1.0f, availableWidth / width, availableHeight / height});
    width *= fit;
    height *= fit;

    const float minimumWidth = std::max(minSize, minSize * aspect);
    if (width < minimumWidth) {
        width = minimumWidth;
        height = width / aspect;
    }
    if (width > availableWidth) {
        width = availableWidth;
        height = width / aspect;
    }
    if (height > availableHeight) {
        height = availableHeight;
        width = height * aspect;
    }

    if (movingLeft) {
        result.left = anchorX - width;
        result.right = anchorX;
    } else if (movingRight) {
        result.left = anchorX;
        result.right = anchorX + width;
    } else {
        result.left = anchorX - width * 0.5f;
        result.right = anchorX + width * 0.5f;
    }
    if (movingTop) {
        result.top = anchorY - height;
        result.bottom = anchorY;
    } else if (movingBottom) {
        result.top = anchorY;
        result.bottom = anchorY + height;
    } else {
        result.top = anchorY - height * 0.5f;
        result.bottom = anchorY + height * 0.5f;
    }
    return Sanitize(result, canvasWidth, canvasHeight, minSize);
}

CropHit HitTestCrop(const CropRect& rect, float x, float y, float tolerance) {
    const bool nearLeft = std::fabs(x - rect.left) <= tolerance;
    const bool nearRight = std::fabs(x - rect.right) <= tolerance;
    const bool nearTop = std::fabs(y - rect.top) <= tolerance;
    const bool nearBottom = std::fabs(y - rect.bottom) <= tolerance;
    const bool insideX = x >= rect.left - tolerance && x <= rect.right + tolerance;
    const bool insideY = y >= rect.top - tolerance && y <= rect.bottom + tolerance;
    if (!insideX || !insideY) {
        return CropHit::None;
    }
    if (nearLeft && nearTop) {
        return CropHit::TopLeft;
    }
    if (nearRight && nearTop) {
        return CropHit::TopRight;
    }
    if (nearRight && nearBottom) {
        return CropHit::BottomRight;
    }
    if (nearLeft && nearBottom) {
        return CropHit::BottomLeft;
    }
    if (nearTop) {
        return CropHit::Top;
    }
    if (nearBottom) {
        return CropHit::Bottom;
    }
    if (nearLeft) {
        return CropHit::Left;
    }
    if (nearRight) {
        return CropHit::Right;
    }
    if (x > rect.left && x < rect.right && y > rect.top && y < rect.bottom) {
        return CropHit::Move;
    }
    return CropHit::None;
}

bool CropIsFull(const CropRect& rect, float canvasWidth, float canvasHeight) {
    constexpr float kTolerance = 0.5f;
    return rect.left <= kTolerance && rect.top <= kTolerance &&
           rect.right >= canvasWidth - kTolerance && rect.bottom >= canvasHeight - kTolerance;
}

CropRect RotateCropClockwise(const CropRect& normalized) {
    const CropRect rotated = NormalizedRotateClockwise(normalized);
    return CropRect{std::clamp(rotated.left, 0.0f, 1.0f), std::clamp(rotated.top, 0.0f, 1.0f),
                    std::clamp(rotated.right, 0.0f, 1.0f),
                    std::clamp(rotated.bottom, 0.0f, 1.0f)};
}

CropRect RotateCropCounterClockwise(const CropRect& normalized) {
    const CropRect rotated{normalized.top, 1.0f - normalized.right, normalized.bottom,
                           1.0f - normalized.left};
    return CropRect{std::clamp(rotated.left, 0.0f, 1.0f), std::clamp(rotated.top, 0.0f, 1.0f),
                    std::clamp(rotated.right, 0.0f, 1.0f),
                    std::clamp(rotated.bottom, 0.0f, 1.0f)};
}

CropRect FlipCropHorizontal(const CropRect& normalized) {
    return CropRect{1.0f - normalized.right, normalized.top, 1.0f - normalized.left,
                    normalized.bottom};
}

CropRect FlipCropVertical(const CropRect& normalized) {
    return CropRect{normalized.left, 1.0f - normalized.bottom, normalized.right,
                    1.0f - normalized.top};
}

CropRect RotateCropRectClockwise(const CropRect& rect, float canvasHeight) {
    return CropRect{canvasHeight - rect.bottom, rect.left, canvasHeight - rect.top, rect.right};
}

CropRect RotateCropRectCounterClockwise(const CropRect& rect, float canvasWidth) {
    return CropRect{rect.top, canvasWidth - rect.right, rect.bottom, canvasWidth - rect.left};
}

CropRect FlipCropRectHorizontal(const CropRect& rect, float canvasWidth) {
    return CropRect{canvasWidth - rect.right, rect.top, canvasWidth - rect.left, rect.bottom};
}

CropRect FlipCropRectVertical(const CropRect& rect, float canvasHeight) {
    return CropRect{rect.left, canvasHeight - rect.bottom, rect.right, canvasHeight - rect.top};
}

}  // namespace mediapeek
