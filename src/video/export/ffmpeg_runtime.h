#pragma once

#include <string>

namespace mediapeek {

// FFmpeg 运行库的延迟加载预探测。
// 所有 FFmpeg 调用必须先通过 EnsureLoaded 与 Available，避免延迟加载在 DLL 缺失时
// 触发系统错误；加载失败只禁用视频编辑，不影响播放与照片功能。
class FfmpegRuntime {
public:
    static bool EnsureLoaded(std::wstring& error);
    static bool Available();
};

}  // namespace mediapeek
