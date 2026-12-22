#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 测试用最小容器构造器：只生成标签解析所需的头部结构，不包含可播放音频。
namespace audio_fixture {

inline void AppendBe16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

inline void AppendBe24(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

inline void AppendLe16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
}

inline void AppendLe64(std::vector<uint8_t>& out, uint64_t value) {
    for (int shift = 0; shift <= 56; shift += 8) {
        out.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
    }
}

inline void AppendBe32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

inline void AppendLe32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

inline void AppendBe64(std::vector<uint8_t>& out, uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
    }
}

inline void AppendSyncSafe32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 21) & 0x7F));
    out.push_back(static_cast<uint8_t>((value >> 14) & 0x7F));
    out.push_back(static_cast<uint8_t>((value >> 7) & 0x7F));
    out.push_back(static_cast<uint8_t>(value & 0x7F));
}

inline std::vector<uint8_t> MakeFlacStreamInfo(uint32_t sampleRate, uint32_t channels,
                                               uint32_t bitsPerSample, uint64_t totalSamples) {
    std::vector<uint8_t> out;
    AppendBe16(out, 4096);
    AppendBe16(out, 4096);
    AppendBe24(out, 0);
    AppendBe24(out, 0);
    const uint64_t packed = (static_cast<uint64_t>(sampleRate & 0xFFFFF) << 44) |
                            (static_cast<uint64_t>((channels - 1) & 0x7) << 41) |
                            (static_cast<uint64_t>((bitsPerSample - 1) & 0x1F) << 36) |
                            (totalSamples & ((uint64_t{1} << 36) - 1));
    AppendBe64(out, packed);
    out.insert(out.end(), 16, 0);  // MD5
    return out;
}

inline std::vector<uint8_t> MakeVorbisComment(
    const std::vector<std::pair<std::string, std::string>>& tags) {
    std::vector<uint8_t> out;
    const std::string vendor = "MediaPeekTests";
    AppendLe32(out, static_cast<uint32_t>(vendor.size()));
    out.insert(out.end(), vendor.begin(), vendor.end());
    AppendLe32(out, static_cast<uint32_t>(tags.size()));
    for (const auto& [key, value] : tags) {
        const std::string entry = key + "=" + value;
        AppendLe32(out, static_cast<uint32_t>(entry.size()));
        out.insert(out.end(), entry.begin(), entry.end());
    }
    return out;
}

inline std::vector<uint8_t> MakeFlacPicture(uint32_t pictureType,
                                            const std::vector<uint8_t>& data) {
    const std::string mime = "image/jpeg";
    std::vector<uint8_t> out;
    AppendBe32(out, pictureType);
    AppendBe32(out, static_cast<uint32_t>(mime.size()));
    out.insert(out.end(), mime.begin(), mime.end());
    AppendBe32(out, 0);  // description
    AppendBe32(out, 1);  // width
    AppendBe32(out, 1);  // height
    AppendBe32(out, 24);
    AppendBe32(out, 0);
    AppendBe32(out, static_cast<uint32_t>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

inline void AppendFlacBlock(std::vector<uint8_t>& out, uint8_t type, bool last,
                            const std::vector<uint8_t>& body) {
    out.push_back(static_cast<uint8_t>((last ? 0x80 : 0) | type));
    out.push_back(static_cast<uint8_t>((body.size() >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((body.size() >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(body.size() & 0xFF));
    out.insert(out.end(), body.begin(), body.end());
}

inline std::vector<uint8_t> BuildFlac(
    uint32_t sampleRate, uint32_t channels, uint32_t bitsPerSample, uint64_t totalSamples,
    const std::vector<std::pair<std::string, std::string>>& tags,
    const std::vector<uint8_t>& coverBytes) {
    std::vector<uint8_t> out = {'f', 'L', 'a', 'C'};
    AppendFlacBlock(out, 0, false,
                    MakeFlacStreamInfo(sampleRate, channels, bitsPerSample, totalSamples));
    if (coverBytes.empty()) {
        AppendFlacBlock(out, 4, true, MakeVorbisComment(tags));
    } else {
        AppendFlacBlock(out, 4, false, MakeVorbisComment(tags));
        AppendFlacBlock(out, 6, true, MakeFlacPicture(3, coverBytes));
    }
    return out;
}

inline std::vector<uint8_t> BuildFlacWithHugeBlock() {
    std::vector<uint8_t> out = {'f', 'L', 'a', 'C'};
    out.push_back(0x00);
    out.push_back(0xFF);
    out.push_back(0xFF);
    out.push_back(0xFF);
    return out;
}

inline std::string Utf16LeWithBom(const std::wstring& text) {
    std::string out;
    out.push_back(static_cast<char>(0xFF));
    out.push_back(static_cast<char>(0xFE));
    for (const wchar_t value : text) {
        out.push_back(static_cast<char>(value & 0xFF));
        out.push_back(static_cast<char>((value >> 8) & 0xFF));
    }
    return out;
}

inline std::vector<uint8_t> MakeId3Frame(uint8_t version, const char* id,
                                         const std::vector<uint8_t>& payload,
                                         uint16_t flags = 0) {
    std::vector<uint8_t> out;
    const size_t idLength = version == 2 ? 3 : 4;
    out.insert(out.end(), id, id + idLength);
    if (version == 2) {
        AppendBe24(out, static_cast<uint32_t>(payload.size()));
    } else if (version == 4) {
        AppendSyncSafe32(out, static_cast<uint32_t>(payload.size()));
    } else {
        AppendBe32(out, static_cast<uint32_t>(payload.size()));
    }
    if (version != 2) {
        out.push_back(static_cast<uint8_t>(flags >> 8));
        out.push_back(static_cast<uint8_t>(flags & 0xFF));
    }
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline std::vector<uint8_t> TextPayload(uint8_t encoding, const std::string& bytes) {
    std::vector<uint8_t> payload;
    payload.push_back(encoding);
    payload.insert(payload.end(), bytes.begin(), bytes.end());
    return payload;
}

inline std::vector<uint8_t> ApicPayload(uint8_t encoding, uint8_t pictureType,
                                        const std::vector<uint8_t>& data) {
    std::vector<uint8_t> payload;
    payload.push_back(encoding);
    const std::string mime = "image/jpeg";
    payload.insert(payload.end(), mime.begin(), mime.end());
    payload.push_back(0);
    payload.push_back(pictureType);
    if (encoding == 1 || encoding == 2) {
        payload.push_back(0);
        payload.push_back(0);
    } else {
        payload.push_back(0);
    }
    payload.insert(payload.end(), data.begin(), data.end());
    return payload;
}

inline std::vector<uint8_t> BuildId3v2Body(
    const std::vector<std::vector<uint8_t>>& frames) {
    std::vector<uint8_t> body;
    for (const auto& frame : frames) {
        body.insert(body.end(), frame.begin(), frame.end());
    }
    return body;
}

inline std::vector<uint8_t> BuildId3v2Raw(uint8_t version, uint8_t flags,
                                          const std::vector<uint8_t>& body) {
    std::vector<uint8_t> out = {'I', 'D', '3', version, 0, flags};
    AppendSyncSafe32(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

inline std::vector<uint8_t> BuildId3v2(uint8_t version,
                                       const std::vector<std::vector<uint8_t>>& frames,
                                       uint8_t flags = 0) {
    return BuildId3v2Raw(version, flags, BuildId3v2Body(frames));
}

// ID3v2 去同步：在 0xFF 后紧跟 0x00 或 0xE0-0xFF 时插入 0x00。
inline std::vector<uint8_t> Unsynchronise(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> out;
    out.reserve(data.size());
    for (size_t index = 0; index < data.size(); ++index) {
        out.push_back(data[index]);
        if (data[index] == 0xFF && index + 1 < data.size() &&
            (data[index + 1] == 0x00 || data[index + 1] >= 0xE0)) {
            out.push_back(0x00);
        }
    }
    return out;
}

inline std::vector<uint8_t> MakeMpegFrameWithXing(uint32_t frames) {
    std::vector<uint8_t> out(417, 0);
    out[0] = 0xFF;
    out[1] = 0xFB;  // MPEG1 Layer III
    out[2] = 0x90;  // 128 kbps, 44.1 kHz, no padding
    out[3] = 0x00;  // stereo
    const size_t xingOffset = 4 + 32;
    const char xing[4] = {'X', 'i', 'n', 'g'};
    for (size_t index = 0; index < 4; ++index) {
        out[xingOffset + index] = static_cast<uint8_t>(xing[index]);
    }
    std::vector<uint8_t> header;
    AppendBe32(header, 1);
    AppendBe32(header, frames);
    for (size_t index = 0; index < header.size(); ++index) {
        out[xingOffset + 4 + index] = header[index];
    }
    return out;
}

inline std::vector<uint8_t> MakeMpegCbrBytes(size_t totalBytes) {
    std::vector<uint8_t> out(totalBytes, 0);
    if (out.size() >= 4) {
        out[0] = 0xFF;
        out[1] = 0xFB;
        out[2] = 0x90;
        out[3] = 0x00;
    }
    return out;
}

inline void WriteFixedField(std::vector<uint8_t>& out, size_t offset, size_t length,
                            const std::string& value) {
    const size_t count = value.size() < length ? value.size() : length;
    for (size_t index = 0; index < count; ++index) {
        out[offset + index] = static_cast<uint8_t>(value[index]);
    }
}

inline std::vector<uint8_t> BuildId3v1(const std::string& title, const std::string& artist,
                                       const std::string& album, const std::string& year) {
    std::vector<uint8_t> out(128, 0);
    out[0] = 'T';
    out[1] = 'A';
    out[2] = 'G';
    WriteFixedField(out, 3, 30, title);
    WriteFixedField(out, 33, 30, artist);
    WriteFixedField(out, 63, 30, album);
    WriteFixedField(out, 93, 4, year);
    out[127] = 255;
    return out;
}

inline std::vector<uint8_t> Concat(const std::vector<uint8_t>& first,
                                   const std::vector<uint8_t>& second) {
    std::vector<uint8_t> out = first;
    out.insert(out.end(), second.begin(), second.end());
    return out;
}

// ---------------- M4A / MP4 ----------------

inline std::string M4aCopyrightType(const char* three) {
    std::string type(1, static_cast<char>(0xA9));
    type.append(three, 3);
    return type;
}

inline void AppendAtomBytes(std::vector<uint8_t>& out, const std::string& type,
                            const std::vector<uint8_t>& body) {
    AppendBe32(out, static_cast<uint32_t>(8 + body.size()));
    out.insert(out.end(), type.begin(), type.end());
    out.insert(out.end(), body.begin(), body.end());
}

inline std::vector<uint8_t> MakeAtom(const std::string& type,
                                     const std::vector<uint8_t>& body) {
    std::vector<uint8_t> out;
    AppendAtomBytes(out, type, body);
    return out;
}

inline std::vector<uint8_t> MakeM4aDataAtom(uint32_t dataType,
                                            const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> body;
    AppendBe32(body, dataType);
    AppendBe32(body, 0);
    body.insert(body.end(), payload.begin(), payload.end());
    return MakeAtom("data", body);
}

inline std::vector<uint8_t> MakeM4aTrackItem(uint16_t track, uint16_t total) {
    std::vector<uint8_t> payload;
    AppendBe16(payload, 0);
    AppendBe16(payload, track);
    AppendBe16(payload, total);
    AppendBe16(payload, 0);
    return MakeAtom("trkn", MakeM4aDataAtom(0, payload));
}

inline std::vector<uint8_t> BytesOf(const std::string& text) {
    std::vector<uint8_t> out;
    out.reserve(text.size());
    for (const char value : text) {
        out.push_back(static_cast<uint8_t>(value));
    }
    return out;
}

inline std::vector<uint8_t> MakeM4aCoverItem(const std::vector<uint8_t>& cover) {
    return MakeAtom("covr", MakeM4aDataAtom(13, cover));
}

inline std::vector<uint8_t> MakeM4aMvhd(uint32_t timescale, uint64_t duration,
                                        bool version1) {
    std::vector<uint8_t> body;
    if (version1) {
        body.insert(body.end(), {1, 0, 0, 0});
        AppendBe64(body, 0);
        AppendBe64(body, 0);
        AppendBe32(body, timescale);
        AppendBe64(body, duration);
    } else {
        body.insert(body.end(), {0, 0, 0, 0});
        AppendBe32(body, 0);
        AppendBe32(body, 0);
        AppendBe32(body, timescale);
        AppendBe32(body, static_cast<uint32_t>(duration));
    }
    return MakeAtom("mvhd", body);
}

inline std::vector<uint8_t> BuildM4a(
    uint32_t timescale, uint64_t duration,
    const std::vector<std::pair<std::string, std::string>>& tags, uint32_t trackNumber,
    const std::vector<uint8_t>& cover, bool version1 = false) {
    std::vector<uint8_t> ftypBody = {'M', '4', 'A', ' '};
    AppendBe32(ftypBody, 0);
    ftypBody.insert(ftypBody.end(), {'M', '4', 'A', ' '});
    const std::vector<uint8_t> ftyp = MakeAtom("ftyp", ftypBody);

    std::vector<uint8_t> ilstBody;
    for (const auto& [type, value] : tags) {
        AppendAtomBytes(ilstBody, type, MakeM4aDataAtom(1, BytesOf(value)));
    }
    if (trackNumber > 0) {
        const std::vector<uint8_t> track = MakeM4aTrackItem(
            static_cast<uint16_t>(trackNumber), 12);
        ilstBody.insert(ilstBody.end(), track.begin(), track.end());
    }
    if (!cover.empty()) {
        const std::vector<uint8_t> covr = MakeM4aCoverItem(cover);
        ilstBody.insert(ilstBody.end(), covr.begin(), covr.end());
    }
    const std::vector<uint8_t> ilst = MakeAtom("ilst", ilstBody);
    std::vector<uint8_t> metaBody = {0, 0, 0, 0};
    metaBody.insert(metaBody.end(), ilst.begin(), ilst.end());
    const std::vector<uint8_t> meta = MakeAtom("meta", metaBody);
    const std::vector<uint8_t> udta = MakeAtom("udta", meta);
    std::vector<uint8_t> moovBody = MakeM4aMvhd(timescale, duration, version1);
    moovBody.insert(moovBody.end(), udta.begin(), udta.end());
    const std::vector<uint8_t> moov = MakeAtom("moov", moovBody);
    return Concat(ftyp, moov);
}

// 嵌套 moov：用于验证 atom 深度上限。
inline std::vector<uint8_t> BuildM4aDeepMoov(int depth) {
    std::vector<uint8_t> ftypBody = {'M', '4', 'A', ' '};
    AppendBe32(ftypBody, 0);
    ftypBody.insert(ftypBody.end(), {'M', '4', 'A', ' '});
    std::vector<uint8_t> nested = MakeM4aMvhd(1000, 1000, false);
    for (int index = 0; index < depth; ++index) {
        nested = MakeAtom("moov", nested);
    }
    return Concat(MakeAtom("ftyp", ftypBody), nested);
}

// ---------------- OGG / Opus ----------------

inline std::string Base64Encode(const std::vector<uint8_t>& data) {
    static const char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    for (size_t index = 0; index < data.size(); index += 3) {
        const uint32_t b0 = data[index];
        const uint32_t b1 = index + 1 < data.size() ? data[index + 1] : 0;
        const uint32_t b2 = index + 2 < data.size() ? data[index + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTable[(triple >> 18) & 0x3F]);
        out.push_back(kTable[(triple >> 12) & 0x3F]);
        out.push_back(index + 1 < data.size() ? kTable[(triple >> 6) & 0x3F] : '=');
        out.push_back(index + 2 < data.size() ? kTable[triple & 0x3F] : '=');
    }
    return out;
}

inline std::vector<uint8_t> BuildOggPage(const std::vector<uint8_t>& payload,
                                         uint64_t granule, uint8_t headerType,
                                         uint32_t serial, uint32_t sequence) {
    std::vector<uint8_t> lacing;
    size_t remaining = payload.size();
    while (remaining >= 255) {
        lacing.push_back(255);
        remaining -= 255;
    }
    lacing.push_back(static_cast<uint8_t>(remaining));
    std::vector<uint8_t> out = {'O', 'g', 'g', 'S', 0, headerType};
    AppendLe64(out, granule);
    AppendLe32(out, serial);
    AppendLe32(out, sequence);
    AppendLe32(out, 0);  // checksum 不校验
    out.push_back(static_cast<uint8_t>(lacing.size()));
    out.insert(out.end(), lacing.begin(), lacing.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline std::vector<uint8_t> BuildOggVorbis(
    uint32_t sampleRate, uint8_t channels,
    const std::vector<std::pair<std::string, std::string>>& tags, uint64_t totalSamples) {
    std::vector<uint8_t> id = {0x01, 'v', 'o', 'r', 'b', 'i', 's'};
    AppendLe32(id, 0);
    id.push_back(channels);
    AppendLe32(id, sampleRate);
    AppendLe32(id, 0);
    AppendLe32(id, 128000);
    AppendLe32(id, 0);
    id.push_back(0xB8);
    id.push_back(0x01);
    std::vector<uint8_t> comment = {0x03, 'v', 'o', 'r', 'b', 'i', 's'};
    const std::vector<uint8_t> commentBody = MakeVorbisComment(tags);
    comment.insert(comment.end(), commentBody.begin(), commentBody.end());
    const std::vector<uint8_t> audio = {0x00, 0x01, 0x02, 0x03};

    std::vector<uint8_t> out = BuildOggPage(id, 0, 0x02, 1, 0);
    out = Concat(out, BuildOggPage(comment, 0, 0x00, 1, 1));
    out = Concat(out, BuildOggPage(audio, totalSamples, 0x04, 1, 2));
    return out;
}

inline std::vector<uint8_t> BuildOggOpus(
    uint8_t channels, const std::vector<std::pair<std::string, std::string>>& tags,
    uint64_t totalSamplesAt48k) {
    std::vector<uint8_t> id = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd'};
    id.push_back(1);
    id.push_back(channels);
    AppendLe16(id, 312);
    AppendLe32(id, 48000);
    AppendLe16(id, 0);
    id.push_back(0);
    std::vector<uint8_t> comment = {'O', 'p', 'u', 's', 'T', 'a', 'g', 's'};
    const std::vector<uint8_t> commentBody = MakeVorbisComment(tags);
    comment.insert(comment.end(), commentBody.begin(), commentBody.end());
    const std::vector<uint8_t> audio = {0x00, 0x01, 0x02};

    std::vector<uint8_t> out = BuildOggPage(id, 0, 0x02, 2, 0);
    out = Concat(out, BuildOggPage(comment, 0, 0x00, 2, 1));
    out = Concat(out, BuildOggPage(audio, totalSamplesAt48k, 0x04, 2, 2));
    return out;
}

// ---------------- WAV ----------------

inline void AppendRiffChunk(std::vector<uint8_t>& out, const char* id,
                            const std::vector<uint8_t>& body) {
    out.insert(out.end(), id, id + 4);
    AppendLe32(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    if ((body.size() & 1u) != 0) {
        out.push_back(0);
    }
}

inline std::vector<uint8_t> BuildWav(
    uint32_t sampleRate, uint16_t channels, uint16_t bitsPerSample, uint32_t dataBytes,
    const std::vector<std::pair<std::string, std::string>>& infoTags) {
    const uint16_t blockAlign =
        static_cast<uint16_t>(channels * ((bitsPerSample + 7) / 8));
    const uint32_t byteRate = sampleRate * blockAlign;
    std::vector<uint8_t> fmt;
    AppendLe16(fmt, 1);
    AppendLe16(fmt, channels);
    AppendLe32(fmt, sampleRate);
    AppendLe32(fmt, byteRate);
    AppendLe16(fmt, blockAlign);
    AppendLe16(fmt, bitsPerSample);

    std::vector<uint8_t> chunks;
    AppendRiffChunk(chunks, "fmt ", fmt);
    AppendRiffChunk(chunks, "data", std::vector<uint8_t>(dataBytes, 0));
    if (!infoTags.empty()) {
        std::vector<uint8_t> list = {'I', 'N', 'F', 'O'};
        for (const auto& [id, value] : infoTags) {
            AppendRiffChunk(list, id.c_str(), BytesOf(value));
        }
        AppendRiffChunk(chunks, "LIST", list);
    }
    std::vector<uint8_t> out = {'R', 'I', 'F', 'F'};
    AppendLe32(out, static_cast<uint32_t>(4 + chunks.size()));
    out.insert(out.end(), {'W', 'A', 'V', 'E'});
    out.insert(out.end(), chunks.begin(), chunks.end());
    return out;
}

// ---------------- ASF / WMA ----------------

inline std::vector<uint8_t> Utf16LeRaw(const std::wstring& text) {
    std::vector<uint8_t> out;
    for (const wchar_t value : text) {
        out.push_back(static_cast<uint8_t>(value & 0xFF));
        out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    }
    return out;
}

inline std::vector<uint8_t> Utf16LeWithZero(const std::wstring& text) {
    std::vector<uint8_t> out = Utf16LeRaw(text);
    out.push_back(0);
    out.push_back(0);
    return out;
}

inline std::vector<uint8_t> MakeAsfObject(const uint8_t* guid,
                                          const std::vector<uint8_t>& body) {
    std::vector<uint8_t> out(guid, guid + 16);
    AppendLe64(out, 24 + body.size());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

struct AsfFixtureOptions {
    uint64_t playDuration100ns = 0;
    uint64_t prerollMs = 0;
    uint32_t maxBitrate = 0;
    std::wstring title;
    std::wstring author;
    std::wstring album;
    std::wstring albumArtist;
    std::wstring year;
    std::wstring genre;
    std::wstring trackNumber;
    uint32_t trackNumberDword = 0;
    std::vector<uint8_t> cover;
    uint8_t pictureType = 3;
};

inline void AppendAsfDescriptor(std::vector<uint8_t>& out, const std::wstring& name,
                                uint16_t valueType, const std::vector<uint8_t>& value) {
    const std::vector<uint8_t> nameBytes = Utf16LeWithZero(name);
    AppendLe16(out, static_cast<uint16_t>(nameBytes.size()));
    out.insert(out.end(), nameBytes.begin(), nameBytes.end());
    AppendLe16(out, valueType);
    AppendLe16(out, static_cast<uint16_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

inline std::vector<uint8_t> BuildAsf(const AsfFixtureOptions& options) {
    static const uint8_t kHeaderGuid[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF,
                                            0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62,
                                            0xCE, 0x6C};
    static const uint8_t kFilePropertiesGuid[16] = {
        0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11,
        0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
    static const uint8_t kContentDescriptionGuid[16] = {
        0x33, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11,
        0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
    static const uint8_t kExtendedContentDescriptionGuid[16] = {
        0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11,
        0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50};

    std::vector<uint8_t> children;
    uint32_t objectCount = 0;

    // File Properties（payload 固定 80 字节）
    std::vector<uint8_t> fileProps(16, 0);
    for (size_t index = 0; index < 16; ++index) {
        fileProps[index] = static_cast<uint8_t>(index + 1);
    }
    AppendLe64(fileProps, 0);  // File Size
    AppendLe64(fileProps, 0);  // Creation Date
    AppendLe64(fileProps, 0);  // Data Packets Count
    AppendLe64(fileProps, options.playDuration100ns);
    AppendLe64(fileProps, 0);  // Send Duration
    AppendLe64(fileProps, options.prerollMs);
    AppendLe32(fileProps, 0);  // Flags
    AppendLe32(fileProps, 0);  // Min Packet Size
    AppendLe32(fileProps, 0);  // Max Packet Size
    AppendLe32(fileProps, options.maxBitrate);
    const std::vector<uint8_t> filePropsObject =
        MakeAsfObject(kFilePropertiesGuid, fileProps);
    children.insert(children.end(), filePropsObject.begin(), filePropsObject.end());
    ++objectCount;

    // Content Description
    const std::vector<uint8_t> titleBytes = Utf16LeWithZero(options.title);
    const std::vector<uint8_t> authorBytes = Utf16LeWithZero(options.author);
    std::vector<uint8_t> contentBody;
    AppendLe16(contentBody, static_cast<uint16_t>(titleBytes.size()));
    AppendLe16(contentBody, static_cast<uint16_t>(authorBytes.size()));
    AppendLe16(contentBody, 0);  // Copyright
    AppendLe16(contentBody, 0);  // Description
    AppendLe16(contentBody, 0);  // Rating
    contentBody.insert(contentBody.end(), titleBytes.begin(), titleBytes.end());
    contentBody.insert(contentBody.end(), authorBytes.begin(), authorBytes.end());
    const std::vector<uint8_t> contentObject =
        MakeAsfObject(kContentDescriptionGuid, contentBody);
    children.insert(children.end(), contentObject.begin(), contentObject.end());
    ++objectCount;

    // Extended Content Description
    std::vector<uint8_t> descriptors;
    uint16_t descriptorCount = 0;
    const auto addString = [&descriptors, &descriptorCount](const wchar_t* name,
                                                             const std::wstring& value) {
        AppendAsfDescriptor(descriptors, name, 0, Utf16LeWithZero(value));
        ++descriptorCount;
    };
    if (!options.album.empty()) {
        addString(L"WM/AlbumTitle", options.album);
    }
    if (!options.albumArtist.empty()) {
        addString(L"WM/AlbumArtist", options.albumArtist);
    }
    if (!options.year.empty()) {
        addString(L"WM/Year", options.year);
    }
    if (!options.genre.empty()) {
        addString(L"WM/Genre", options.genre);
    }
    if (options.trackNumberDword != 0) {
        std::vector<uint8_t> dword;
        AppendLe32(dword, options.trackNumberDword);
        AppendAsfDescriptor(descriptors, L"WM/TrackNumber", 3, dword);
        ++descriptorCount;
    } else if (!options.trackNumber.empty()) {
        addString(L"WM/TrackNumber", options.trackNumber);
    }
    if (!options.cover.empty()) {
        std::vector<uint8_t> picture;
        picture.push_back(options.pictureType);
        AppendLe32(picture, static_cast<uint32_t>(options.cover.size()));
        const std::vector<uint8_t> mime = Utf16LeWithZero(L"image/jpeg");
        picture.insert(picture.end(), mime.begin(), mime.end());
        picture.push_back(0);
        picture.push_back(0);  // description 空串
        picture.insert(picture.end(), options.cover.begin(), options.cover.end());
        AppendAsfDescriptor(descriptors, L"WM/Picture", 1, picture);
        ++descriptorCount;
    }
    if (descriptorCount > 0) {
        std::vector<uint8_t> extendedBody;
        AppendLe16(extendedBody, descriptorCount);
        extendedBody.insert(extendedBody.end(), descriptors.begin(), descriptors.end());
        const std::vector<uint8_t> extendedObject =
            MakeAsfObject(kExtendedContentDescriptionGuid, extendedBody);
        children.insert(children.end(), extendedObject.begin(), extendedObject.end());
        ++objectCount;
    }

    std::vector<uint8_t> out(kHeaderGuid, kHeaderGuid + 16);
    AppendLe64(out, 30 + children.size());
    AppendLe32(out, objectCount);
    out.push_back(0x01);
    out.push_back(0x02);
    out.insert(out.end(), children.begin(), children.end());
    return out;
}

}  // namespace audio_fixture
