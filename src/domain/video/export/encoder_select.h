#pragma once

#include <string>

namespace mediapeek {

// 检测 Media Foundation H.264 编码器是否可用；结果在进程内缓存。
// 首次调用可能初始化 Media Foundation，应在工作线程执行。
bool HasH264MfEncoder(std::wstring& error);

// 按实际导出尺寸预检，依次尝试 High 与编码器默认档；不缓存结果。
bool HasH264MfEncoderForSize(int width, int height, std::wstring& error);

}  // namespace mediapeek
