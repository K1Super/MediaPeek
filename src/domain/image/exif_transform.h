#pragma once

namespace mediapeek {

// EXIF orientation 1..8 对应的二面体变换。
// 语义与 EXIF/TIFF Orientation 完全一致。
enum class Dihedral : int {
    Identity = 1,
    FlipHorizontal = 2,
    Rotate180 = 3,
    FlipVertical = 4,
    Transpose = 5,
    Rotate90 = 6,
    Transverse = 7,
    Rotate270 = 8,
};

bool IsValidDihedral(int value);
Dihedral ToDihedral(int value);
bool SwapsAxes(Dihedral transform);
bool IsIdentity(Dihedral transform);

// 返回 user ∘ source：先应用 source 的显示方向，再应用用户变换。
// 结果仍是 1..8 之一，无法识别时返回 Identity。
Dihedral ComposeDihedral(Dihedral user, Dihedral source);

}  // namespace mediapeek
