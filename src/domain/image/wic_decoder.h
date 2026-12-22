#pragma once

#include <string>

#include "domain/image/image_data.h"

namespace mediapeek {

// WIC 解码入口。调用线程必须先初始化 COM（MTA 即可）。
// 返回 false 时 error 包含可展示的中文错误信息，且 out 内容不保证有效。
bool DecodeImageWithWic(const std::wstring& path, ImageData& out, std::wstring& error);

}  // namespace mediapeek
