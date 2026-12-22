#pragma once

#include <cstdint>
#include <string>

namespace mediapeek {

enum class AudioFormat : uint8_t {
    Unknown,
    Flac,
    Mp3,
    M4a,
    Ogg,
    Opus,
    Wav,
    Wma,
};

// 采样率、声道、位深与码率只在容器头能可靠给出时填写；缺失保持 0。
struct AudioCodecInfo {
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint32_t bitsPerSample = 0;
    uint32_t bitrateKbps = 0;
    bool lossless = false;
};

struct AudioTags {
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring albumArtist;
    std::wstring genre;
    std::wstring year;
    uint32_t trackNumber = 0;
};

struct AudioTrackInfo {
    std::wstring path;
    std::wstring fileName;
    AudioFormat format = AudioFormat::Unknown;
    AudioTags tags;
    AudioCodecInfo codec;
    double durationSeconds = 0.0;
    bool metadataResolved = false;
};

}  // namespace mediapeek
