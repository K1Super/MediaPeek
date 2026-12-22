#include "domain/audio/tags/flac_tags.h"
#include "domain/audio/tags/wav_tags.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace mediapeek::tags {
namespace {

constexpr uint8_t kBlockStreamInfo = 0;
constexpr uint8_t kBlockVorbisComment = 4;
constexpr uint8_t kBlockPicture = 6;

void ApplyVorbisTag(std::string_view key, std::string_view value, AudioTags& tags) {
    const std::wstring text = SanitizeText(DecodeUtf8(value));
    if (text.empty()) {
        return;
    }
    if (KeyEquals(key, "TITLE")) {
        if (tags.title.empty()) {
            tags.title = text;
        }
    } else if (KeyEquals(key, "ARTIST")) {
        if (tags.artist.empty()) {
            tags.artist = text;
        } else if (tags.artist.find(L" / ") == std::wstring::npos) {
            tags.artist += L" / " + text;
        }
    } else if (KeyEquals(key, "ALBUM")) {
        if (tags.album.empty()) {
            tags.album = text;
        }
    } else if (KeyEquals(key, "ALBUMARTIST")) {
        if (tags.albumArtist.empty()) {
            tags.albumArtist = text;
        }
    } else if (KeyEquals(key, "GENRE")) {
        if (tags.genre.empty()) {
            tags.genre = text;
        }
    } else if (KeyEquals(key, "DATE") || KeyEquals(key, "YEAR")) {
        if (tags.year.empty()) {
            tags.year = NormalizeYear(text);
        }
    } else if (KeyEquals(key, "TRACKNUMBER")) {
        if (tags.trackNumber == 0) {
            uint32_t track = 0;
            if (ParseTrackNumber(value, track)) {
                tags.trackNumber = track;
            }
        }
    }
}

bool ParseStreamInfo(const std::vector<uint8_t>& block, AudioCodecInfo& codec,
                     double& durationSeconds) {
    if (block.size() < 34) {
        return false;
    }
    const uint8_t* data = block.data();
    const uint64_t packed = ReadBe64(data + 10);
    const uint32_t sampleRate = static_cast<uint32_t>((packed >> 44) & 0xFFFFF);
    const uint32_t channels = static_cast<uint32_t>(((packed >> 41) & 0x7) + 1);
    const uint32_t bitsPerSample = static_cast<uint32_t>(((packed >> 36) & 0x1F) + 1);
    const uint64_t totalSamples = packed & ((uint64_t{1} << 36) - 1);
    codec.sampleRate = sampleRate;
    codec.channels = channels;
    codec.bitsPerSample = bitsPerSample;
    codec.lossless = true;
    if (sampleRate > 0 && totalSamples > 0) {
        durationSeconds =
            static_cast<double>(totalSamples) / static_cast<double>(sampleRate);
    }
    return true;
}

bool ParseVorbisComment(const std::vector<uint8_t>& block, AudioTags& tags) {
    size_t position = 0;
    const auto remaining = [&block, &position] { return block.size() - position; };
    if (remaining() < 4) {
        return false;
    }
    const uint32_t vendorLength = ReadLe32(block.data() + position);
    position += 4;
    if (vendorLength > remaining()) {
        return false;
    }
    position += vendorLength;
    if (remaining() < 4) {
        return false;
    }
    const uint32_t count = ReadLe32(block.data() + position);
    position += 4;
    const size_t limit = std::min<size_t>(count, kMaxTagItems);
    for (size_t index = 0; index < limit; ++index) {
        if (remaining() < 4) {
            return true;
        }
        const uint32_t length = ReadLe32(block.data() + position);
        position += 4;
        if (length > remaining()) {
            return true;
        }
        const std::string_view entry(reinterpret_cast<const char*>(block.data() + position),
                                     length);
        position += length;
        const size_t separator = entry.find('=');
        if (separator == std::string_view::npos || separator == 0) {
            continue;
        }
        ApplyVorbisTag(entry.substr(0, separator), entry.substr(separator + 1), tags);
    }
    return true;
}

bool ParsePicture(const std::vector<uint8_t>& block, std::vector<uint8_t>& coverBytes) {
    size_t position = 0;
    const auto remaining = [&block, &position] { return block.size() - position; };
    if (remaining() < 4) {
        return false;
    }
    const uint32_t pictureType = ReadBe32(block.data() + position);
    position += 4;
    if (remaining() < 4) {
        return false;
    }
    const uint32_t mimeLength = ReadBe32(block.data() + position);
    position += 4;
    if (mimeLength > remaining()) {
        return false;
    }
    position += mimeLength;
    if (remaining() < 4) {
        return false;
    }
    const uint32_t descriptionLength = ReadBe32(block.data() + position);
    position += 4;
    if (descriptionLength > remaining()) {
        return false;
    }
    position += descriptionLength;
    if (remaining() < 20) {
        return false;
    }
    position += 16;  // width / height / depth / colors
    const uint32_t dataLength = ReadBe32(block.data() + position);
    position += 4;
    if (dataLength == 0 || dataLength > remaining() || dataLength > kMaxCoverBytes) {
        return false;
    }
    // 只保留正封面；没有正封面时保留第一张可用图片。
    if (!coverBytes.empty() && pictureType != 3) {
        return true;
    }
    coverBytes.assign(block.begin() + static_cast<std::ptrdiff_t>(position),
                      block.begin() + static_cast<std::ptrdiff_t>(position + dataLength));
    return true;
}

}  // namespace

TagReadResult ReadFlacTags(FileReader& file) {
    TagReadResult result;
    if (file.size() < 8) {
        result.error = L"文件过短";
        return result;
    }
    uint8_t magic[4]{};
    if (!file.ReadAt(0, magic, sizeof(magic)) || magic[0] != 'f' || magic[1] != 'L' ||
        magic[2] != 'a' || magic[3] != 'C') {
        result.error = L"不是 FLAC 文件";
        return result;
    }

    uint64_t offset = 4;
    uint32_t blockIndex = 0;
    bool sawStreamInfo = false;
    bool sawComment = false;
    while (offset + 4 <= file.size() && blockIndex < 128) {
        uint8_t header[4]{};
        if (!file.ReadAt(offset, header, sizeof(header))) {
            result.error = L"元数据块头读取失败";
            return result;
        }
        ++blockIndex;
        const bool last = (header[0] & 0x80) != 0;
        const uint8_t type = static_cast<uint8_t>(header[0] & 0x7F);
        const uint32_t length = ReadBe24(header + 1);
        if (length > kMaxMetadataBlockBytes || offset + 4 + length > file.size()) {
            result.error = L"元数据块尺寸非法";
            return result;
        }
        const uint64_t bodyOffset = offset + 4;
        if (type == kBlockStreamInfo) {
            if (length >= 34) {
                std::vector<uint8_t> block;
                if (!file.ReadAt(bodyOffset, block, 34)) {
                    result.error = L"STREAMINFO 读取失败";
                    return result;
                }
                sawStreamInfo = ParseStreamInfo(block, result.codec, result.durationSeconds);
            }
        } else if (type == kBlockVorbisComment && length <= kMaxCommentBlockBytes) {
            std::vector<uint8_t> block;
            if (!file.ReadAt(bodyOffset, block, length)) {
                result.error = L"VORBIS_COMMENT 读取失败";
                return result;
            }
            sawComment = ParseVorbisComment(block, result.tags);
        } else if (type == kBlockPicture && length <= kMaxCoverBytes + 1024) {
            std::vector<uint8_t> block;
            if (file.ReadAt(bodyOffset, block, length)) {
                ParsePicture(block, result.coverBytes);
            }
        }
        offset = bodyOffset + length;
        if (last) {
            break;
        }
    }
    if (offset > file.size()) {
        result.error = L"元数据块越界";
        return result;
    }
    if (!sawStreamInfo && !sawComment) {
        result.error = L"未找到可读元数据";
        return result;
    }
    result.ok = true;
    return result;
}

}  // namespace mediapeek::tags

namespace mediapeek::tags {
namespace {

constexpr size_t kMaxWavChunks = 4096;
constexpr size_t kMaxWavListBytes = 256 * 1024;

std::wstring DecodeInfoString(const uint8_t* data, size_t size) {
    while (size > 0 && data[size - 1] == 0) {
        --size;
    }
    if (size == 0 || size > kMaxWavListBytes) {
        return {};
    }
    const std::string_view view(reinterpret_cast<const char*>(data), size);
    return SanitizeText(DecodeUtf8(view));
}

void AppendArtist(std::wstring& artist, const std::wstring& value) {
    if (value.empty()) {
        return;
    }
    if (artist.empty()) {
        artist = value;
    } else if (artist.find(L" / ") == std::wstring::npos) {
        artist += L" / " + value;
    }
}

void ParseListChunk(FileReader& file, uint64_t bodyOffset, uint64_t bodySize,
                    AudioTags& tags) {
    if (bodySize < 4 || bodySize > kMaxWavListBytes) {
        return;
    }
    std::vector<uint8_t> body;
    if (!file.ReadAt(bodyOffset, body, static_cast<size_t>(bodySize))) {
        return;
    }
    if (body.size() < 4 || std::memcmp(body.data(), "INFO", 4) != 0) {
        return;
    }
    size_t position = 4;
    size_t iterations = 0;
    while (position + 8 <= body.size() && iterations < kMaxWavChunks) {
        ++iterations;
        const uint8_t* header = body.data() + position;
        const uint32_t size = ReadLe32(header + 4);
        position += 8;
        if (size > body.size() - position) {
            break;
        }
        const std::wstring text = DecodeInfoString(body.data() + position, size);
        if (std::memcmp(header, "INAM", 4) == 0) {
            if (tags.title.empty()) {
                tags.title = text;
            }
        } else if (std::memcmp(header, "IART", 4) == 0) {
            AppendArtist(tags.artist, text);
        } else if (std::memcmp(header, "IPRD", 4) == 0) {
            if (tags.album.empty()) {
                tags.album = text;
            }
        } else if (std::memcmp(header, "ICRD", 4) == 0) {
            if (tags.year.empty()) {
                tags.year = NormalizeYear(text);
            }
        } else if (std::memcmp(header, "IGNR", 4) == 0) {
            if (tags.genre.empty()) {
                tags.genre = text;
            }
        }
        position += size + (size & 1u);
    }
}

void ParseFormatChunk(FileReader& file, uint64_t bodyOffset, uint64_t bodySize,
                      AudioCodecInfo& codec, uint32_t& byteRate) {
    if (bodySize < 16) {
        return;
    }
    uint8_t fmt[16]{};
    if (!file.ReadAt(bodyOffset, fmt, sizeof(fmt))) {
        return;
    }
    const uint16_t formatTag = ReadLe16(fmt);
    const uint16_t channels = ReadLe16(fmt + 2);
    const uint32_t sampleRate = ReadLe32(fmt + 4);
    byteRate = ReadLe32(fmt + 8);
    const uint16_t bitsPerSample = ReadLe16(fmt + 14);
    codec.channels = channels;
    codec.sampleRate = sampleRate;
    codec.bitsPerSample = bitsPerSample;
    codec.bitrateKbps =
        static_cast<uint32_t>((static_cast<uint64_t>(byteRate) * 8ull) / 1000ull);
    codec.lossless = (formatTag == 1 || formatTag == 0xFFFE);
}

}  // namespace

TagReadResult ReadWavTags(FileReader& file) {
    TagReadResult result;
    if (file.size() < 12) {
        result.error = L"文件过短";
        return result;
    }
    uint8_t header[12]{};
    if (!file.ReadAt(0, header, sizeof(header)) ||
        std::memcmp(header, "RIFF", 4) != 0 ||
        std::memcmp(header + 8, "WAVE", 4) != 0) {
        result.error = L"不是 WAVE 文件";
        return result;
    }

    uint64_t offset = 12;
    uint64_t dataSize = 0;
    uint32_t byteRate = 0;
    size_t iterations = 0;
    while (offset + 8 <= file.size() && iterations < kMaxWavChunks) {
        ++iterations;
        uint8_t chunkHeader[8]{};
        if (!file.ReadAt(offset, chunkHeader, sizeof(chunkHeader))) {
            break;
        }
        const uint32_t chunkSize = ReadLe32(chunkHeader + 4);
        const uint64_t bodyOffset = offset + 8;
        const uint64_t available = file.size() - bodyOffset;
        if (std::memcmp(chunkHeader, "fmt ", 4) == 0) {
            ParseFormatChunk(file, bodyOffset, std::min<uint64_t>(chunkSize, available),
                             result.codec, byteRate);
        } else if (std::memcmp(chunkHeader, "data", 4) == 0) {
            dataSize = std::min<uint64_t>(chunkSize, available);
        } else if (std::memcmp(chunkHeader, "LIST", 4) == 0) {
            ParseListChunk(file, bodyOffset, std::min<uint64_t>(chunkSize, available),
                           result.tags);
        }
        if (chunkSize > available) {
            break;
        }
        const uint64_t advance =
            8ull + static_cast<uint64_t>(chunkSize) + (chunkSize & 1u);
        if (advance > file.size() - offset) {
            break;
        }
        offset += advance;
    }

    if (byteRate > 0 && dataSize > 0) {
        result.durationSeconds =
            static_cast<double>(dataSize) / static_cast<double>(byteRate);
    }
    result.ok = true;
    return result;
}

}  // namespace mediapeek::tags

