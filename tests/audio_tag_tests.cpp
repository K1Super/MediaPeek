#include <windows.h>

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

#include "domain/audio/tags/tag_reader.h"
#include "audio_fixture_builder.h"

namespace {

int failures = 0;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::printf("FAILED: %s\n", message);
        ++failures;
    }
}

bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& bytes) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    bool ok = true;
    if (!bytes.empty()) {
        ok = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written,
                       nullptr) != FALSE &&
             written == bytes.size();
    }
    CloseHandle(handle);
    return ok;
}

std::wstring MakeFixture(const std::wstring& directory, const wchar_t* name,
                         const std::vector<uint8_t>& bytes,
                         std::vector<std::wstring>& created) {
    const std::wstring path = directory + L"\\" + name;
    Check(WriteBytes(path, bytes), "write fixture");
    created.push_back(path);
    return path;
}

void TestFlacBasic(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> cover = {0x11, 0x22, 0x33};
    const std::vector<uint8_t> bytes = audio_fixture::BuildFlac(
        44100, 2, 16, 441000,
        {{"TITLE", "夜曲"},
         {"ARTIST", "A"},
         {"ARTIST", "B"},
         {"ALBUM", "Album"},
         {"DATE", "2021-05-01"},
         {"TRACKNUMBER", "03/12"}},
        cover);
    const std::wstring path = MakeFixture(directory, L"audio_flac_basic.flac", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "flac basic ok");
    Check(result.tags.title == L"夜曲", "flac title");
    Check(result.tags.artist == L"A / B", "flac artist join");
    Check(result.tags.album == L"Album", "flac album");
    Check(result.tags.year == L"2021", "flac year normalized");
    Check(result.tags.trackNumber == 3, "flac track number");
    Check(std::abs(result.durationSeconds - 10.0) < 0.001, "flac duration");
    Check(result.codec.sampleRate == 44100 && result.codec.channels == 2 &&
              result.codec.bitsPerSample == 16 && result.codec.lossless,
          "flac codec info");
    Check(result.coverBytes == cover, "flac cover bytes");
}

void TestFlacFailures(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> huge = audio_fixture::BuildFlacWithHugeBlock();
    const std::wstring hugePath =
        MakeFixture(directory, L"audio_flac_huge.flac", huge, created);
    const mediapeek::TagReadResult hugeResult = mediapeek::ReadAudioTags(hugePath);
    Check(!hugeResult.ok, "flac huge block rejected");

    std::vector<uint8_t> truncated = audio_fixture::BuildFlac(
        44100, 2, 16, 44100, {{"TITLE", "x"}}, {});
    truncated.resize(6);
    const std::wstring truncatedPath =
        MakeFixture(directory, L"audio_flac_truncated.flac", truncated, created);
    Check(!mediapeek::ReadAudioTags(truncatedPath).ok, "flac truncated rejected");

    std::vector<uint8_t> badMagic = audio_fixture::BuildFlac(44100, 2, 16, 44100, {}, {});
    badMagic[0] = 'X';
    const std::wstring badMagicPath =
        MakeFixture(directory, L"audio_flac_magic.flac", badMagic, created);
    Check(!mediapeek::ReadAudioTags(badMagicPath).ok, "flac bad magic rejected");
}

void TestFlacSanitize(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> bytes = audio_fixture::BuildFlac(
        48000, 1, 24, 48000, {{"TITLE", "  A \x01  B  "}, {"GENRE", "Rock"}}, {});
    const std::wstring path =
        MakeFixture(directory, L"audio_flac_sanitize.flac", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "flac sanitize ok");
    Check(result.tags.title == L"A B", "flac sanitize text");
    Check(result.tags.genre == L"Rock", "flac genre");
    Check(result.coverBytes.empty(), "flac absent cover empty");
}

void TestMp3V23(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> cover = {0xDE, 0xAD, 0xBE, 0xEF};
    std::vector<std::vector<uint8_t>> frames;
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TIT2", audio_fixture::TextPayload(1, audio_fixture::Utf16LeWithBom(L"夜曲"))));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TPE1", audio_fixture::TextPayload(0, "Artist")));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TPE1", audio_fixture::TextPayload(0, "Guest")));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TALB", audio_fixture::TextPayload(0, "Album")));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TYER", audio_fixture::TextPayload(0, "2020")));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TRCK", audio_fixture::TextPayload(0, "3/10")));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "APIC", audio_fixture::ApicPayload(0, 3, cover)));
    const std::vector<uint8_t> bytes = audio_fixture::Concat(
        audio_fixture::BuildId3v2(3, frames),
        audio_fixture::MakeMpegFrameWithXing(100));
    const std::wstring path = MakeFixture(directory, L"audio_mp3_v23.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 v2.3 ok");
    Check(result.tags.title == L"夜曲", "mp3 v2.3 utf16 title");
    Check(result.tags.artist == L"Artist / Guest", "mp3 v2.3 artist join");
    Check(result.tags.album == L"Album", "mp3 v2.3 album");
    Check(result.tags.year == L"2020", "mp3 v2.3 year");
    Check(result.tags.trackNumber == 3, "mp3 v2.3 track");
    Check(result.coverBytes == cover, "mp3 v2.3 cover");
    Check(std::abs(result.durationSeconds - 100.0 * 1152.0 / 44100.0) < 0.001,
          "mp3 xing duration");
    Check(result.codec.sampleRate == 44100 && result.codec.channels == 2 &&
              result.codec.bitrateKbps == 128,
          "mp3 codec info");
}

void TestMp3V24LongFrame(const std::wstring& directory,
                         std::vector<std::wstring>& created) {
    const std::string longTitle(200, 'A');
    std::vector<std::vector<uint8_t>> frames;
    frames.push_back(audio_fixture::MakeId3Frame(
        4, "TIT2", audio_fixture::TextPayload(3, longTitle)));
    const std::vector<uint8_t> bytes = audio_fixture::Concat(
        audio_fixture::BuildId3v2(4, frames), audio_fixture::MakeMpegFrameWithXing(10));
    const std::wstring path = MakeFixture(directory, L"audio_mp3_v24.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 v2.4 ok");
    Check(result.tags.title == std::wstring(200, L'A'), "mp3 v2.4 syncsafe frame size");
}

void TestMp3V22(const std::wstring& directory, std::vector<std::wstring>& created) {
    std::vector<std::vector<uint8_t>> frames;
    frames.push_back(audio_fixture::MakeId3Frame(
        2, "TT2", audio_fixture::TextPayload(0, "Old Title")));
    frames.push_back(audio_fixture::MakeId3Frame(
        2, "TP1", audio_fixture::TextPayload(0, "Old Artist")));
    frames.push_back(audio_fixture::MakeId3Frame(
        2, "TAL", audio_fixture::TextPayload(0, "Old Album")));
    const std::vector<uint8_t> bytes = audio_fixture::Concat(
        audio_fixture::BuildId3v2(2, frames), audio_fixture::MakeMpegFrameWithXing(20));
    const std::wstring path = MakeFixture(directory, L"audio_mp3_v22.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 v2.2 ok");
    Check(result.tags.title == L"Old Title", "mp3 v2.2 title");
    Check(result.tags.artist == L"Old Artist", "mp3 v2.2 artist");
    Check(result.tags.album == L"Old Album", "mp3 v2.2 album");
}

void TestMp3Unsynchronisation(const std::wstring& directory,
                              std::vector<std::wstring>& created) {
    std::vector<std::vector<uint8_t>> frames;
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TIT2", {0x00, 'X', 0xFF, 0x00, 'Y'}));
    frames.push_back(audio_fixture::MakeId3Frame(
        3, "TPE1", audio_fixture::TextPayload(0, "Artist")));
    const std::vector<uint8_t> body = audio_fixture::BuildId3v2Body(frames);
    const std::vector<uint8_t> tag =
        audio_fixture::BuildId3v2Raw(3, 0x80, audio_fixture::Unsynchronise(body));
    const std::vector<uint8_t> bytes =
        audio_fixture::Concat(tag, audio_fixture::MakeMpegFrameWithXing(10));
    const std::wstring path =
        MakeFixture(directory, L"audio_mp3_unsync.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 unsync ok");
    Check(result.tags.artist == L"Artist", "mp3 unsync following frame parsed");
    Check(!result.tags.title.empty(), "mp3 unsync title parsed");
}

void TestMp3V24FrameUnsynchronisation(const std::wstring& directory,
                                      std::vector<std::wstring>& created) {
    const std::vector<uint8_t> rawArtist = {0x00, 'A', 0xFF, 0x00, 'B'};
    std::vector<std::vector<uint8_t>> frames;
    frames.push_back(audio_fixture::MakeId3Frame(
        4, "TPE1", audio_fixture::Unsynchronise(rawArtist), 0x0002));
    frames.push_back(audio_fixture::MakeId3Frame(
        4, "TALB", audio_fixture::TextPayload(0, "Album")));
    const std::vector<uint8_t> bytes = audio_fixture::Concat(
        audio_fixture::BuildId3v2(4, frames), audio_fixture::MakeMpegFrameWithXing(10));
    const std::wstring path =
        MakeFixture(directory, L"audio_mp3_frame_unsync.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 frame unsync ok");
    Check(result.tags.artist == L"A\u00FF / B", "mp3 frame unsync multi value rejoined");
    Check(result.tags.album == L"Album", "mp3 frame unsync following frame parsed");
}

void TestMp3V24DliAndMultiValue(const std::wstring& directory,
                                std::vector<std::wstring>& created) {
    const std::vector<uint8_t> titleData = audio_fixture::TextPayload(0, "DLI Title");
    std::vector<uint8_t> dliPayload;
    audio_fixture::AppendSyncSafe32(dliPayload, static_cast<uint32_t>(titleData.size()));
    dliPayload.insert(dliPayload.end(), titleData.begin(), titleData.end());

    std::vector<std::vector<uint8_t>> frames;
    frames.push_back(audio_fixture::MakeId3Frame(4, "TIT2", dliPayload, 0x0001));
    frames.push_back(audio_fixture::MakeId3Frame(
        4, "TPE1", {0x00, 'A', 0x00, 'B'}));
    const std::vector<uint8_t> bytes = audio_fixture::Concat(
        audio_fixture::BuildId3v2(4, frames), audio_fixture::MakeMpegFrameWithXing(10));
    const std::wstring path =
        MakeFixture(directory, L"audio_mp3_dli.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 dli ok");
    Check(result.tags.title == L"DLI Title", "mp3 dli skips length prefix");
    Check(result.tags.artist == L"A / B", "mp3 multi value artist joined");
}

void TestMp3Id3v1AndCbr(const std::wstring& directory,
                        std::vector<std::wstring>& created) {
    std::vector<uint8_t> bytes = audio_fixture::MakeMpegCbrBytes(100000);
    const std::vector<uint8_t> v1 =
        audio_fixture::BuildId3v1("Legacy Title", "Legacy Artist", "Legacy Album", "1999");
    bytes.insert(bytes.end(), v1.begin(), v1.end());
    const std::wstring path = MakeFixture(directory, L"audio_mp3_v1.mp3", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "mp3 id3v1 ok");
    Check(result.tags.title == L"Legacy Title", "mp3 id3v1 title");
    Check(result.tags.artist == L"Legacy Artist", "mp3 id3v1 artist");
    Check(result.tags.album == L"Legacy Album", "mp3 id3v1 album");
    Check(result.tags.year == L"1999", "mp3 id3v1 year");
    Check(result.durationSeconds > 6.2 && result.durationSeconds < 6.3,
          "mp3 cbr fallback duration");
}

void TestUnsupportedAndMissing(const std::wstring& directory,
                               std::vector<std::wstring>& created) {
    const std::wstring textPath =
        MakeFixture(directory, L"audio_unsupported.txt", {'a', 'b', 'c'}, created);
    Check(!mediapeek::ReadAudioTags(textPath).ok, "unsupported extension rejected");
    Check(!mediapeek::ReadAudioTags(directory + L"\\audio_missing.flac").ok,
          "missing file rejected");
}

void TestM4aBasic(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> cover = {0xAA, 0xBB, 0xCC, 0xDD};
    const std::vector<std::pair<std::string, std::string>> tags = {
        {audio_fixture::M4aCopyrightType("nam"), "夜曲"},
        {audio_fixture::M4aCopyrightType("ART"), "Artist A"},
        {audio_fixture::M4aCopyrightType("ART"), "Artist B"},
        {audio_fixture::M4aCopyrightType("alb"), "Album"},
        {audio_fixture::M4aCopyrightType("day"), "2021-05-01"},
        {audio_fixture::M4aCopyrightType("gen"), "Pop"},
        {"aART", "Album Artist"},
    };
    const std::vector<uint8_t> bytes =
        audio_fixture::BuildM4a(44100, 441000, tags, 3, cover);
    const std::wstring path =
        MakeFixture(directory, L"audio_m4a_basic.m4a", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "m4a basic ok");
    Check(result.tags.title == L"夜曲", "m4a title");
    Check(result.tags.artist == L"Artist A / Artist B", "m4a artist join");
    Check(result.tags.album == L"Album", "m4a album");
    Check(result.tags.year == L"2021", "m4a year normalized");
    Check(result.tags.genre == L"Pop", "m4a genre");
    Check(result.tags.albumArtist == L"Album Artist", "m4a album artist");
    Check(result.tags.trackNumber == 3, "m4a track number");
    Check(std::abs(result.durationSeconds - 10.0) < 0.001, "m4a duration");
    Check(result.coverBytes == cover, "m4a cover bytes");

    const std::vector<uint8_t> v1 =
        audio_fixture::BuildM4a(48000, 48000ull * 7, {}, 0, {}, true);
    const std::wstring v1Path =
        MakeFixture(directory, L"audio_m4a_mvhd_v1.m4a", v1, created);
    const mediapeek::TagReadResult v1Result = mediapeek::ReadAudioTags(v1Path);
    Check(v1Result.ok, "m4a mvhd v1 ok");
    Check(std::abs(v1Result.durationSeconds - 7.0) < 0.001, "m4a mvhd v1 duration");
}

void TestM4aFailures(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> deep = audio_fixture::BuildM4aDeepMoov(12);
    const std::wstring deepPath =
        MakeFixture(directory, L"audio_m4a_deep.m4a", deep, created);
    Check(!mediapeek::ReadAudioTags(deepPath).ok, "m4a deep nesting rejected");

    const std::vector<uint8_t> normal =
        audio_fixture::BuildM4a(44100, 44100, {}, 0, {});
    std::vector<uint8_t> truncated = normal;
    truncated.resize(normal.size() / 2);
    const std::wstring truncatedPath =
        MakeFixture(directory, L"audio_m4a_truncated.m4a", truncated, created);
    Check(!mediapeek::ReadAudioTags(truncatedPath).ok, "m4a truncated rejected");

    // ftyp（20 字节）+ 声明 0x7FFFFFFF 字节但文件已结束的 moov 头。
    std::vector<uint8_t> huge = {
        0x00, 0x00, 0x00, 0x14, 'f', 't', 'y', 'p', 'M', '4', 'A', ' ',
        0x00, 0x00, 0x00, 0x00, 'M', '4', 'A', ' ', 0x7F, 0xFF, 0xFF,
        0xFF, 'm', 'o', 'o', 'v'};
    const std::wstring hugePath =
        MakeFixture(directory, L"audio_m4a_huge.m4a", huge, created);
    Check(!mediapeek::ReadAudioTags(hugePath).ok, "m4a huge atom rejected");
}

void TestOggVorbis(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> cover = {0x01, 0x02, 0x03, 0x04};
    const std::string picture =
        audio_fixture::Base64Encode(audio_fixture::MakeFlacPicture(3, cover));
    const std::vector<std::pair<std::string, std::string>> tags = {
        {"TITLE", "夜曲"},
        {"ARTIST", "A"},
        {"ARTIST", "B"},
        {"ALBUM", "Album"},
        {"ALBUMARTIST", "AA"},
        {"GENRE", "Rock"},
        {"DATE", "2020"},
        {"TRACKNUMBER", "7/12"},
        {"METADATA_BLOCK_PICTURE", picture},
    };
    const std::vector<uint8_t> bytes =
        audio_fixture::BuildOggVorbis(44100, 2, tags, 44100ull * 3);
    const std::wstring path =
        MakeFixture(directory, L"audio_ogg_vorbis.ogg", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "ogg vorbis ok");
    Check(result.tags.title == L"夜曲", "ogg title");
    Check(result.tags.artist == L"A / B", "ogg artist join");
    Check(result.tags.album == L"Album", "ogg album");
    Check(result.tags.albumArtist == L"AA", "ogg album artist");
    Check(result.tags.genre == L"Rock", "ogg genre");
    Check(result.tags.year == L"2020", "ogg year");
    Check(result.tags.trackNumber == 7, "ogg track number");
    Check(result.codec.sampleRate == 44100 && result.codec.channels == 2 &&
              !result.codec.lossless,
          "ogg codec info");
    Check(std::abs(result.durationSeconds - 3.0) < 0.001, "ogg duration");
    Check(result.coverBytes == cover, "ogg picture bytes");

    // 非正封面在前、正封面在后时优先正封面。
    const std::vector<uint8_t> backCover = {0x99, 0x98};
    const std::vector<uint8_t> frontCover = {0x77, 0x76, 0x75};
    const std::vector<std::pair<std::string, std::string>> multiPictureTags = {
        {"TITLE", "Pic"},
        {"METADATA_BLOCK_PICTURE",
         audio_fixture::Base64Encode(audio_fixture::MakeFlacPicture(0, backCover))},
        {"METADATA_BLOCK_PICTURE",
         audio_fixture::Base64Encode(audio_fixture::MakeFlacPicture(3, frontCover))},
    };
    const std::vector<uint8_t> multiBytes =
        audio_fixture::BuildOggVorbis(48000, 1, multiPictureTags, 48000);
    const std::wstring multiPath =
        MakeFixture(directory, L"audio_ogg_front_cover.ogg", multiBytes, created);
    const mediapeek::TagReadResult multiResult = mediapeek::ReadAudioTags(multiPath);
    Check(multiResult.ok, "ogg multi picture ok");
    Check(multiResult.coverBytes == frontCover, "ogg prefers front cover");

    // 非法 base64 不影响其他字段。
    const std::vector<std::pair<std::string, std::string>> badPictureTags = {
        {"TITLE", "BadPic"},
        {"METADATA_BLOCK_PICTURE", "!!!!"},
    };
    const std::vector<uint8_t> badBytes =
        audio_fixture::BuildOggVorbis(44100, 2, badPictureTags, 44100);
    const std::wstring badPath =
        MakeFixture(directory, L"audio_ogg_bad_picture.ogg", badBytes, created);
    const mediapeek::TagReadResult badResult = mediapeek::ReadAudioTags(badPath);
    Check(badResult.ok && badResult.tags.title == L"BadPic", "ogg bad base64 ignored");
    Check(badResult.coverBytes.empty(), "ogg bad base64 no cover");
}

void TestOggOpus(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> cover = {0x42, 0x43, 0x44};
    const std::string picture =
        audio_fixture::Base64Encode(audio_fixture::MakeFlacPicture(3, cover));
    const std::vector<std::pair<std::string, std::string>> tags = {
        {"TITLE", "Opus Track"},
        {"ARTIST", "Opus Artist"},
        {"ALBUM", "Opus Album"},
        {"METADATA_BLOCK_PICTURE", picture},
    };
    const std::vector<uint8_t> bytes =
        audio_fixture::BuildOggOpus(1, tags, 96000);
    const std::wstring path =
        MakeFixture(directory, L"audio_ogg_opus.opus", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "opus ok");
    Check(result.tags.title == L"Opus Track", "opus title");
    Check(result.tags.artist == L"Opus Artist", "opus artist");
    Check(result.tags.album == L"Opus Album", "opus album");
    Check(result.codec.sampleRate == 48000 && result.codec.channels == 1,
          "opus codec info");
    Check(std::abs(result.durationSeconds - 2.0) < 0.001, "opus duration");
    Check(result.coverBytes == cover, "opus picture bytes");
}

void TestOggFailures(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<std::pair<std::string, std::string>> tags = {{"TITLE", "T"}};
    const std::vector<uint8_t> bytes =
        audio_fixture::BuildOggVorbis(44100, 2, tags, 44100ull * 2);
    std::vector<uint8_t> truncated = bytes;
    truncated.resize(truncated.size() - 10);  // 尾页被截断
    const std::wstring truncatedPath =
        MakeFixture(directory, L"audio_ogg_truncated_page.ogg", truncated, created);
    const mediapeek::TagReadResult truncatedResult =
        mediapeek::ReadAudioTags(truncatedPath);
    Check(truncatedResult.ok, "ogg truncated tail page still ok");
    Check(truncatedResult.tags.title == L"T", "ogg truncated tail keeps tags");
    Check(truncatedResult.durationSeconds == 0.0,
          "ogg truncated tail page ignored");

    std::vector<uint8_t> badMagic = bytes;
    badMagic[0] = 'X';
    const std::wstring badMagicPath =
        MakeFixture(directory, L"audio_ogg_bad_magic.ogg", badMagic, created);
    Check(!mediapeek::ReadAudioTags(badMagicPath).ok, "ogg bad magic rejected");

    // 截断在注释页中间：识别包仍在，标签缺失但不崩溃。
    std::vector<uint8_t> cutComment = bytes;
    cutComment.resize(bytes.size() - 40);
    const std::wstring cutPath =
        MakeFixture(directory, L"audio_ogg_cut_comment.ogg", cutComment, created);
    const mediapeek::TagReadResult cutResult = mediapeek::ReadAudioTags(cutPath);
    Check(cutResult.ok, "ogg truncated comment page ok");
    Check(cutResult.tags.title.empty(), "ogg truncated comment loses tags");
}

void TestWavBasic(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<std::pair<std::string, std::string>> infoTags = {
        {"INAM", "Wav Title"},
        {"IART", "Wav Artist"},
        {"IPRD", "Wav Album"},
        {"ICRD", "2022-03-04"},
        {"IGNR", "Jazz"},
    };
    const std::vector<uint8_t> bytes =
        audio_fixture::BuildWav(8000, 1, 16, 16000, infoTags);
    const std::wstring path =
        MakeFixture(directory, L"audio_wav_basic.wav", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "wav basic ok");
    Check(result.tags.title == L"Wav Title", "wav title");
    Check(result.tags.artist == L"Wav Artist", "wav artist");
    Check(result.tags.album == L"Wav Album", "wav album");
    Check(result.tags.year == L"2022", "wav year normalized");
    Check(result.tags.genre == L"Jazz", "wav genre");
    Check(result.codec.sampleRate == 8000 && result.codec.channels == 1 &&
              result.codec.bitsPerSample == 16 && result.codec.lossless,
          "wav codec info");
    Check(result.codec.bitrateKbps == 128, "wav bitrate kbps");
    Check(std::abs(result.durationSeconds - 1.0) < 0.001, "wav duration");

    const std::vector<uint8_t> noTags = audio_fixture::BuildWav(44100, 2, 16, 176400, {});
    const std::wstring noTagsPath =
        MakeFixture(directory, L"audio_wav_no_tags.wav", noTags, created);
    const mediapeek::TagReadResult noTagsResult = mediapeek::ReadAudioTags(noTagsPath);
    Check(noTagsResult.ok, "wav without tags ok");
    Check(noTagsResult.tags.title.empty() && noTagsResult.tags.artist.empty(),
          "wav without tags empty fields");
    Check(noTagsResult.codec.sampleRate == 44100 && noTagsResult.codec.channels == 2,
          "wav without tags codec");
    Check(std::abs(noTagsResult.durationSeconds - 1.0) < 0.001,
          "wav without tags duration");

    std::vector<uint8_t> bad = bytes;
    bad[0] = 'X';
    const std::wstring badPath =
        MakeFixture(directory, L"audio_wav_bad_magic.wav", bad, created);
    Check(!mediapeek::ReadAudioTags(badPath).ok, "wav bad magic rejected");
}

void TestAsfBasic(const std::wstring& directory, std::vector<std::wstring>& created) {
    const std::vector<uint8_t> cover = {0xDE, 0xAD, 0xBE, 0xEF, 0x01};
    audio_fixture::AsfFixtureOptions options;
    options.playDuration100ns = 50'000'000ull;  // 5s
    options.prerollMs = 200;                    // 0.2s
    options.maxBitrate = 192000;
    options.title = L"夜曲";
    options.author = L"歌手";
    options.album = L"专辑";
    options.albumArtist = L"群星";
    options.year = L"2021";
    options.genre = L"流行";
    options.trackNumber = L"5/10";
    options.cover = cover;
    const std::vector<uint8_t> bytes = audio_fixture::BuildAsf(options);
    const std::wstring path =
        MakeFixture(directory, L"audio_asf_basic.wma", bytes, created);
    const mediapeek::TagReadResult result = mediapeek::ReadAudioTags(path);
    Check(result.ok, "asf basic ok");
    Check(result.tags.title == L"夜曲", "asf utf16 title");
    Check(result.tags.artist == L"歌手", "asf utf16 artist");
    Check(result.tags.album == L"专辑", "asf album");
    Check(result.tags.albumArtist == L"群星", "asf album artist");
    Check(result.tags.year == L"2021", "asf year");
    Check(result.tags.genre == L"流行", "asf genre");
    Check(result.tags.trackNumber == 5, "asf track number string");
    Check(std::abs(result.durationSeconds - 4.8) < 0.001, "asf duration with preroll");
    Check(result.codec.bitrateKbps == 192, "asf bitrate kbps");
    Check(result.coverBytes == cover, "asf wm/picture cover");

    audio_fixture::AsfFixtureOptions dwordOptions;
    dwordOptions.playDuration100ns = 10'000'000ull;
    dwordOptions.maxBitrate = 128000;
    dwordOptions.trackNumberDword = 9;
    const std::vector<uint8_t> dwordBytes = audio_fixture::BuildAsf(dwordOptions);
    const std::wstring dwordPath =
        MakeFixture(directory, L"audio_asf_track_dword.wma", dwordBytes, created);
    const mediapeek::TagReadResult dwordResult = mediapeek::ReadAudioTags(dwordPath);
    Check(dwordResult.ok, "asf dword track ok");
    Check(dwordResult.tags.trackNumber == 9, "asf dword track number");
    Check(std::abs(dwordResult.durationSeconds - 1.0) < 0.001, "asf dword duration");

    audio_fixture::AsfFixtureOptions badOptions;
    badOptions.title = L"x";
    std::vector<uint8_t> bad = audio_fixture::BuildAsf(badOptions);
    bad[0] ^= 0xFF;
    const std::wstring badPath =
        MakeFixture(directory, L"audio_asf_bad_magic.wma", bad, created);
    Check(!mediapeek::ReadAudioTags(badPath).ok, "asf bad header rejected");

    std::vector<uint8_t> truncated = audio_fixture::BuildAsf(options);
    truncated.resize(truncated.size() / 2);
    const std::wstring truncatedPath =
        MakeFixture(directory, L"audio_asf_truncated.wma", truncated, created);
    Check(!mediapeek::ReadAudioTags(truncatedPath).ok, "asf truncated rejected");
}

void TestTruncatedInputsNotCrash(const std::wstring& directory,
                                 std::vector<std::wstring>& created) {
    const std::vector<std::pair<std::string, std::string>> oggTags = {
        {"TITLE", "T"}, {"ARTIST", "A"}};
    const std::vector<uint8_t> m4a = audio_fixture::BuildM4a(
        44100, 44100,
        {{audio_fixture::M4aCopyrightType("nam"), "T"}}, 1, {0x1, 0x2});
    const std::vector<uint8_t> ogg =
        audio_fixture::BuildOggVorbis(44100, 2, oggTags, 44100);
    const std::vector<uint8_t> opus =
        audio_fixture::BuildOggOpus(2, oggTags, 48000);
    const std::vector<uint8_t> wav = audio_fixture::BuildWav(
        8000, 1, 16, 1600, {{"INAM", "T"}, {"IART", "A"}});
    audio_fixture::AsfFixtureOptions asfOptions;
    asfOptions.title = L"T";
    asfOptions.cover = {0x1, 0x2};
    const std::vector<uint8_t> asf = audio_fixture::BuildAsf(asfOptions);

    struct Case {
        const wchar_t* name;
        const wchar_t* extension;
        const std::vector<uint8_t>* bytes;
    };
    const Case cases[] = {
        {L"audio_trunc_m4a", L".m4a", &m4a},
        {L"audio_trunc_ogg", L".ogg", &ogg},
        {L"audio_trunc_opus", L".opus", &opus},
        {L"audio_trunc_wav", L".wav", &wav},
        {L"audio_trunc_wma", L".wma", &asf},
    };
    int counter = 0;
    for (const Case& item : cases) {
        const size_t total = item.bytes->size();
        const size_t cuts[] = {1, 4, 7, 12, 20, total / 3, total / 2, total - 1};
        for (const size_t cut : cuts) {
            if (cut >= total) {
                continue;
            }
            std::vector<uint8_t> truncated(item.bytes->begin(),
                                           item.bytes->begin() +
                                               static_cast<std::ptrdiff_t>(cut));
            const std::wstring name = std::wstring(item.name) + L"_" +
                                      std::to_wstring(counter++) + item.extension;
            const std::wstring path =
                MakeFixture(directory, name.c_str(), truncated, created);
            mediapeek::ReadAudioTags(path);
        }
    }
}

}  // namespace

int RunAudioTagTests(const std::wstring& directory) {
    std::vector<std::wstring> created;
    TestFlacBasic(directory, created);
    TestFlacFailures(directory, created);
    TestFlacSanitize(directory, created);
    TestMp3V23(directory, created);
    TestMp3V22(directory, created);
    TestMp3V24LongFrame(directory, created);
    TestMp3Unsynchronisation(directory, created);
    TestMp3V24FrameUnsynchronisation(directory, created);
    TestMp3V24DliAndMultiValue(directory, created);
    TestMp3Id3v1AndCbr(directory, created);
    TestM4aBasic(directory, created);
    TestM4aFailures(directory, created);
    TestOggVorbis(directory, created);
    TestOggOpus(directory, created);
    TestOggFailures(directory, created);
    TestWavBasic(directory, created);
    TestAsfBasic(directory, created);
    TestTruncatedInputsNotCrash(directory, created);
    TestUnsupportedAndMissing(directory, created);
    for (const std::wstring& path : created) {
        DeleteFileW(path.c_str());
    }
    return failures;
}
