#pragma once

#include <windows.h>

#include <cstdio>
#include <string>

namespace mediapeek {

inline std::wstring FormatHresult(HRESULT hr) {
    wchar_t buffer[16]{};
    swprintf_s(buffer, L"0x%08X", static_cast<unsigned int>(hr));
    return buffer;
}

inline std::wstring FormatWin32Error(DWORD error) {
    wchar_t* message = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&message), 0, nullptr);
    std::wstring result = L"错误 " + std::to_wstring(error);
    if (length != 0 && message != nullptr) {
        result += L"：";
        result.append(message, length);
        while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n')) {
            result.pop_back();
        }
    }
    if (message != nullptr) {
        LocalFree(message);
    }
    return result;
}

}  // namespace mediapeek
