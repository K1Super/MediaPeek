#include "domain/image/exif_transform.h"

namespace mediapeek {
namespace {

struct Matrix {
    int m[3][3];
};

// 归一化坐标 (u,v) 位于 [0,1]。矩阵按列向量约定：p' = M * p。
constexpr Matrix kMatrices[] = {
    {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}},   // 1 identity
    {{{-1, 0, 1}, {0, 1, 0}, {0, 0, 1}}},  // 2 flip horizontal
    {{{-1, 0, 1}, {0, -1, 1}, {0, 0, 1}}}, // 3 rotate 180
    {{{1, 0, 0}, {0, -1, 1}, {0, 0, 1}}},  // 4 flip vertical
    {{{0, 1, 0}, {1, 0, 0}, {0, 0, 1}}},   // 5 transpose
    {{{0, -1, 1}, {1, 0, 0}, {0, 0, 1}}},  // 6 rotate 90 clockwise
    {{{0, -1, 1}, {-1, 0, 1}, {0, 0, 1}}}, // 7 transverse
    {{{0, 1, 0}, {-1, 0, 1}, {0, 0, 1}}},  // 8 rotate 270 clockwise
};

Matrix Multiply(const Matrix& left, const Matrix& right) {
    Matrix result{};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            int value = 0;
            for (int index = 0; index < 3; ++index) {
                value += left.m[row][index] * right.m[index][column];
            }
            result.m[row][column] = value;
        }
    }
    return result;
}

bool Equal(const Matrix& left, const Matrix& right) {
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            if (left.m[row][column] != right.m[row][column]) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

bool IsValidDihedral(int value) { return value >= 1 && value <= 8; }

Dihedral ToDihedral(int value) {
    if (!IsValidDihedral(value)) {
        return Dihedral::Identity;
    }
    return static_cast<Dihedral>(value);
}

bool SwapsAxes(Dihedral transform) {
    const int value = static_cast<int>(transform);
    return value >= 5 && value <= 8;
}

bool IsIdentity(Dihedral transform) { return transform == Dihedral::Identity; }

Dihedral ComposeDihedral(Dihedral user, Dihedral source) {
    const Matrix result =
        Multiply(kMatrices[static_cast<int>(user) - 1], kMatrices[static_cast<int>(source) - 1]);
    for (int index = 0; index < 8; ++index) {
        if (Equal(result, kMatrices[index])) {
            return static_cast<Dihedral>(index + 1);
        }
    }
    return Dihedral::Identity;
}

}  // namespace mediapeek
