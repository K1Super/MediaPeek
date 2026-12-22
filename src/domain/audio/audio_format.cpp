#include "domain/audio/audio_format.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "foundation/platform/path_utils.h"

namespace mediapeek {
namespace {

std::wstring TrimNumber(double value, int decimals) {
    wchar_t buffer[64]{};
    if (decimals <= 0) {
        swprintf(buffer, std::size(buffer), L"%d", static_cast<int>(value + 0.5));
    } else {
        swprintf(buffer, std::size(buffer), L"%.*f", decimals, value);
    }
    std::wstring text(buffer);
    // 44.10 -> 44.1，44.00 -> 44
    if (text.find(L'.') != std::wstring::npos) {
        while (!text.empty() && text.back() == L'0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == L'.') {
            text.pop_back();
        }
    }
    return text;
}

}  // namespace

const wchar_t* AudioFormatName(AudioFormat format) {
    switch (format) {
        case AudioFormat::Flac:
            return L"FLAC";
        case AudioFormat::Mp3:
            return L"MP3";
        case AudioFormat::M4a:
            return L"M4A";
        case AudioFormat::Ogg:
            return L"OGG";
        case AudioFormat::Opus:
            return L"OPUS";
        case AudioFormat::Wav:
            return L"WAV";
        case AudioFormat::Wma:
            return L"WMA";
        case AudioFormat::Unknown:
            break;
    }
    return L"";
}

std::wstring AudioDisplayTitle(const AudioTrackInfo& track) {
    if (!track.tags.title.empty()) {
        return track.tags.title;
    }
    std::wstring name = track.fileName;
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        name.resize(dot);
    }
    return name;
}

std::wstring AudioCodecLine(const AudioTrackInfo& track) {
    std::wstring line = AudioFormatName(track.format);
    std::wstring detail;
    if (track.codec.bitsPerSample > 0) {
        detail += TrimNumber(static_cast<double>(track.codec.bitsPerSample), 0) + L" bit";
    }
    if (track.codec.sampleRate > 0) {
        if (!detail.empty()) {
            detail += L" / ";
        }
        const double kHz = static_cast<double>(track.codec.sampleRate) / 1000.0;
        detail += TrimNumber(kHz, 1) + L" kHz";
    }
    if (!detail.empty()) {
        if (!line.empty()) {
            line += L" · ";
        }
        line += detail;
    }
    if (line.empty() && track.codec.bitrateKbps > 0) {
        line = TrimNumber(static_cast<double>(track.codec.bitrateKbps), 0) + L" kbps";
    }
    return line;
}

std::wstring AudioAlbumLine(const AudioTrackInfo& track) {
    // 年份只与专辑同行显示；专辑缺失时整行省略。
    if (track.tags.album.empty()) {
        return {};
    }
    std::wstring line = track.tags.album;
    if (!track.tags.year.empty()) {
        line += L" · ";
        line += track.tags.year;
    }
    return line;
}

std::wstring AudioDurationText(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        return {};
    }
    const int total = static_cast<int>(seconds + 0.5);
    const int hours = total / 3600;
    const int minutes = (total % 3600) / 60;
    const int remaining = total % 60;
    wchar_t buffer[32]{};
    if (hours > 0) {
        swprintf(buffer, std::size(buffer), L"%d:%02d:%02d", hours, minutes, remaining);
    } else {
        swprintf(buffer, std::size(buffer), L"%d:%02d", minutes, remaining);
    }
    return buffer;
}

}  // namespace mediapeek
