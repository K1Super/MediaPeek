#include "domain/audio/tags/tag_util.h"

#include <algorithm>
#include <cwctype>
#include <utility>

#include "domain/audio/tags/asf_tags.h"
#include "domain/audio/tags/flac_tags.h"
#include "domain/audio/tags/m4a_tags.h"
#include "domain/audio/tags/mp3_tags.h"
#include "domain/audio/tags/ogg_tags.h"
#include "domain/audio/tags/tag_reader.h"
#include "domain/audio/tags/wav_tags.h"
#include "foundation/platform/path_utils.h"

namespace mediapeek::tags {

FileReader::~FileReader() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
    }
}

bool FileReader::Open(const std::wstring& path, std::wstring& error) {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    handle_ = CreateFileW(path.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                          nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        error = L"无法打开音频文件";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle_, &size) || size.QuadPart < 0) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
        error = L"无法读取音频文件大小";
        return false;
    }
    size_ = static_cast<uint64_t>(size.QuadPart);
    return true;
}

bool FileReader::ReadAt(uint64_t offset, void* data, size_t size) const {
    if (handle_ == INVALID_HANDLE_VALUE || data == nullptr) {
        return false;
    }
    if (offset > size_ || size > size_ - offset) {
        return false;
    }
    if (size == 0) {
        return true;
    }
    if (size > 0xFFFFFFFFull) {
        return false;
    }
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(handle_, position, nullptr, FILE_BEGIN)) {
        return false;
    }
    DWORD read = 0;
    if (!ReadFile(handle_, data, static_cast<DWORD>(size), &read, nullptr)) {
        return false;
    }
    return read == static_cast<DWORD>(size);
}

bool FileReader::ReadAt(uint64_t offset, std::vector<uint8_t>& out, size_t size) const {
    if (offset > size_ || size > size_ - offset) {
        return false;
    }
    out.resize(size);
    if (size == 0) {
        return true;
    }
    return ReadAt(offset, out.data(), size);
}

uint16_t ReadBe16(const uint8_t* data) {
    return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
}

uint32_t ReadBe24(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 16) | (static_cast<uint32_t>(data[1]) << 8) |
           data[2];
}

uint32_t ReadBe32(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) | data[3];
}

uint64_t ReadBe64(const uint8_t* data) {
    return (static_cast<uint64_t>(ReadBe32(data)) << 32) | ReadBe32(data + 4);
}

uint16_t ReadLe16(const uint8_t* data) {
    return static_cast<uint16_t>(static_cast<uint16_t>(data[0]) |
                                 (static_cast<uint16_t>(data[1]) << 8));
}

uint32_t ReadLe32(const uint8_t* data) {
    return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

uint64_t ReadLe64(const uint8_t* data) {
    return static_cast<uint64_t>(ReadLe32(data)) |
           (static_cast<uint64_t>(ReadLe32(data + 4)) << 32);
}

uint32_t ReadSyncSafe32(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0] & 0x7F) << 21) |
           (static_cast<uint32_t>(data[1] & 0x7F) << 14) |
           (static_cast<uint32_t>(data[2] & 0x7F) << 7) | (data[3] & 0x7F);
}

std::wstring DecodeLatin1(std::string_view bytes) {
    std::wstring text;
    text.reserve(bytes.size());
    for (const char value : bytes) {
        text.push_back(static_cast<wchar_t>(static_cast<unsigned char>(value)));
    }
    return text;
}

std::wstring DecodeUtf8(std::string_view bytes) {
    if (bytes.empty()) {
        return {};
    }
    const int size = static_cast<int>(bytes.size());
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), size, nullptr, 0);
    UINT flags = MB_ERR_INVALID_CHARS;
    if (length <= 0) {
        // 标签里出现非法 UTF-8 时按替换字符解码，避免整条标签丢失。
        flags = 0;
        length = MultiByteToWideChar(CP_UTF8, flags, bytes.data(), size, nullptr, 0);
    }
    if (length <= 0) {
        return {};
    }
    std::wstring text(static_cast<size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, flags, bytes.data(), size, text.data(), length) <= 0) {
        return {};
    }
    return text;
}

std::wstring DecodeUtf16(std::string_view bytes, bool bigEndian) {
    size_t offset = 0;
    if (bytes.size() >= 2) {
        const auto first = static_cast<unsigned char>(bytes[0]);
        const auto second = static_cast<unsigned char>(bytes[1]);
        if (first == 0xFF && second == 0xFE) {
            bigEndian = false;
            offset = 2;
        } else if (first == 0xFE && second == 0xFF) {
            bigEndian = true;
            offset = 2;
        }
    }
    const auto readUnit = [&](size_t index) -> uint16_t {
        const auto low = static_cast<unsigned char>(bytes[index]);
        const auto high = static_cast<unsigned char>(bytes[index + 1]);
        return bigEndian ? static_cast<uint16_t>((low << 8) | high)
                         : static_cast<uint16_t>((high << 8) | low);
    };
    std::wstring text;
    text.reserve((bytes.size() - offset) / 2);
    for (size_t index = offset; index + 1 < bytes.size(); index += 2) {
        uint16_t unit = readUnit(index);
        if (unit >= 0xD800 && unit <= 0xDBFF && index + 3 < bytes.size()) {
            const uint16_t low = readUnit(index + 2);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                const uint32_t code = 0x10000u +
                                      ((static_cast<uint32_t>(unit) - 0xD800u) << 10) +
                                      (static_cast<uint32_t>(low) - 0xDC00u);
                text.push_back(static_cast<wchar_t>(0xD800 + (code - 0x10000) / 0x400));
                text.push_back(static_cast<wchar_t>(0xDC00 + (code - 0x10000) % 0x400));
                index += 2;
                continue;
            }
        }
        text.push_back(static_cast<wchar_t>(unit));
    }
    return text;
}

std::wstring SanitizeText(std::wstring text) {
    std::wstring cleaned;
    cleaned.reserve(std::min(text.size(), kMaxTextFieldLength));
    bool previousSpace = true;
    for (const wchar_t value : text) {
        if (value == L'\t' || value == L'\r' || value == L'\n') {
            if (!previousSpace) {
                cleaned.push_back(L' ');
                previousSpace = true;
            }
            continue;
        }
        if (value < 0x20 || value == 0x7F) {
            continue;
        }
        if (value == L' ') {
            if (previousSpace) {
                continue;
            }
            previousSpace = true;
        } else {
            previousSpace = false;
        }
        cleaned.push_back(value);
        if (cleaned.size() >= kMaxTextFieldLength) {
            break;
        }
    }
    while (!cleaned.empty() && cleaned.back() == L' ') {
        cleaned.pop_back();
    }
    return cleaned;
}

std::wstring NormalizeYear(std::wstring text) {
    text = SanitizeText(std::move(text));
    for (size_t index = 0; index + 4 <= text.size(); ++index) {
        bool digits = true;
        for (size_t offset = 0; offset < 4; ++offset) {
            if (!std::iswdigit(text[index + offset])) {
                digits = false;
                break;
            }
        }
        if (digits) {
            return text.substr(index, 4);
        }
    }
    return {};
}

bool KeyEquals(std::string_view key, const char* ascii) {
    const size_t length = std::char_traits<char>::length(ascii);
    if (key.size() != length) {
        return false;
    }
    for (size_t index = 0; index < length; ++index) {
        const char left = key[index];
        const char right = ascii[index];
        const char lowerLeft =
            (left >= 'A' && left <= 'Z') ? static_cast<char>(left - 'A' + 'a') : left;
        const char lowerRight =
            (right >= 'A' && right <= 'Z') ? static_cast<char>(right - 'A' + 'a') : right;
        if (lowerLeft != lowerRight) {
            return false;
        }
    }
    return true;
}

bool ParseTrackNumber(std::string_view text, uint32_t& value) {
    uint32_t result = 0;
    size_t digits = 0;
    for (const char character : text) {
        if (character >= '0' && character <= '9') {
            result = result * 10 + static_cast<uint32_t>(character - '0');
            ++digits;
            if (digits >= 7) {
                break;
            }
        } else if (digits > 0) {
            break;
        }
    }
    if (digits == 0) {
        return false;
    }
    value = result;
    return true;
}

}  // namespace mediapeek::tags

namespace mediapeek {

TagReadResult ReadAudioTags(const std::wstring& path) {
    TagReadResult result;
    const std::wstring extension = GetExtension(path);
    const bool flac = extension == L".flac";
    const bool mp3 = extension == L".mp3";
    const bool m4a = extension == L".m4a";
    const bool ogg = extension == L".ogg" || extension == L".opus";
    const bool wav = extension == L".wav";
    const bool asf = extension == L".wma";
    if (!flac && !mp3 && !m4a && !ogg && !wav && !asf) {
        result.error = L"暂不支持的音频格式";
        return result;
    }
    tags::FileReader file;
    std::wstring error;
    if (!file.Open(path, error)) {
        result.error = std::move(error);
        return result;
    }
    if (flac) {
        return tags::ReadFlacTags(file);
    }
    if (mp3) {
        return tags::ReadMp3Tags(file);
    }
    if (m4a) {
        return tags::ReadM4aTags(file);
    }
    if (ogg) {
        return tags::ReadOggTags(file);
    }
    if (wav) {
        return tags::ReadWavTags(file);
    }
    return tags::ReadAsfTags(file);
}

}  // namespace mediapeek
