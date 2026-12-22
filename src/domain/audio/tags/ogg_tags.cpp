#include "domain/audio/tags/ogg_tags.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace mediapeek::tags {
namespace {

constexpr uint64_t kMaxOggHeaderBytes = kMaxTagHeaderBytes;
constexpr uint64_t kMaxOggTailBytes = 512 * 1024;
constexpr uint64_t kInvalidGranule = 0xFFFFFFFFFFFFFFFFull;

enum class OggCodec {
    None,
    Vorbis,
    Opus,
};

bool IsOggMagic(const uint8_t* data) {
    return data[0] == 'O' && data[1] == 'g' && data[2] == 'g' && data[3] == 'S';
}

bool Base64Decode(std::string_view input, std::vector<uint8_t>& out) {
    if (input.empty() || input.size() % 4 != 0) {
        return false;
    }
    size_t padding = 0;
    if (input.back() == '=') {
        padding = 1;
        if (input.size() >= 2 && input[input.size() - 2] == '=') {
            padding = 2;
        }
    }
    const uint64_t outLength =
        static_cast<uint64_t>(input.size() / 4) * 3 - padding;
    if (outLength > kMaxCoverBytes) {
        return false;
    }
    const auto valueOf = [](char character) -> int {
        if (character >= 'A' && character <= 'Z') {
            return character - 'A';
        }
        if (character >= 'a' && character <= 'z') {
            return character - 'a' + 26;
        }
        if (character >= '0' && character <= '9') {
            return character - '0' + 52;
        }
        if (character == '+') {
            return 62;
        }
        if (character == '/') {
            return 63;
        }
        return -1;
    };
    std::vector<uint8_t> decoded;
    decoded.reserve(static_cast<size_t>(outLength));
    for (size_t index = 0; index < input.size(); index += 4) {
        const bool lastGroup = index + 4 == input.size();
        int values[4]{};
        for (size_t offset = 0; offset < 4; ++offset) {
            const char character = input[index + offset];
            if (character == '=') {
                if (!lastGroup || offset < 2) {
                    return false;
                }
                if (offset == 2 && input[index + 3] != '=') {
                    return false;
                }
                values[offset] = 0;
                continue;
            }
            const int value = valueOf(character);
            if (value < 0) {
                return false;
            }
            values[offset] = value;
        }
        const uint32_t triple = (static_cast<uint32_t>(values[0]) << 18) |
                                (static_cast<uint32_t>(values[1]) << 12) |
                                (static_cast<uint32_t>(values[2]) << 6) |
                                static_cast<uint32_t>(values[3]);
        decoded.push_back(static_cast<uint8_t>((triple >> 16) & 0xFF));
        if (lastGroup && padding == 2) {
            continue;
        }
        decoded.push_back(static_cast<uint8_t>((triple >> 8) & 0xFF));
        if (lastGroup && padding == 1) {
            continue;
        }
        decoded.push_back(static_cast<uint8_t>(triple & 0xFF));
    }
    out = std::move(decoded);
    return true;
}

bool ParsePictureBlock(const std::vector<uint8_t>& block, std::vector<uint8_t>& coverBytes,
                       bool& coverIsFront) {
    size_t position = 0;
    const auto remaining = [&block, &position] { return block.size() - position; };
    if (remaining() < 8) {
        return false;
    }
    const uint32_t pictureType = ReadBe32(block.data() + position);
    position += 4;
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
    if (pictureType == 3) {
        coverBytes.assign(block.begin() + static_cast<std::ptrdiff_t>(position),
                          block.begin() + static_cast<std::ptrdiff_t>(position + dataLength));
        coverIsFront = true;
        return true;
    }
    if (!coverBytes.empty()) {
        return true;
    }
    coverBytes.assign(block.begin() + static_cast<std::ptrdiff_t>(position),
                      block.begin() + static_cast<std::ptrdiff_t>(position + dataLength));
    coverIsFront = false;
    return true;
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

void ApplyArtistValue(std::wstring& artist, std::string_view value) {
    size_t start = 0;
    for (size_t index = 0; index <= value.size(); ++index) {
        if (index == value.size() || value[index] == '\n' || value[index] == '\r') {
            if (index > start) {
                const std::wstring text =
                    SanitizeText(DecodeUtf8(value.substr(start, index - start)));
                AppendArtist(artist, text);
            }
            start = index + 1;
        }
    }
}

void ApplyCommentTag(std::string_view key, std::string_view value, TagReadResult& result,
                     bool& coverIsFront) {
    if (KeyEquals(key, "ARTIST")) {
        ApplyArtistValue(result.tags.artist, value);
        return;
    }
    if (KeyEquals(key, "METADATA_BLOCK_PICTURE")) {
        std::vector<uint8_t> decoded;
        if (Base64Decode(value, decoded)) {
            ParsePictureBlock(decoded, result.coverBytes, coverIsFront);
        }
        return;
    }
    if (KeyEquals(key, "COVERART")) {
        if (!result.coverBytes.empty() || coverIsFront) {
            return;
        }
        std::vector<uint8_t> decoded;
        if (Base64Decode(value, decoded) && !decoded.empty()) {
            result.coverBytes = std::move(decoded);
        }
        return;
    }
    const std::wstring text = SanitizeText(DecodeUtf8(value));
    if (text.empty()) {
        return;
    }
    if (KeyEquals(key, "TITLE")) {
        if (result.tags.title.empty()) {
            result.tags.title = text;
        }
    } else if (KeyEquals(key, "ALBUM")) {
        if (result.tags.album.empty()) {
            result.tags.album = text;
        }
    } else if (KeyEquals(key, "ALBUMARTIST")) {
        if (result.tags.albumArtist.empty()) {
            result.tags.albumArtist = text;
        }
    } else if (KeyEquals(key, "GENRE")) {
        if (result.tags.genre.empty()) {
            result.tags.genre = text;
        }
    } else if (KeyEquals(key, "DATE") || KeyEquals(key, "YEAR")) {
        if (result.tags.year.empty()) {
            result.tags.year = NormalizeYear(text);
        }
    } else if (KeyEquals(key, "TRACKNUMBER")) {
        if (result.tags.trackNumber == 0) {
            uint32_t track = 0;
            if (ParseTrackNumber(value, track)) {
                result.tags.trackNumber = track;
            }
        }
    }
}

bool ParseCommentPacket(const std::vector<uint8_t>& packet, size_t offset,
                        TagReadResult& result) {
    if (packet.size() < offset) {
        return false;
    }
    size_t position = offset;
    const auto remaining = [&packet, &position] { return packet.size() - position; };
    if (remaining() < 4) {
        return false;
    }
    const uint32_t vendorLength = ReadLe32(packet.data() + position);
    position += 4;
    if (vendorLength > remaining()) {
        return false;
    }
    position += vendorLength;
    if (remaining() < 4) {
        return false;
    }
    const uint32_t count = ReadLe32(packet.data() + position);
    position += 4;
    const size_t limit = std::min<size_t>(count, kMaxTagItems);
    bool coverIsFront = false;
    for (size_t index = 0; index < limit; ++index) {
        if (remaining() < 4) {
            return true;
        }
        const uint32_t length = ReadLe32(packet.data() + position);
        position += 4;
        if (length > remaining()) {
            return true;
        }
        const std::string_view entry(
            reinterpret_cast<const char*>(packet.data() + position), length);
        position += length;
        const size_t separator = entry.find('=');
        if (separator == std::string_view::npos || separator == 0) {
            continue;
        }
        ApplyCommentTag(entry.substr(0, separator), entry.substr(separator + 1), result,
                        coverIsFront);
    }
    return true;
}

double ComputeOggDuration(FileReader& file, uint32_t sampleRate) {
    if (sampleRate == 0 || file.size() < 27) {
        return 0.0;
    }
    const uint64_t windowLength =
        std::min<uint64_t>(file.size(), kMaxOggTailBytes);
    const uint64_t windowStart = file.size() - windowLength;
    std::vector<uint8_t> window;
    if (!file.ReadAt(windowStart, window, static_cast<size_t>(windowLength)) ||
        window.size() < 27) {
        return 0.0;
    }
    uint64_t lastGranule = 0;
    bool found = false;
    size_t position = 0;
    while (position + 27 <= window.size()) {
        if (!IsOggMagic(window.data() + position) || window[position + 4] != 0) {
            ++position;
            continue;
        }
        const size_t segments = window[position + 26];
        const size_t headerSize = 27 + segments;
        if (position + headerSize > window.size()) {
            ++position;
            continue;
        }
        size_t payloadSize = 0;
        for (size_t index = 0; index < segments; ++index) {
            payloadSize += window[position + 27 + index];
        }
        if (payloadSize > window.size() - position - headerSize) {
            ++position;
            continue;
        }
        const uint64_t granule = ReadLe64(window.data() + position + 6);
        if (granule != kInvalidGranule) {
            lastGranule = granule;
            found = true;
        }
        position += headerSize + static_cast<size_t>(payloadSize);
    }
    if (!found || lastGranule == 0) {
        return 0.0;
    }
    return static_cast<double>(lastGranule) / static_cast<double>(sampleRate);
}

}  // namespace

TagReadResult ReadOggTags(FileReader& file) {
    TagReadResult result;
    if (file.size() < 27) {
        result.error = L"文件过短";
        return result;
    }
    const size_t prefixLength =
        static_cast<size_t>(std::min<uint64_t>(file.size(), kMaxOggHeaderBytes));
    std::vector<uint8_t> prefix;
    if (!file.ReadAt(0, prefix, prefixLength) || prefix.size() < 27 ||
        !IsOggMagic(prefix.data()) || prefix[4] != 0) {
        result.error = L"不是 OGG 文件";
        return result;
    }

    std::vector<std::vector<uint8_t>> packets;
    std::vector<uint8_t> current;
    size_t position = 0;
    while (position + 27 <= prefix.size() && packets.size() < 2) {
        if (!IsOggMagic(prefix.data() + position) || prefix[position + 4] != 0) {
            break;
        }
        const size_t segments = prefix[position + 26];
        const size_t headerSize = 27 + segments;
        if (position + headerSize > prefix.size()) {
            break;
        }
        size_t payloadSize = 0;
        for (size_t index = 0; index < segments; ++index) {
            payloadSize += prefix[position + 27 + index];
        }
        if (position + headerSize + payloadSize > prefix.size()) {
            break;
        }
        const uint8_t* payload = prefix.data() + position + headerSize;
        size_t payloadPosition = 0;
        for (size_t index = 0; index < segments; ++index) {
            const size_t chunk = prefix[position + 27 + index];
            if (current.size() + chunk > kMaxCommentBlockBytes) {
                result.error = L"OGG packet 过大";
                return result;
            }
            current.insert(current.end(), payload + payloadPosition,
                           payload + payloadPosition + chunk);
            payloadPosition += chunk;
            if (chunk < 255) {
                packets.push_back(std::move(current));
                current.clear();
                if (packets.size() >= 2) {
                    break;
                }
            }
        }
        position += headerSize + payloadSize;
    }

    if (packets.empty()) {
        result.error = L"未找到 OGG 识别包";
        return result;
    }
    OggCodec codecKind = OggCodec::None;
    const std::vector<uint8_t>& identification = packets[0];
    if (identification.size() >= 16 && identification[0] == 1 &&
        std::memcmp(identification.data() + 1, "vorbis", 6) == 0) {
        codecKind = OggCodec::Vorbis;
        result.codec.channels = identification[11];
        result.codec.sampleRate = ReadLe32(identification.data() + 12);
        result.codec.lossless = false;
    } else if (identification.size() >= 10 &&
               std::memcmp(identification.data(), "OpusHead", 8) == 0) {
        codecKind = OggCodec::Opus;
        result.codec.channels = identification[9];
        result.codec.sampleRate = 48000;
        result.codec.lossless = false;
    } else {
        result.error = L"未知的 OGG 编码";
        return result;
    }

    if (packets.size() >= 2) {
        const std::vector<uint8_t>& comment = packets[1];
        if (codecKind == OggCodec::Vorbis) {
            if (comment.size() >= 7 && comment[0] == 3 &&
                std::memcmp(comment.data() + 1, "vorbis", 6) == 0) {
                ParseCommentPacket(comment, 7, result);
            }
        } else if (comment.size() >= 8 &&
                   std::memcmp(comment.data(), "OpusTags", 8) == 0) {
            ParseCommentPacket(comment, 8, result);
        }
    }

    const uint32_t sampleRate =
        codecKind == OggCodec::Opus ? 48000u : result.codec.sampleRate;
    result.durationSeconds = ComputeOggDuration(file, sampleRate);
    result.ok = true;
    return result;
}

}  // namespace mediapeek::tags
