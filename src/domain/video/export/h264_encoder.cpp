#include "domain/video/export/h264_encoder.h"

#include <algorithm>
#include <cmath>

extern "C" {
#include <libavutil/opt.h>
}

#include "domain/video/export/ffmpeg_text.h"

namespace mediapeek {
namespace {

AVCodecContext* OpenWithProfile(const AVCodec* codec, const H264EncoderSettings& settings,
                                int profile, std::wstring& error) {
    AVCodecContext* context = avcodec_alloc_context3(codec);
    if (context == nullptr) {
        error = L"无法创建 H.264 编码器";
        return nullptr;
    }
    context->width = settings.width;
    context->height = settings.height;
    context->pix_fmt = AV_PIX_FMT_YUV420P;
    context->time_base = AVRational{1, 1'000'000};
    context->framerate =
        AVRational{static_cast<int>(std::lround(settings.frameRate)), 1};
    context->bit_rate = settings.bitrate;
    context->rc_max_rate = settings.bitrate * 3 / 2;
    context->rc_buffer_size = static_cast<int>(settings.bitrate * 2);
    context->gop_size =
        std::max(1, static_cast<int>(std::lround(settings.frameRate * 2.0)));
    context->max_b_frames = 0;
    context->profile = profile;
    if (settings.colorRange > 0) {
        context->color_range = static_cast<AVColorRange>(settings.colorRange);
    }
    if (settings.colorSpace > 0) {
        context->colorspace = static_cast<AVColorSpace>(settings.colorSpace);
    }
    if (settings.colorPrimaries > 0) {
        context->color_primaries =
            static_cast<AVColorPrimaries>(settings.colorPrimaries);
    }
    if (settings.colorTrc > 0) {
        context->color_trc =
            static_cast<AVColorTransferCharacteristic>(settings.colorTrc);
    }
    context->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    av_opt_set(context->priv_data, "rate_control", "quality", 0);
    av_opt_set_int(context->priv_data, "quality", 80, 0);
    const int result = avcodec_open2(context, codec, nullptr);
    if (result < 0) {
        error = L"无法打开 H.264 编码器：" + AvErrorText(result);
        avcodec_free_context(&context);
        return nullptr;
    }
    return context;
}

}  // namespace

AVCodecContext* OpenH264MfEncoder(const H264EncoderSettings& settings,
                                  std::wstring& error) {
    const AVCodec* codec = avcodec_find_encoder_by_name("h264_mf");
    if (codec == nullptr) {
        error = L"系统缺少可用的 H.264 编码器";
        return nullptr;
    }
    AVCodecContext* context = OpenWithProfile(codec, settings, AV_PROFILE_H264_HIGH, error);
    if (context == nullptr) {
        context = OpenWithProfile(codec, settings, AV_PROFILE_UNKNOWN, error);
    }
    return context;
}

}  // namespace mediapeek
