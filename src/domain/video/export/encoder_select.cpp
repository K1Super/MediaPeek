#include "domain/video/export/encoder_select.h"

#include <windows.h>

#include <mutex>

extern "C" {
#include <libavcodec/avcodec.h>
}

#include "domain/video/export/ffmpeg_runtime.h"

namespace mediapeek {
namespace {

enum class EncoderState {
    Unknown,
    Available,
    Unavailable,
};

std::mutex g_mutex;
EncoderState g_state = EncoderState::Unknown;
std::wstring g_error;

std::wstring AvErrorText(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return L"编码器初始化失败";
    }
    std::wstring text;
    const int length = MultiByteToWideChar(CP_UTF8, 0, buffer, -1, nullptr, 0);
    if (length > 1) {
        text.resize(static_cast<size_t>(length - 1));
        MultiByteToWideChar(CP_UTF8, 0, buffer, -1, text.data(), length);
    }
    return text.empty() ? L"编码器初始化失败" : text;
}

bool OpenMfEncoderAt(int width, int height, int profile, std::wstring& error) {
    const AVCodec* codec = avcodec_find_encoder_by_name("h264_mf");
    if (codec == nullptr) {
        error = L"系统缺少可用的 H.264 编码器";
        return false;
    }
    AVCodecContext* context = avcodec_alloc_context3(codec);
    if (context == nullptr) {
        error = L"无法创建编码器上下文";
        return false;
    }
    context->width = width;
    context->height = height;
    context->pix_fmt = AV_PIX_FMT_YUV420P;
    context->time_base = AVRational{1, 30};
    context->framerate = AVRational{30, 1};
    context->bit_rate = 1'000'000;
    context->gop_size = 60;
    context->max_b_frames = 0;
    context->profile = profile;
    const int result = avcodec_open2(context, codec, nullptr);
    avcodec_free_context(&context);
    if (result < 0) {
        error = L"系统缺少可用的 H.264 编码器（" + AvErrorText(result) + L"）";
        return false;
    }
    return true;
}

bool OpenMfEncoder(std::wstring& error) {
    return OpenMfEncoderAt(320, 240, AV_PROFILE_UNKNOWN, error);
}

}  // namespace

bool HasH264MfEncoder(std::wstring& error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_state == EncoderState::Available) {
        return true;
    }
    if (g_state == EncoderState::Unavailable) {
        error = g_error;
        return false;
    }
    std::wstring loadError;
    if (!FfmpegRuntime::EnsureLoaded(loadError)) {
        g_state = EncoderState::Unavailable;
        g_error = loadError;
        error = loadError;
        return false;
    }
    std::wstring openError;
    if (!OpenMfEncoder(openError)) {
        g_state = EncoderState::Unavailable;
        g_error = openError;
        error = openError;
        return false;
    }
    g_state = EncoderState::Available;
    return true;
}

bool HasH264MfEncoderForSize(int width, int height, std::wstring& error) {
    if (width <= 0 || height <= 0) {
        error = L"导出尺寸无效";
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    std::wstring loadError;
    if (!FfmpegRuntime::EnsureLoaded(loadError)) {
        error = loadError;
        return false;
    }
    std::wstring openError;
    if (OpenMfEncoderAt(width, height, AV_PROFILE_H264_HIGH, openError)) {
        return true;
    }
    if (OpenMfEncoderAt(width, height, AV_PROFILE_UNKNOWN, openError)) {
        return true;
    }
    error = openError;
    return false;
}

}  // namespace mediapeek
