#pragma once

#include <string>

namespace mediapeek {

std::wstring BuildWindowTitle(const std::wstring& currentPath);
// 音频模式标题：曲名 · 艺人；缺失项自动省略。
std::wstring BuildTrackWindowTitle(const std::wstring& title, const std::wstring& artist);

}  // namespace mediapeek
