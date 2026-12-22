#include "domain/audio/tags/m4a_tags.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace mediapeek::tags {
namespace {

constexpr int kMaxAtomDepth = 8;
constexpr size_t kMaxAtomCount = 4096;
constexpr uint64_t kMaxTextAtomBytes = 64 * 1024;

constexpr uint8_t kTypeNam[4] = {0xA9, 'n', 'a', 'm'};
constexpr uint8_t kTypeArt[4] = {0xA9, 'A', 'R', 'T'};
constexpr uint8_t kTypeAlb[4] = {0xA9, 'a', 'l', 'b'};
constexpr uint8_t kTypeDay[4] = {0xA9, 'd', 'a', 'y'};
constexpr uint8_t kTypeGen[4] = {0xA9, 'g', 'e', 'n'};
constexpr uint8_t kTypeTrkn[4] = {'t', 'r', 'k', 'n'};
constexpr uint8_t kTypeAart[4] = {'a', 'A', 'R', 'T'};

enum class AtomContext {
    Root,
    Moov,
    Udta,
    Meta,
    Ilst,
    TagItem,
};

struct AtomHeader {
    uint64_t size = 0;
    size_t headerSize = 8;
    uint8_t type[4]{};
};

struct M4aContext {
    FileReader& file;
    TagReadResult& result;
    size_t atomCount = 0;
    bool sawMoov = false;
    uint8_t currentTagType[4]{};
    std::wstring error;
};

bool TypeEquals(const uint8_t* type, const uint8_t* name) {
    return std::memcmp(type, name, 4) == 0;
}

bool ReadAtomHeader(FileReader& file, uint64_t offset, uint64_t parentEnd, AtomHeader& out) {
    if (offset > parentEnd || parentEnd - offset < 8) {
        return false;
    }
    uint8_t header[16]{};
    if (!file.ReadAt(offset, header, 8)) {
        return false;
    }
    uint32_t size32 = ReadBe32(header);
    out.headerSize = 8;
    std::memcpy(out.type, header + 4, 4);
    if (size32 == 1) {
        if (parentEnd - offset < 16 || !file.ReadAt(offset, header, 16)) {
            return false;
        }
        out.size = ReadBe64(header + 8);
        out.headerSize = 16;
        if (out.size < 16) {
            return false;
        }
    } else if (size32 == 0) {
        out.size = parentEnd - offset;
        if (out.size < 8) {
            return false;
        }
    } else {
        out.size = size32;
        if (out.size < 8) {
            return false;
        }
    }
    return out.size <= parentEnd - offset;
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

bool ParseMvhd(FileReader& file, uint64_t bodyOffset, uint64_t bodySize,
               TagReadResult& result) {
    if (bodySize < 20) {
        return false;
    }
    uint8_t head[4]{};
    if (!file.ReadAt(bodyOffset, head, sizeof(head))) {
        return false;
    }
    const uint8_t version = head[0];
    uint32_t timescale = 0;
    uint64_t duration = 0;
    if (version == 1) {
        if (bodySize < 32) {
            return false;
        }
        uint8_t body[32]{};
        if (!file.ReadAt(bodyOffset, body, sizeof(body))) {
            return false;
        }
        timescale = ReadBe32(body + 20);
        duration = ReadBe64(body + 24);
    } else {
        uint8_t body[20]{};
        if (!file.ReadAt(bodyOffset, body, sizeof(body))) {
            return false;
        }
        timescale = ReadBe32(body + 12);
        duration = ReadBe32(body + 16);
    }
    if (timescale > 0 && duration > 0) {
        result.durationSeconds =
            static_cast<double>(duration) / static_cast<double>(timescale);
    }
    return true;
}

bool ParseTagData(M4aContext& ctx, uint64_t bodyOffset, uint64_t bodySize) {
    if (bodySize < 8) {
        return false;
    }
    uint8_t head[8]{};
    if (!ctx.file.ReadAt(bodyOffset, head, sizeof(head))) {
        return false;
    }
    const uint32_t dataType = ReadBe32(head);
    const uint64_t payloadOffset = bodyOffset + 8;
    const uint64_t payloadSize = bodySize - 8;
    if (payloadSize == 0) {
        return true;
    }
    const uint8_t* type = ctx.currentTagType;
    if (TypeEquals(type, kTypeTrkn)) {
        if (dataType != 0 && dataType != 1) {
            return true;
        }
        if (payloadSize < 8) {
            return true;
        }
        uint8_t payload[8]{};
        if (!ctx.file.ReadAt(payloadOffset, payload, sizeof(payload))) {
            return true;
        }
        if (ctx.result.tags.trackNumber == 0) {
            ctx.result.tags.trackNumber = ReadBe16(payload + 2);
        }
        return true;
    }
    if (TypeEquals(type, kTypeNam) || TypeEquals(type, kTypeArt) ||
        TypeEquals(type, kTypeAlb) || TypeEquals(type, kTypeDay) ||
        TypeEquals(type, kTypeGen) || TypeEquals(type, kTypeAart)) {
        if (dataType != 0 && dataType != 1 && dataType != 2) {
            return true;
        }
        if (payloadSize > kMaxTextAtomBytes) {
            return true;
        }
        std::vector<uint8_t> payload;
        if (!ctx.file.ReadAt(payloadOffset, payload, static_cast<size_t>(payloadSize))) {
            return false;
        }
        const std::string_view view(reinterpret_cast<const char*>(payload.data()),
                                    payload.size());
        std::wstring text = dataType == 2 ? DecodeUtf16(view, true) : DecodeUtf8(view);
        text = SanitizeText(std::move(text));
        if (text.empty()) {
            return true;
        }
        if (TypeEquals(type, kTypeNam)) {
            if (ctx.result.tags.title.empty()) {
                ctx.result.tags.title = text;
            }
        } else if (TypeEquals(type, kTypeArt)) {
            AppendArtist(ctx.result.tags.artist, text);
        } else if (TypeEquals(type, kTypeAlb)) {
            if (ctx.result.tags.album.empty()) {
                ctx.result.tags.album = text;
            }
        } else if (TypeEquals(type, kTypeDay)) {
            if (ctx.result.tags.year.empty()) {
                ctx.result.tags.year = NormalizeYear(text);
            }
        } else if (TypeEquals(type, kTypeGen)) {
            if (ctx.result.tags.genre.empty()) {
                ctx.result.tags.genre = text;
            }
        } else if (TypeEquals(type, kTypeAart)) {
            if (ctx.result.tags.albumArtist.empty()) {
                ctx.result.tags.albumArtist = text;
            }
        }
    }
    return true;
}

bool ParseCovrData(M4aContext& ctx, uint64_t bodyOffset, uint64_t bodySize) {
    if (bodySize < 8) {
        return false;
    }
    uint8_t head[8]{};
    if (!ctx.file.ReadAt(bodyOffset, head, sizeof(head))) {
        return false;
    }
    const uint32_t dataType = ReadBe32(head);
    if (dataType != 0 && dataType != 13 && dataType != 14) {
        return true;
    }
    const uint64_t payloadOffset = bodyOffset + 8;
    const uint64_t payloadSize = bodySize - 8;
    if (!ctx.result.coverBytes.empty() || payloadSize == 0 ||
        payloadSize > kMaxCoverBytes) {
        return true;
    }
    std::vector<uint8_t> cover;
    if (!ctx.file.ReadAt(payloadOffset, cover, static_cast<size_t>(payloadSize))) {
        return false;
    }
    ctx.result.coverBytes = std::move(cover);
    return true;
}

bool ProcessAtoms(M4aContext& ctx, uint64_t start, uint64_t end, int depth,
                  AtomContext context) {
    if (depth > kMaxAtomDepth) {
        ctx.error = L"atom 深度超限";
        return false;
    }
    uint64_t offset = start;
    while (offset < end) {
        if (end - offset < 8) {
            break;
        }
        AtomHeader atom;
        if (!ReadAtomHeader(ctx.file, offset, end, atom)) {
            ctx.error = L"atom 头非法";
            return false;
        }
        ++ctx.atomCount;
        if (ctx.atomCount > kMaxAtomCount) {
            ctx.error = L"atom 数量超限";
            return false;
        }
        const uint64_t bodyOffset = offset + atom.headerSize;
        const uint64_t bodySize = atom.size - atom.headerSize;
        const uint64_t atomEnd = offset + atom.size;

        switch (context) {
            case AtomContext::Root:
                if (TypeEquals(atom.type, reinterpret_cast<const uint8_t*>("moov"))) {
                    ctx.sawMoov = true;
                    if (!ProcessAtoms(ctx, bodyOffset, atomEnd, depth + 1,
                                      AtomContext::Moov)) {
                        return false;
                    }
                }
                break;
            case AtomContext::Moov:
                if (TypeEquals(atom.type, reinterpret_cast<const uint8_t*>("moov"))) {
                    ctx.error = L"嵌套 moov";
                    return false;
                }
                if (TypeEquals(atom.type, reinterpret_cast<const uint8_t*>("mvhd"))) {
                    if (!ParseMvhd(ctx.file, bodyOffset, bodySize, ctx.result)) {
                        ctx.error = L"mvhd 解析失败";
                        return false;
                    }
                } else if (TypeEquals(atom.type,
                                      reinterpret_cast<const uint8_t*>("udta"))) {
                    if (!ProcessAtoms(ctx, bodyOffset, atomEnd, depth + 1,
                                      AtomContext::Udta)) {
                        return false;
                    }
                } else if (TypeEquals(atom.type,
                                      reinterpret_cast<const uint8_t*>("meta"))) {
                    if (bodySize < 4) {
                        ctx.error = L"meta 过短";
                        return false;
                    }
                    if (!ProcessAtoms(ctx, bodyOffset + 4, atomEnd, depth + 1,
                                      AtomContext::Meta)) {
                        return false;
                    }
                }
                break;
            case AtomContext::Udta:
                if (TypeEquals(atom.type, reinterpret_cast<const uint8_t*>("meta"))) {
                    if (bodySize < 4) {
                        ctx.error = L"meta 过短";
                        return false;
                    }
                    if (!ProcessAtoms(ctx, bodyOffset + 4, atomEnd, depth + 1,
                                      AtomContext::Meta)) {
                        return false;
                    }
                }
                break;
            case AtomContext::Meta:
                if (TypeEquals(atom.type, reinterpret_cast<const uint8_t*>("ilst"))) {
                    if (!ProcessAtoms(ctx, bodyOffset, atomEnd, depth + 1,
                                      AtomContext::Ilst)) {
                        return false;
                    }
                }
                break;
            case AtomContext::Ilst:
                std::memcpy(ctx.currentTagType, atom.type, 4);
                if (!ProcessAtoms(ctx, bodyOffset, atomEnd, depth + 1,
                                  AtomContext::TagItem)) {
                    return false;
                }
                break;
            case AtomContext::TagItem:
                if (TypeEquals(atom.type, reinterpret_cast<const uint8_t*>("data"))) {
                    const bool covr =
                        TypeEquals(ctx.currentTagType,
                                   reinterpret_cast<const uint8_t*>("covr"));
                    if (!(covr ? ParseCovrData(ctx, bodyOffset, bodySize)
                               : ParseTagData(ctx, bodyOffset, bodySize))) {
                        ctx.error = L"data atom 解析失败";
                        return false;
                    }
                }
                break;
        }
        offset = atomEnd;
    }
    return true;
}

}  // namespace

TagReadResult ReadM4aTags(FileReader& file) {
    TagReadResult result;
    if (file.size() < 16) {
        result.error = L"文件过短";
        return result;
    }
    M4aContext ctx{file, result};
    if (!ProcessAtoms(ctx, 0, file.size(), 0, AtomContext::Root)) {
        result.error = ctx.error.empty() ? L"MP4 atom 解析失败" : ctx.error;
        result.ok = false;
        return result;
    }
    if (!ctx.sawMoov) {
        result.error = L"未找到 moov";
        result.ok = false;
        return result;
    }
    result.ok = true;
    return result;
}

}  // namespace mediapeek::tags
