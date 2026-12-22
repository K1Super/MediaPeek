#include "domain/audio/tags/mp3_tags.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace mediapeek::tags {
namespace {

constexpr size_t kMaxMpegScanBytes = 64 * 1024;

struct MpegFrameInfo {
    uint32_t bitrateKbps = 0;
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint32_t frameLength = 0;
    uint32_t samplesPerFrame = 0;
    bool mpeg1 = true;
    bool mono = false;
};

uint32_t BitrateFor(bool mpeg1, int layer, uint8_t index) {
    static constexpr uint16_t kMpeg1Layer1[16] = {0,   32,  64,  96,  128, 160, 192, 224,
                                                  256, 288, 320, 352, 384, 416, 448, 0};
    static constexpr uint16_t kMpeg1Layer2[16] = {0,  32,  48,  56,  64,  80,  96,  112,
                                                  128, 160, 192, 224, 256, 320, 384, 0};
    static constexpr uint16_t kMpeg1Layer3[16] = {0,  32,  40,  48,  56,  64,  80,  96,
                                                  112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr uint16_t kMpeg2Layer1[16] = {0,  32,  48,  56,  64,  80,  96,  112,
                                                  128, 144, 160, 176, 192, 224, 256, 0};
    static constexpr uint16_t kMpeg2Layer23[16] = {0,  8,  16,  24,  32,  40,  48,  56,
                                                   64, 80, 96, 112, 128, 144, 160, 0};
    if (index == 0 || index == 15) {
        return 0;
    }
    if (mpeg1) {
        if (layer == 1) {
            return kMpeg1Layer1[index];
        }
        if (layer == 2) {
            return kMpeg1Layer2[index];
        }
        return kMpeg1Layer3[index];
    }
    if (layer == 1) {
        return kMpeg2Layer1[index];
    }
    return kMpeg2Layer23[index];
}

bool ParseMpegHeader(const uint8_t* data, size_t size, MpegFrameInfo& info) {
    if (size < 4 || data[0] != 0xFF || (data[1] & 0xE0) != 0xE0) {
        return false;
    }
    const uint8_t versionBits = static_cast<uint8_t>((data[1] >> 3) & 0x3);
    const uint8_t layerBits = static_cast<uint8_t>((data[1] >> 1) & 0x3);
    if (versionBits == 1 || layerBits == 0) {
        return false;
    }
    const bool mpeg1 = versionBits == 3;
    const int layer = layerBits == 3 ? 1 : (layerBits == 2 ? 2 : 3);
    const uint8_t bitrateIndex = static_cast<uint8_t>(data[2] >> 4);
    const uint8_t sampleIndex = static_cast<uint8_t>((data[2] >> 2) & 0x3);
    const bool padding = (data[2] & 0x2) != 0;
    if (sampleIndex == 3) {
        return false;
    }
    static constexpr uint32_t kMpeg1Rates[3] = {44100, 48000, 32000};
    static constexpr uint32_t kMpeg2Rates[3] = {22050, 24000, 16000};
    static constexpr uint32_t kMpeg25Rates[3] = {11025, 12000, 8000};
    uint32_t sampleRate = 0;
    if (versionBits == 3) {
        sampleRate = kMpeg1Rates[sampleIndex];
    } else if (versionBits == 2) {
        sampleRate = kMpeg2Rates[sampleIndex];
    } else {
        sampleRate = kMpeg25Rates[sampleIndex];
    }
    const uint32_t bitrate = BitrateFor(mpeg1, layer, bitrateIndex);
    if (bitrate == 0 || sampleRate == 0) {
        return false;
    }
    uint32_t samplesPerFrame = 1152;
    if (layer == 1) {
        samplesPerFrame = 384;
    } else if (layer == 3 && !mpeg1) {
        samplesPerFrame = 576;
    }
    uint32_t frameLength = 0;
    if (layer == 1) {
        frameLength = ((12 * bitrate * 1000) / sampleRate + (padding ? 1u : 0u)) * 4;
    } else if (layer == 3 && !mpeg1) {
        frameLength = (72 * bitrate * 1000) / sampleRate + (padding ? 1u : 0u);
    } else {
        frameLength = (144 * bitrate * 1000) / sampleRate + (padding ? 1u : 0u);
    }
    if (frameLength < 4) {
        return false;
    }
    const uint8_t channelMode = static_cast<uint8_t>(data[3] >> 6);
    info.bitrateKbps = bitrate;
    info.sampleRate = sampleRate;
    info.channels = channelMode == 3 ? 1 : 2;
    info.frameLength = frameLength;
    info.samplesPerFrame = samplesPerFrame;
    info.mpeg1 = mpeg1;
    info.mono = channelMode == 3;
    return true;
}

size_t FindTerminator(const uint8_t* data, size_t size, uint8_t encoding) {
    if (encoding == 1 || encoding == 2) {
        for (size_t index = 0; index + 1 < size; index += 2) {
            if (data[index] == 0 && data[index + 1] == 0) {
                return index;
            }
        }
        return std::string_view::npos;
    }
    for (size_t index = 0; index < size; ++index) {
        if (data[index] == 0) {
            return index;
        }
    }
    return std::string_view::npos;
}

std::wstring DecodeId3String(const uint8_t* data, size_t size, uint8_t encoding) {
    switch (encoding) {
        case 0:
            return DecodeLatin1(std::string_view(reinterpret_cast<const char*>(data), size));
        case 1:
            return DecodeUtf16(std::string_view(reinterpret_cast<const char*>(data), size), false);
        case 2:
            return DecodeUtf16(std::string_view(reinterpret_cast<const char*>(data), size), true);
        case 3:
            return DecodeUtf8(std::string_view(reinterpret_cast<const char*>(data), size));
        default:
            return DecodeLatin1(std::string_view(reinterpret_cast<const char*>(data), size));
    }
}

std::vector<uint8_t> DeUnsynchronise(const uint8_t* data, size_t size) {
    std::vector<uint8_t> out;
    out.reserve(size);
    for (size_t index = 0; index < size; ++index) {
        out.push_back(data[index]);
        if (data[index] == 0xFF && index + 1 < size && data[index + 1] == 0x00) {
            ++index;
        }
    }
    return out;
}

std::vector<std::wstring> ReadTextValues(const uint8_t* data, size_t size) {
    std::vector<std::wstring> values;
    if (size < 1) {
        return values;
    }
    const uint8_t encoding = data[0];
    const uint8_t* payload = data + 1;
    const size_t length = size - 1;
    const size_t unit = (encoding == 1 || encoding == 2) ? 2 : 1;
    size_t start = 0;
    size_t index = 0;
    while (index + unit <= length && values.size() < 4) {
        bool terminator = true;
        for (size_t offset = 0; offset < unit; ++offset) {
            if (payload[index + offset] != 0) {
                terminator = false;
                break;
            }
        }
        if (!terminator) {
            index += unit;
            continue;
        }
        if (index > start) {
            const std::wstring value =
                SanitizeText(DecodeId3String(payload + start, index - start, encoding));
            if (!value.empty()) {
                values.push_back(value);
            }
        }
        index += unit;
        start = index;
    }
    if (start < length && values.size() < 4) {
        const std::wstring value =
            SanitizeText(DecodeId3String(payload + start, length - start, encoding));
        if (!value.empty()) {
            values.push_back(value);
        }
    }
    return values;
}

bool ParsePictureFrame(const uint8_t* data, size_t size, bool version2,
                       std::vector<uint8_t>& coverBytes) {
    if (size < 5) {
        return false;
    }
    const uint8_t encoding = data[0];
    size_t position = 1;
    if (version2) {
        if (position + 3 > size) {
            return false;
        }
        position += 3;
    } else {
        while (position < size && data[position] != 0) {
            ++position;
        }
        if (position >= size) {
            return false;
        }
        ++position;
    }
    if (position >= size) {
        return false;
    }
    const uint8_t pictureType = data[position++];
    const size_t descriptionEnd = FindTerminator(data + position, size - position, encoding);
    if (descriptionEnd == std::string_view::npos) {
        return false;
    }
    position += descriptionEnd + ((encoding == 1 || encoding == 2) ? 2 : 1);
    if (position >= size) {
        return false;
    }
    const size_t dataLength = size - position;
    if (dataLength == 0 || dataLength > kMaxCoverBytes) {
        return false;
    }
    if (!coverBytes.empty() && pictureType != 3) {
        return true;
    }
    coverBytes.assign(data + position, data + size);
    return true;
}

void ApplyTextTag(const char* id, const std::vector<std::wstring>& values, AudioTags& tags) {
    std::wstring first;
    for (const std::wstring& value : values) {
        if (!value.empty()) {
            first = value;
            break;
        }
    }
    if (first.empty()) {
        return;
    }
    if (std::strcmp(id, "TIT2") == 0 || std::strcmp(id, "TT2") == 0) {
        if (tags.title.empty()) {
            tags.title = first;
        }
    } else if (std::strcmp(id, "TPE1") == 0 || std::strcmp(id, "TP1") == 0) {
        size_t appended = 0;
        for (const std::wstring& value : values) {
            if (value.empty()) {
                continue;
            }
            if (tags.artist.empty()) {
                tags.artist = value;
                ++appended;
            } else if (tags.artist.find(L" / ") == std::wstring::npos) {
                tags.artist += L" / " + value;
                ++appended;
            }
            if (appended >= 2) {
                break;
            }
        }
    } else if (std::strcmp(id, "TPE2") == 0 || std::strcmp(id, "TP2") == 0) {
        if (tags.albumArtist.empty()) {
            tags.albumArtist = first;
        }
    } else if (std::strcmp(id, "TALB") == 0 || std::strcmp(id, "TAL") == 0) {
        if (tags.album.empty()) {
            tags.album = first;
        }
    } else if (std::strcmp(id, "TCON") == 0 || std::strcmp(id, "TCO") == 0) {
        if (tags.genre.empty()) {
            tags.genre = first;
        }
    } else if (std::strcmp(id, "TDRC") == 0 || std::strcmp(id, "TYER") == 0 ||
               std::strcmp(id, "TYE") == 0) {
        if (tags.year.empty()) {
            tags.year = NormalizeYear(first);
        }
    } else if (std::strcmp(id, "TRCK") == 0 || std::strcmp(id, "TRK") == 0) {
        if (tags.trackNumber == 0) {
            uint32_t track = 0;
            bool digits = false;
            for (const wchar_t value : first) {
                if (value >= L'0' && value <= L'9') {
                    track = track * 10 + static_cast<uint32_t>(value - L'0');
                    digits = true;
                    if (track > 999999) {
                        break;
                    }
                } else if (digits) {
                    break;
                }
            }
            if (digits) {
                tags.trackNumber = track;
            }
        }
    }
}

void ParseId3v2(const std::vector<uint8_t>& body, uint8_t version, uint8_t flags,
                AudioTags& tags, std::vector<uint8_t>& coverBytes) {
    size_t position = 0;
    if (version == 3 && (flags & 0x40) != 0 && body.size() >= 4) {
        const uint32_t extendedSize = ReadBe32(body.data());
        position = static_cast<size_t>(extendedSize) + 4;
    } else if (version == 4 && (flags & 0x40) != 0 && body.size() >= 4) {
        const uint32_t extendedSize = ReadSyncSafe32(body.data());
        position = extendedSize;
    }
    const size_t headerSize = version == 2 ? 6 : 10;
    const bool tagUnsync = version == 4 && (flags & 0x80) != 0;
    while (position + headerSize <= body.size()) {
        if (body[position] == 0) {
            break;
        }
        char id[5]{};
        uint32_t frameSize = 0;
        uint16_t frameFlags = 0;
        if (version == 2) {
            std::memcpy(id, body.data() + position, 3);
            frameSize = ReadBe24(body.data() + position + 3);
        } else {
            std::memcpy(id, body.data() + position, 4);
            frameSize = version == 4 ? ReadSyncSafe32(body.data() + position + 4)
                                     : ReadBe32(body.data() + position + 4);
            frameFlags = static_cast<uint16_t>((body[position + 8] << 8) | body[position + 9]);
        }
        if (frameSize == 0 || frameSize > body.size() - position - headerSize) {
            break;
        }
        const uint8_t* data = body.data() + position + headerSize;
        size_t dataSize = frameSize;
        std::vector<uint8_t> frameStorage;
        bool skip = false;
        if (version == 3) {
            const bool compressed = (frameFlags & 0x0080) != 0;
            const bool encrypted = (frameFlags & 0x0040) != 0;
            const bool grouped = (frameFlags & 0x0020) != 0;
            skip = compressed || encrypted;
            if (grouped && dataSize > 0) {
                ++data;
                --dataSize;
            }
        } else if (version == 4) {
            const bool compressed = (frameFlags & 0x0008) != 0;
            const bool encrypted = (frameFlags & 0x0004) != 0;
            const bool grouped = (frameFlags & 0x0040) != 0;
            skip = compressed || encrypted;
            if (grouped && dataSize > 0) {
                ++data;
                --dataSize;
            }
            // 0x0001：负载前 4 字节为去同步后的数据长度，解析时跳过。
            if ((frameFlags & 0x0001) != 0) {
                if (dataSize < 4) {
                    skip = true;
                } else {
                    data += 4;
                    dataSize -= 4;
                }
            }
            // 0x0002 为帧级去同步；标签头 0x80 表示所有帧都按此规则处理。
            if (!skip && ((frameFlags & 0x0002) != 0 || tagUnsync)) {
                frameStorage = DeUnsynchronise(data, dataSize);
                data = frameStorage.data();
                dataSize = frameStorage.size();
            }
        }
        if (!skip) {
            if (version == 2 && std::strcmp(id, "PIC") == 0) {
                ParsePictureFrame(data, dataSize, true, coverBytes);
            } else if (std::strcmp(id, "APIC") == 0) {
                ParsePictureFrame(data, dataSize, false, coverBytes);
            } else if (id[0] == 'T') {
                ApplyTextTag(id, ReadTextValues(data, dataSize), tags);
            }
        }
        position += headerSize + frameSize;
    }
}

bool ReadId3v1(FileReader& file, AudioTags& tags) {
    if (file.size() < 128) {
        return false;
    }
    uint8_t tail[128]{};
    if (!file.ReadAt(file.size() - 128, tail, sizeof(tail)) || tail[0] != 'T' || tail[1] != 'A' ||
        tail[2] != 'G') {
        return false;
    }
    const auto readField = [&tail](size_t offset, size_t length) {
        std::string_view view(reinterpret_cast<const char*>(tail + offset), length);
        const size_t end = view.find('\0');
        if (end != std::string_view::npos) {
            view = view.substr(0, end);
        }
        return SanitizeText(DecodeLatin1(view));
    };
    if (tags.title.empty()) {
        tags.title = readField(3, 30);
    }
    if (tags.artist.empty()) {
        tags.artist = readField(33, 30);
    }
    if (tags.album.empty()) {
        tags.album = readField(63, 30);
    }
    if (tags.year.empty()) {
        tags.year = NormalizeYear(readField(93, 4));
    }
    return true;
}

bool ProbeDuration(FileReader& file, uint64_t audioStart, AudioCodecInfo& codec,
                   double& durationSeconds) {
    if (audioStart >= file.size()) {
        return false;
    }
    const size_t scanLength = static_cast<size_t>(
        std::min<uint64_t>(kMaxMpegScanBytes, file.size() - audioStart));
    std::vector<uint8_t> scan;
    if (!file.ReadAt(audioStart, scan, scanLength) || scan.size() < 4) {
        return false;
    }
    for (size_t index = 0; index + 4 <= scan.size(); ++index) {
        if (scan[index] != 0xFF || (scan[index + 1] & 0xE0) != 0xE0) {
            continue;
        }
        MpegFrameInfo info;
        if (!ParseMpegHeader(scan.data() + index, scan.size() - index, info)) {
            continue;
        }
        codec.sampleRate = info.sampleRate;
        codec.channels = info.channels;
        codec.bitrateKbps = info.bitrateKbps;
        const size_t sideInfo =
            info.mpeg1 ? (info.mono ? 17 : 32) : (info.mono ? 9 : 17);
        const size_t xingOffset = index + 4 + sideInfo;
        if (xingOffset + 12 <= scan.size() &&
            (std::memcmp(scan.data() + xingOffset, "Xing", 4) == 0 ||
             std::memcmp(scan.data() + xingOffset, "Info", 4) == 0)) {
            const uint32_t xingFlags = ReadBe32(scan.data() + xingOffset + 4);
            if ((xingFlags & 0x1) != 0) {
                const uint32_t frames = ReadBe32(scan.data() + xingOffset + 8);
                if (frames > 0) {
                    durationSeconds = static_cast<double>(frames) *
                                      static_cast<double>(info.samplesPerFrame) /
                                      static_cast<double>(info.sampleRate);
                    return true;
                }
            }
        }
        const uint64_t audioBytes = file.size() - audioStart;
        durationSeconds = static_cast<double>(audioBytes) * 8.0 /
                          (static_cast<double>(info.bitrateKbps) * 1000.0);
        return true;
    }
    return false;
}

}  // namespace

TagReadResult ReadMp3Tags(FileReader& file) {
    TagReadResult result;
    if (file.size() < 4) {
        result.error = L"文件过短";
        return result;
    }

    uint8_t header[10]{};
    const size_t headerLength = static_cast<size_t>(std::min<uint64_t>(10, file.size()));
    if (!file.ReadAt(0, header, headerLength)) {
        result.error = L"文件头读取失败";
        return result;
    }

    bool id3v2Present = false;
    uint64_t audioStart = 0;
    if (headerLength >= 10 && header[0] == 'I' && header[1] == 'D' && header[2] == '3') {
        const uint8_t version = header[3];
        if (version >= 2 && version <= 4) {
            id3v2Present = true;
            const uint8_t flags = header[5];
            const uint32_t tagSize = ReadSyncSafe32(header + 6);
            const uint64_t totalSize =
                10ull + tagSize + ((version == 4 && (flags & 0x10) != 0) ? 10ull : 0ull);
            audioStart = std::min<uint64_t>(totalSize, file.size());
            const size_t bodySize = static_cast<size_t>(
                std::min<uint64_t>(tagSize, std::min<uint64_t>(kMaxTagHeaderBytes,
                                                               file.size() - 10)));
            if (bodySize > 0) {
                std::vector<uint8_t> body;
                if (file.ReadAt(10, body, bodySize)) {
                    // v2.2/v2.3 的去同步作用于整个标签体，且帧尺寸记录的是去同步前的长度。
                    if (version <= 3 && (flags & 0x80) != 0) {
                        body = DeUnsynchronise(body.data(), body.size());
                    }
                    ParseId3v2(body, version, flags, result.tags, result.coverBytes);
                }
            }
        }
    }

    const bool durationFound = ProbeDuration(file, audioStart, result.codec,
                                             result.durationSeconds);
    ReadId3v1(file, result.tags);

    if (!id3v2Present && !durationFound) {
        result.error = L"未找到可读的 MPEG 音频帧";
        return result;
    }
    result.ok = true;
    return result;
}

}  // namespace mediapeek::tags
