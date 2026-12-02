#pragma once

#include <cstddef>
#include <cstdint>

namespace mediapeek {
namespace edit_icons {

// 设计稿图标路径：坐标为 800 单位矢量稿，y 轴已翻转为屏幕方向。
enum class IconPathOp : std::uint8_t { Move, Line, Curve, Close };

// Line/Move 使用 x、y；Curve 的 x、y 为终点，c1、c2 为两段控制点。
struct IconPathCommand {
    IconPathOp op;
    float x;
    float y;
    float c1x;
    float c1y;
    float c2x;
    float c2y;
};

struct IconPathData {
    const IconPathCommand* commands;
    std::size_t count;
    float width;
    float height;
};

extern const IconPathData kResetIcon;
extern const IconPathData kSaveIcon;
extern const IconPathData kSaveAsIcon;
extern const IconPathData kDeleteIcon;
extern const IconPathData kRotateCcwIcon;
extern const IconPathData kRotateCwIcon;
extern const IconPathData kRotateFreeIcon;
extern const IconPathData kFlipHorizontalIcon;
extern const IconPathData kFlipVerticalIcon;
extern const IconPathData kVolumeOnIcon;
extern const IconPathData kVolumeOffIcon;

}  // namespace edit_icons
}  // namespace mediapeek
