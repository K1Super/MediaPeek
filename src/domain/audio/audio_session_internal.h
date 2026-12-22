#pragma once

#include <windows.h>

#include <cstdint>

namespace mediapeek::audio_session_detail {

inline constexpr uint64_t kBuildTimeoutMs = 10000;
inline constexpr uint64_t kSeekTimeoutMs = 2000;
inline constexpr int kMaxConsecutiveFailures = 3;
// mpv end-file reason。
inline constexpr int kEndFileStop = 2;
inline constexpr int kEndFileQuit = 3;
inline constexpr int kEndFileError = 4;

inline uint64_t NowMs() { return GetTickCount64(); }

}  // namespace mediapeek::audio_session_detail
