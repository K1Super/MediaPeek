#pragma once

#include <string>

#include "domain/audio/audio_track.h"

namespace mediapeek {

// 音频展示文本：全部为纯函数，供界面与测试共用，不依赖 Windows UI。
const wchar_t* AudioFormatName(AudioFormat format);
// 曲名缺失时回退到去扩展名的文件名。
std::wstring AudioDisplayTitle(const AudioTrackInfo& track);
// 「FLAC · 16 bit / 44.1 kHz」，字段缺失时只拼接已知部分；全部缺失返回空。
std::wstring AudioCodecLine(const AudioTrackInfo& track);
// 「专辑 · 年份」，缺失项自动省略。
std::wstring AudioAlbumLine(const AudioTrackInfo& track);
// m:ss；≥1 小时用 h:mm:ss；非有限值或负值返回空。
std::wstring AudioDurationText(double seconds);

}  // namespace mediapeek
