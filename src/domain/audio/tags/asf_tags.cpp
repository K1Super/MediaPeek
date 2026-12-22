#include "domain/audio/tags/asf_tags.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace mediapeek::tags {
namespace {

constexpr size_t kMaxAsfObjects = 256;

constexpr uint8_t kHeaderGuid[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11,
                                     0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
constexpr uint8_t kFilePropertiesGuid[16] = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9,
                                             0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0,
                                             0x0C, 0x20, 0x53, 0x65};
constexpr uint8_t kContentDescriptionGuid[16] = {0x33, 0x26, 0xB2, 0x75, 0x8E, 0x66,
                                                 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA,
                                                 0x00, 0x62, 0xCE, 0x6C};
constexpr uint8_t kExtendedContentDescriptionGuid[16] = {
    0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11,
    0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50};

template <size_t N>
bool GuidEquals(const uint8_t* data, const uint8_t (&guid)[N]) {
    static_assert(N == 16, "GUID must be 16 bytes");
    return std::memcmp(data, guid, 16) == 0;
}

std::wstring DecodeUtf16Le(const uint8_t* data, size_t size) {
    return SanitizeText(
        DecodeUtf16(std::string_view(reinterpret_cast<const char*>(data), size), false));
}

bool WideEqualsIgnoreCase(const std::wstring& left, const wchar_t* right) {
    size_t length = 0;
    while (right[length] != L'\0') {
        ++length;
    }
    if (left.size() != length) {
        return false;
    }
    for (size_t index = 0; index < length; ++index) {
        wchar_t a = left[index];
        wchar_t b = right[index];
        if (a >= L'A' && a <= L'Z') {
            a = static_cast<wchar_t>(a - L'A' + L'a');
        }
        if (b >= L'A' && b <= L'Z') {
            b = static_cast<wchar_t>(b - L'A' + L'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

uint32_t ParseWideTrackNumber(const std::wstring& text) {
    uint32_t result = 0;
    size_t digits = 0;
    for (const wchar_t value : text) {
        if (value >= L'0' && value <= L'9') {
            result = result * 10 + static_cast<uint32_t>(value - L'0');
            ++digits;
            if (digits >= 7) {
                break;
            }
        } else if (digits > 0) {
            break;
        }
    }
    return digits == 0 ? 0 : result;
}

void ParseFileProperties(const uint8_t* body, size_t size, TagReadResult& result) {
    if (size < 80) {
        return;
    }
    const uint64_t playDuration = ReadLe64(body + 40);
    const uint64_t preroll = ReadLe64(body + 56);
    const uint32_t maxBitrate = ReadLe32(body + 76);
    if (maxBitrate > 0) {
        result.codec.bitrateKbps = maxBitrate / 1000;
    }
    if (playDuration > 0) {
        double duration =
            static_cast<double>(playDuration) / 10000000.0 -
            static_cast<double>(preroll) / 1000.0;
        if (duration < 0.0) {
            duration = 0.0;
        }
        result.durationSeconds = duration;
    }
}

void ParseContentDescription(const uint8_t* body, size_t size, AudioTags& tags) {
    if (size < 10) {
        return;
    }
    uint16_t lengths[5]{};
    for (size_t index = 0; index < 5; ++index) {
        lengths[index] = ReadLe16(body + index * 2);
    }
    size_t position = 10;
    for (size_t index = 0; index < 5; ++index) {
        const size_t length = lengths[index];
        if (length > size - position) {
            return;
        }
        if (index == 0 || index == 1) {
            const std::wstring text = DecodeUtf16Le(body + position, length);
            if (index == 0) {
                if (tags.title.empty()) {
                    tags.title = text;
                }
            } else if (tags.artist.empty()) {
                tags.artist = text;
            }
        }
        position += length;
    }
}

bool ReadUtf16Terminator(const uint8_t* data, size_t size, size_t& position) {
    while (position + 1 < size) {
        if (data[position] == 0 && data[position + 1] == 0) {
            position += 2;
            return true;
        }
        position += 2;
    }
    return false;
}

bool ParseWmPicture(const uint8_t* data, size_t size, std::vector<uint8_t>& coverBytes,
                    bool& coverIsFront) {
    if (size < 5) {
        return false;
    }
    const uint8_t pictureType = data[0];
    const uint32_t dataLength = ReadLe32(data + 1);
    size_t position = 5;
    if (!ReadUtf16Terminator(data, size, position)) {
        return false;
    }
    if (!ReadUtf16Terminator(data, size, position)) {
        return false;
    }
    if (dataLength == 0 || dataLength > kMaxCoverBytes || dataLength > size - position) {
        return false;
    }
    if (coverIsFront && pictureType != 3) {
        return true;
    }
    if (!coverBytes.empty() && pictureType != 3) {
        return true;
    }
    coverBytes.assign(data + position, data + position + dataLength);
    coverIsFront = pictureType == 3;
    return true;
}

void ParseExtendedContentDescription(const uint8_t* body, size_t size,
                                     TagReadResult& result) {
    if (size < 2) {
        return;
    }
    const uint16_t count = ReadLe16(body);
    size_t position = 2;
    const size_t limit = std::min<size_t>(count, kMaxTagItems);
    bool coverIsFront = false;
    for (size_t index = 0; index < limit; ++index) {
        if (size - position < 2) {
            return;
        }
        const uint16_t nameLength = ReadLe16(body + position);
        position += 2;
        if (nameLength > size - position) {
            return;
        }
        const std::wstring name = DecodeUtf16Le(body + position, nameLength);
        position += nameLength;
        if (size - position < 2) {
            return;
        }
        const uint16_t valueType = ReadLe16(body + position);
        position += 2;
        if (size - position < 2) {
            return;
        }
        const uint16_t valueLength = ReadLe16(body + position);
        position += 2;
        if (valueLength > size - position) {
            return;
        }
        const uint8_t* value = body + position;
        const size_t valueSize = valueLength;
        position += valueLength;

        if (WideEqualsIgnoreCase(name, L"WM/AlbumTitle")) {
            if (result.tags.album.empty()) {
                result.tags.album = DecodeUtf16Le(value, valueSize);
            }
        } else if (WideEqualsIgnoreCase(name, L"WM/AlbumArtist")) {
            if (result.tags.albumArtist.empty()) {
                result.tags.albumArtist = DecodeUtf16Le(value, valueSize);
            }
        } else if (WideEqualsIgnoreCase(name, L"WM/Year")) {
            if (result.tags.year.empty()) {
                result.tags.year = NormalizeYear(DecodeUtf16Le(value, valueSize));
            }
        } else if (WideEqualsIgnoreCase(name, L"WM/Genre")) {
            if (result.tags.genre.empty()) {
                result.tags.genre = DecodeUtf16Le(value, valueSize);
            }
        } else if (WideEqualsIgnoreCase(name, L"WM/TrackNumber")) {
            if (result.tags.trackNumber == 0) {
                uint32_t track = 0;
                if (valueType == 3 && valueSize >= 4) {
                    track = ReadLe32(value);
                } else {
                    track = ParseWideTrackNumber(DecodeUtf16Le(value, valueSize));
                }
                if (track > 0) {
                    result.tags.trackNumber = track;
                }
            }
        } else if (WideEqualsIgnoreCase(name, L"WM/Picture")) {
            ParseWmPicture(value, valueSize, result.coverBytes, coverIsFront);
        }
    }
}

}  // namespace

TagReadResult ReadAsfTags(FileReader& file) {
    TagReadResult result;
    if (file.size() < 30) {
        result.error = L"文件过短";
        return result;
    }
    uint8_t header[30]{};
    if (!file.ReadAt(0, header, sizeof(header)) || !GuidEquals(header, kHeaderGuid)) {
        result.error = L"不是 ASF 文件";
        return result;
    }
    const uint64_t headerSize = ReadLe64(header + 16);
    const uint32_t objectCount = ReadLe32(header + 24);
    if (headerSize < 30 || headerSize > file.size() || headerSize > kMaxTagHeaderBytes) {
        result.error = L"ASF 头尺寸非法";
        return result;
    }
    if (objectCount > kMaxAsfObjects) {
        result.error = L"ASF 对象数非法";
        return result;
    }
    std::vector<uint8_t> buffer;
    if (!file.ReadAt(0, buffer, static_cast<size_t>(headerSize)) ||
        buffer.size() < 30) {
        result.error = L"ASF 头读取失败";
        return result;
    }
    size_t position = 30;
    uint32_t processed = 0;
    while (processed < objectCount) {
        if (headerSize - position < 24) {
            result.error = L"ASF 对象截断";
            result.ok = false;
            return result;
        }
        const uint8_t* guid = buffer.data() + position;
        const uint64_t size = ReadLe64(buffer.data() + position + 16);
        if (size < 24 || size > headerSize - position) {
            result.error = L"ASF 对象尺寸非法";
            result.ok = false;
            return result;
        }
        const uint8_t* body = buffer.data() + position + 24;
        const size_t bodySize = static_cast<size_t>(size - 24);
        if (GuidEquals(guid, kFilePropertiesGuid)) {
            ParseFileProperties(body, bodySize, result);
        } else if (GuidEquals(guid, kContentDescriptionGuid)) {
            ParseContentDescription(body, bodySize, result.tags);
        } else if (GuidEquals(guid, kExtendedContentDescriptionGuid)) {
            ParseExtendedContentDescription(body, bodySize, result);
        }
        position += static_cast<size_t>(size);
        ++processed;
    }
    result.ok = true;
    return result;
}

}  // namespace mediapeek::tags
