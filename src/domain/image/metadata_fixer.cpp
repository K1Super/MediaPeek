#include "domain/image/metadata_fixer.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "domain/image/jpeg_lossless.h"

namespace mediapeek {
namespace {

constexpr uint16_t kTagOrientation = 0x0112;
constexpr uint16_t kTagExifIfd = 0x8769;
constexpr uint16_t kTagPixelXDimension = 0xA002;
constexpr uint16_t kTagPixelYDimension = 0xA003;

uint16_t Read16(const uint8_t* data, bool little) {
    if (little) {
        return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
    }
    return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
}

uint32_t Read32(const uint8_t* data, bool little) {
    if (little) {
        return static_cast<uint32_t>(data[0]) |
               (static_cast<uint32_t>(data[1]) << 8) |
               (static_cast<uint32_t>(data[2]) << 16) |
               (static_cast<uint32_t>(data[3]) << 24);
    }
    return (static_cast<uint32_t>(data[0]) << 24) |
           (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) |
           static_cast<uint32_t>(data[3]);
}

void Write16(uint8_t* data, uint16_t value, bool little) {
    if (little) {
        data[0] = static_cast<uint8_t>(value & 0xFF);
        data[1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    } else {
        data[0] = static_cast<uint8_t>((value >> 8) & 0xFF);
        data[1] = static_cast<uint8_t>(value & 0xFF);
    }
}

void Write32(uint8_t* data, uint32_t value, bool little) {
    if (little) {
        data[0] = static_cast<uint8_t>(value & 0xFF);
        data[1] = static_cast<uint8_t>((value >> 8) & 0xFF);
        data[2] = static_cast<uint8_t>((value >> 16) & 0xFF);
        data[3] = static_cast<uint8_t>((value >> 24) & 0xFF);
    } else {
        data[0] = static_cast<uint8_t>((value >> 24) & 0xFF);
        data[1] = static_cast<uint8_t>((value >> 16) & 0xFF);
        data[2] = static_cast<uint8_t>((value >> 8) & 0xFF);
        data[3] = static_cast<uint8_t>(value & 0xFF);
    }
}

// 遍历单个 IFD 并返回其 Exif 子 IFD 偏移；越界返回 false，不写入任何越界位置。
bool PatchIfd(uint8_t* tiff, size_t tiffSize, uint32_t offset, bool little,
              bool patchOrientation, uint32_t width, uint32_t height, bool& changed,
              uint32_t& exifSubIfd) {
    if (static_cast<uint64_t>(offset) + 2 > tiffSize) {
        return false;
    }
    const uint16_t entries = Read16(tiff + offset, little);
    const uint64_t entryStart = static_cast<uint64_t>(offset) + 2;
    if (entryStart + static_cast<uint64_t>(entries) * 12 + 4 >
        static_cast<uint64_t>(tiffSize)) {
        return false;
    }
    for (uint16_t index = 0; index < entries; ++index) {
        uint8_t* entry = tiff + entryStart + static_cast<size_t>(index) * 12;
        const uint16_t tag = Read16(entry, little);
        const uint16_t type = Read16(entry + 2, little);
        const uint32_t count = Read32(entry + 4, little);
        if (count != 1) {
            continue;
        }
        uint8_t* value = entry + 8;
        if (patchOrientation && tag == kTagOrientation && type == 3) {
            Write16(value, 1, little);
            changed = true;
        } else if (tag == kTagPixelXDimension || tag == kTagPixelYDimension) {
            const uint32_t target = tag == kTagPixelXDimension ? width : height;
            if (type == 3 && target <= 0xFFFF) {
                Write16(value, static_cast<uint16_t>(target), little);
                changed = true;
            } else if (type == 4) {
                Write32(value, target, little);
                changed = true;
            }
        } else if (tag == kTagExifIfd && type == 4) {
            exifSubIfd = Read32(value, little);
        }
    }
    return true;
}

bool PatchExifPayload(std::vector<uint8_t>& payload, uint32_t width, uint32_t height) {
    if (payload.size() < 6 + 8 || std::memcmp(payload.data(), "Exif\0\0", 6) != 0) {
        return false;
    }
    uint8_t* tiff = payload.data() + 6;
    const size_t tiffSize = payload.size() - 6;
    const bool little = tiff[0] == 'I' && tiff[1] == 'I';
    const bool big = tiff[0] == 'M' && tiff[1] == 'M';
    if (!little && !big) {
        return false;
    }
    if (Read16(tiff + 2, little) != 42) {
        return false;
    }
    const uint32_t ifd0 = Read32(tiff + 4, little);
    bool changed = false;
    uint32_t exifSubIfd = 0;
    if (!PatchIfd(tiff, tiffSize, ifd0, little, true, width, height, changed, exifSubIfd)) {
        return false;
    }
    // 标准 EXIF 的 PixelX/YDimension 位于 Exif 子 IFD（0x8769 指向）；子 IFD 畸形时保留其余修补。
    if (exifSubIfd != 0 && exifSubIfd != ifd0) {
        uint32_t ignored = 0;
        PatchIfd(tiff, tiffSize, exifSubIfd, little, false, width, height, changed, ignored);
    }
    const uint16_t entries = Read16(tiff + ifd0, little);
    uint8_t* nextIfd = tiff + static_cast<size_t>(ifd0) + 2 + static_cast<size_t>(entries) * 12;
    if (Read32(nextIfd, little) != 0) {
        Write32(nextIfd, 0, little);
        changed = true;
    }
    return changed;
}

bool SetXmlValue(std::string& xml, const std::string& name, const std::string& value) {
    bool changed = false;
    size_t position = 0;
    while ((position = xml.find(name, position)) != std::string::npos) {
        size_t cursor = position + name.size();
        while (cursor < xml.size() && std::isspace(static_cast<unsigned char>(xml[cursor]))) {
            ++cursor;
        }
        if (cursor >= xml.size()) {
            break;
        }
        if (xml[cursor] == '=') {
            ++cursor;
            while (cursor < xml.size() &&
                   std::isspace(static_cast<unsigned char>(xml[cursor]))) {
                ++cursor;
            }
            if (cursor < xml.size() && (xml[cursor] == '"' || xml[cursor] == '\'')) {
                const char quote = xml[cursor];
                const size_t valueStart = cursor + 1;
                const size_t valueEnd = xml.find(quote, valueStart);
                if (valueEnd != std::string::npos) {
                    if (xml.compare(valueStart, valueEnd - valueStart, value) != 0) {
                        xml.replace(valueStart, valueEnd - valueStart, value);
                        changed = true;
                    }
                    position = valueStart + value.size();
                    continue;
                }
            }
        } else if (xml[cursor] == '>') {
            const std::string closing = "</" + name + ">";
            const size_t valueStart = cursor + 1;
            const size_t valueEnd = xml.find(closing, valueStart);
            if (valueEnd != std::string::npos) {
                if (xml.compare(valueStart, valueEnd - valueStart, value) != 0) {
                    xml.replace(valueStart, valueEnd - valueStart, value);
                    changed = true;
                }
                position = valueStart + value.size();
                continue;
            }
        }
        position = cursor;
    }
    return changed;
}

bool PatchXmpPayload(std::vector<uint8_t>& payload, uint32_t width, uint32_t height) {
    constexpr char kPrefix[] = "http://ns.adobe.com/xap/1.0/";
    const size_t prefixLength = sizeof(kPrefix);  // 含结尾 '\0'
    if (payload.size() <= prefixLength ||
        std::memcmp(payload.data(), kPrefix, prefixLength) != 0) {
        return false;
    }
    std::string xml(reinterpret_cast<const char*>(payload.data() + prefixLength),
                    payload.size() - prefixLength);
    bool changed = false;
    changed |= SetXmlValue(xml, "tiff:Orientation", "1");
    changed |= SetXmlValue(xml, "exif:PixelXDimension", std::to_string(width));
    changed |= SetXmlValue(xml, "exif:PixelYDimension", std::to_string(height));
    if (!changed) {
        return false;
    }
    payload.resize(prefixLength + xml.size());
    std::memcpy(payload.data(), kPrefix, prefixLength);
    std::memcpy(payload.data() + prefixLength, xml.data(), xml.size());
    return true;
}

void AppendSegment(std::vector<uint8_t>& output, uint8_t marker,
                   const std::vector<uint8_t>& payload) {
    output.push_back(0xFF);
    output.push_back(marker);
    const uint16_t length = static_cast<uint16_t>(payload.size() + 2);
    output.push_back(static_cast<uint8_t>(length >> 8));
    output.push_back(static_cast<uint8_t>(length & 0xFF));
    output.insert(output.end(), payload.begin(), payload.end());
}

}  // namespace

bool FixJpegMetadataBytes(const std::vector<uint8_t>& input, uint32_t width, uint32_t height,
                          std::vector<uint8_t>& output, std::wstring& error) {
    output.clear();
    if (input.size() < 4 || input[0] != 0xFF || input[1] != 0xD8) {
        error = L"不是有效的 JPEG 数据";
        return false;
    }
    output.reserve(input.size() + 256);
    output.push_back(0xFF);
    output.push_back(0xD8);

    size_t position = 2;
    while (position + 1 < input.size()) {
        if (input[position] != 0xFF) {
            error = L"JPEG 段结构无效";
            return false;
        }
        while (position < input.size() && input[position] == 0xFF) {
            ++position;
        }
        if (position >= input.size()) {
            break;
        }
        const uint8_t marker = input[position++];
        if (marker == 0xD9) {
            output.push_back(0xFF);
            output.push_back(marker);
            return true;
        }
        if (marker == 0xDA) {
            output.push_back(0xFF);
            output.push_back(marker);
            output.insert(output.end(), input.begin() + static_cast<ptrdiff_t>(position),
                          input.end());
            return true;
        }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            output.push_back(0xFF);
            output.push_back(marker);
            continue;
        }
        if (position + 2 > input.size()) {
            error = L"JPEG 段长度无效";
            return false;
        }
        const uint16_t length = static_cast<uint16_t>(
            (static_cast<uint16_t>(input[position]) << 8) | input[position + 1]);
        if (length < 2 || position + length > input.size()) {
            error = L"JPEG 段长度越界";
            return false;
        }
        std::vector<uint8_t> payload(input.begin() + static_cast<ptrdiff_t>(position + 2),
                                     input.begin() + static_cast<ptrdiff_t>(position + length));
        if (marker == 0xE1 && payload.size() >= 6 &&
            std::memcmp(payload.data(), "Exif\0\0", 6) == 0) {
            PatchExifPayload(payload, width, height);
        } else if (marker == 0xE1 && payload.size() >= 29 &&
                   std::memcmp(payload.data(), "http://ns.adobe.com/xap/1.0/", 29) == 0) {
            PatchXmpPayload(payload, width, height);
        }
        if (payload.size() + 2 > 0xFFFF) {
            error = L"元数据段过大，无法写入";
            return false;
        }
        AppendSegment(output, marker, payload);
        position += length;
    }
    error = L"JPEG 数据不完整";
    return false;
}

bool FixJpegMetadataFile(const std::wstring& path, uint32_t width, uint32_t height,
                         std::wstring& error) {
    std::vector<uint8_t> input;
    if (!ReadWholeFile(path, input, error)) {
        return false;
    }
    std::vector<uint8_t> output;
    if (!FixJpegMetadataBytes(input, width, height, output, error)) {
        return false;
    }
    return WriteWholeFile(path, output.data(), output.size(), error);
}

}  // namespace mediapeek
