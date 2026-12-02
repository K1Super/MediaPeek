#pragma once

#include <windows.h>

#include <string>

extern "C" {
#include <libavutil/error.h>
}

namespace mediapeek {

inline std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                           static_cast<int>(text.size()), nullptr, 0,
                                           nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

inline std::wstring AvErrorText(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return L"媒体处理失败";
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, buffer, -1, nullptr, 0);
    if (length <= 1) {
        return L"媒体处理失败";
    }
    std::wstring text(static_cast<size_t>(length - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, buffer, -1, text.data(), length);
    return text;
}

}  // namespace mediapeek
