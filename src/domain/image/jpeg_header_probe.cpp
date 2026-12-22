#include "domain/image/jpeg_header_probe.h"

#include <windows.h>

#include <cstring>
#include <vector>

#include "foundation/platform/win32_error.h"

namespace mediapeek {
namespace {

constexpr size_t kProbeBytes = 256 * 1024;

bool IsStartOfFrame(uint8_t marker, bool& progressive, bool& arithmetic) {
    progressive = false;
    arithmetic = false;
    switch (marker) {
        case 0xC0:
        case 0xC1:
        case 0xC3:
            return true;
        case 0xC2:
            progressive = true;
            return true;
        case 0xC5:
        case 0xC6:
        case 0xC7:
            progressive = marker == 0xC6;
            return true;
        case 0xC9:
        case 0xCA:
        case 0xCB:
            arithmetic = true;
            progressive = marker == 0xCA;
            return true;
        case 0xCD:
        case 0xCE:
        case 0xCF:
            arithmetic = true;
            progressive = marker == 0xCE;
            return true;
        default:
            return false;
    }
}

}  // namespace

bool ProbeJpegHeader(const uint8_t* data, size_t size, JpegHeaderInfo& info) {
    info = JpegHeaderInfo{};
    if (data == nullptr || size < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        return false;
    }
    info.isJpeg = true;

    size_t position = 2;
    while (position + 1 < size) {
        if (data[position] != 0xFF) {
            ++position;
            continue;
        }
        while (position < size && data[position] == 0xFF) {
            ++position;
        }
        if (position >= size) {
            break;
        }
        const uint8_t marker = data[position++];
        if (marker == 0xD8 || marker == 0xD9 || marker == 0x01 ||
            (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (marker == 0xDA) {
            break;
        }
        if (position + 2 > size) {
            break;
        }
        const uint16_t length =
            static_cast<uint16_t>((static_cast<uint16_t>(data[position]) << 8) |
                                  static_cast<uint16_t>(data[position + 1]));
        if (length < 2 || position + length > size) {
            break;
        }
        const uint8_t* segment = data + position + 2;
        const size_t segmentLength = static_cast<size_t>(length) - 2;

        bool progressive = false;
        bool arithmetic = false;
        if (IsStartOfFrame(marker, progressive, arithmetic) && segmentLength >= 6) {
            info.precision = segment[0];
            info.height = static_cast<uint16_t>(
                (static_cast<uint16_t>(segment[1]) << 8) | static_cast<uint16_t>(segment[2]));
            info.width = static_cast<uint16_t>(
                (static_cast<uint16_t>(segment[3]) << 8) | static_cast<uint16_t>(segment[4]));
            info.componentCount = segment[5];
            info.progressive = progressive;
            info.arithmetic = arithmetic;
        } else if (marker == 0xE2 && segmentLength >= 4 &&
                   std::memcmp(segment, "MPF\0", 4) == 0) {
            info.hasMpf = true;
        }
        position += length;
    }
    return info.width > 0 && info.height > 0 && info.componentCount > 0;
}

bool ProbeJpegHeaderFile(const std::wstring& path, JpegHeaderInfo& info, std::wstring& error) {
    info = JpegHeaderInfo{};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法读取图像头部（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    std::vector<uint8_t> buffer(kProbeBytes);
    DWORD read = 0;
    const BOOL ok = ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok) {
        error = L"读取图像头部失败（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    if (!ProbeJpegHeader(buffer.data(), read, info)) {
        error = L"不是有效的 JPEG 文件";
        return false;
    }
    return true;
}

}  // namespace mediapeek
