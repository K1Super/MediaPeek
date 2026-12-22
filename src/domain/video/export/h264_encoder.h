#pragma once

#include <cstdint>
#include <string>

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace mediapeek {

struct H264EncoderSettings {
    int width = 0;
    int height = 0;
    int64_t bitrate = 0;
    double frameRate = 30.0;
    int colorRange = 0;
    int colorSpace = 0;
    int colorPrimaries = 0;
    int colorTrc = 0;
};

// 创建并打开 Media Foundation H.264 编码器；High 不受支持时回退默认档。
// 成功返回需由调用方 avcodec_free_context 的上下文，失败返回 nullptr。
AVCodecContext* OpenH264MfEncoder(const H264EncoderSettings& settings,
                                  std::wstring& error);

}  // namespace mediapeek
