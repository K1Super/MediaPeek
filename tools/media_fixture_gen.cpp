// 生成能力验证用的本地视频夹具：固定尺寸、帧率、时长与可选音频标记。
// 仅用于开发期测量，不进入应用发布产物。

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/display.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

#include "foundation/platform/path_utils.h"
#include "domain/video/export/ffmpeg_runtime.h"

namespace {

struct Options {
    std::wstring outputDirectory;
    int width = 1920;
    int height = 1080;
    int fps = 30;
    int seconds = 10;
    int bitrate = 8'000'000;
    int count = 1;
    int rotationDegrees = 0;
    bool audio = false;
    std::wstring prefix = L"clip";
};

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                           static_cast<int>(text.size()), nullptr, 0,
                                           nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring FromUtf8(const char* text) {
    if (text == nullptr || text[0] == '\0') {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1) {
        return {};
    }
    std::wstring result(static_cast<size_t>(length - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length);
    return result;
}

std::wstring AvErrorText(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return L"未知媒体错误";
    }
    return FromUtf8(buffer);
}

bool ParseInt(const wchar_t* text, int& value) {
    if (text == nullptr || *text == L'\0') {
        return false;
    }
    wchar_t* end = nullptr;
    const long parsed = wcstol(text, &end, 10);
    if (end == text || *end != L'\0') {
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

bool ParseOptions(int argc, wchar_t** argv, Options& options) {
    for (int index = 1; index < argc; ++index) {
        const std::wstring arg = argv[index];
        const auto next = [&](const wchar_t* name, const wchar_t*& value) {
            if (index + 1 >= argc) {
                std::fwprintf(stderr, L"缺少参数值：%s\n", name);
                return false;
            }
            value = argv[++index];
            return true;
        };
        const wchar_t* value = nullptr;
        if (arg == L"--out") {
            if (!next(L"--out", value)) {
                return false;
            }
            options.outputDirectory = value;
        } else if (arg == L"--width") {
            if (!next(L"--width", value) || !ParseInt(value, options.width)) {
                return false;
            }
        } else if (arg == L"--height") {
            if (!next(L"--height", value) || !ParseInt(value, options.height)) {
                return false;
            }
        } else if (arg == L"--fps") {
            if (!next(L"--fps", value) || !ParseInt(value, options.fps)) {
                return false;
            }
        } else if (arg == L"--seconds") {
            if (!next(L"--seconds", value) || !ParseInt(value, options.seconds)) {
                return false;
            }
        } else if (arg == L"--bitrate") {
            if (!next(L"--bitrate", value) || !ParseInt(value, options.bitrate)) {
                return false;
            }
        } else if (arg == L"--count") {
            if (!next(L"--count", value) || !ParseInt(value, options.count)) {
                return false;
            }
        } else if (arg == L"--rotate") {
            if (!next(L"--rotate", value) || !ParseInt(value, options.rotationDegrees)) {
                return false;
            }
        } else if (arg == L"--prefix") {
            if (!next(L"--prefix", value)) {
                return false;
            }
            options.prefix = value;
        } else if (arg == L"--audio") {
            options.audio = true;
        } else if (arg == L"--help" || arg == L"-h") {
            std::printf("用法: MediaPeekMediaGen --out <dir> [--width 1920] [--height 1080] "
                        "[--fps 30] [--seconds 10] [--bitrate 8000000] [--count 1] "
                        "[--rotate 0] [--audio] [--prefix clip]\n");
            return false;
        } else {
            std::fwprintf(stderr, L"未知参数：%s\n", arg.c_str());
            return false;
        }
    }
    if (options.outputDirectory.empty()) {
        std::fwprintf(stderr, L"必须指定 --out\n");
        return false;
    }
    if (options.width <= 0 || options.height <= 0 || options.fps <= 0 ||
        options.seconds <= 0 || options.count <= 0) {
        std::fwprintf(stderr, L"尺寸、帧率、时长与数量必须为正数\n");
        return false;
    }
    return true;
}

void FillVideoFrame(AVFrame* frame, int width, int height, int fps, int frameIndex,
                    int clipIndex) {
    const int flashPeriod = std::max(1, fps * 2);
    const bool flash = (frameIndex % flashPeriod) == 0;
    const int base = flash ? 235 : std::clamp(16 + (frameIndex % 30) * 4 + clipIndex * 7, 16, 235);
    const int barWidth = std::max(16, width / 12);
    const int barLeft = (frameIndex * std::max(2, width / (fps * 4))) % width;

    std::vector<uint8_t> row(static_cast<size_t>(width), static_cast<uint8_t>(base));
    for (int x = 0; x < barWidth; ++x) {
        const int position = (barLeft + x) % width;
        row[static_cast<size_t>(position)] = 235;
    }
    for (int y = 0; y < height; ++y) {
        std::memcpy(frame->data[0] + static_cast<size_t>(y) * frame->linesize[0],
                    row.data(), static_cast<size_t>(width));
    }
    std::memset(frame->data[1], 128, static_cast<size_t>(frame->linesize[1]) * (height / 2));
    std::memset(frame->data[2], 128, static_cast<size_t>(frame->linesize[2]) * (height / 2));
}

bool EncodeVideo(AVFormatContext* output, AVCodecContext* encoder, AVStream* stream,
                 const Options& options, int clipIndex) {
    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    if (frame == nullptr || packet == nullptr) {
        av_frame_free(&frame);
        av_packet_free(&packet);
        return false;
    }
    frame->format = encoder->pix_fmt;
    frame->width = encoder->width;
    frame->height = encoder->height;
    if (av_frame_get_buffer(frame, 0) < 0) {
        av_frame_free(&frame);
        av_packet_free(&packet);
        return false;
    }

    bool ok = true;
    const auto drain = [&]() {
        while (avcodec_receive_packet(encoder, packet) == 0) {
            av_packet_rescale_ts(packet, encoder->time_base, stream->time_base);
            packet->stream_index = stream->index;
            if (av_interleaved_write_frame(output, packet) < 0) {
                ok = false;
            }
            av_packet_unref(packet);
        }
    };
    const int64_t totalFrames = static_cast<int64_t>(options.fps) * options.seconds;
    for (int64_t index = 0; index < totalFrames && ok; ++index) {
        if (av_frame_make_writable(frame) < 0) {
            ok = false;
            break;
        }
        FillVideoFrame(frame, options.width, options.height, options.fps,
                       static_cast<int>(index), clipIndex);
        frame->pts = index;
        if (avcodec_send_frame(encoder, frame) < 0) {
            ok = false;
            break;
        }
        drain();
    }
    if (ok) {
        avcodec_send_frame(encoder, nullptr);
        drain();
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    return ok;
}

bool EncodeAudio(AVFormatContext* output, AVCodecContext* encoder, AVStream* stream,
                 const Options& options) {
    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    if (frame == nullptr || packet == nullptr) {
        av_frame_free(&frame);
        av_packet_free(&packet);
        return false;
    }
    frame->format = encoder->sample_fmt;
    frame->sample_rate = encoder->sample_rate;
    av_channel_layout_copy(&frame->ch_layout, &encoder->ch_layout);
    frame->nb_samples = encoder->frame_size;
    if (av_frame_get_buffer(frame, 0) < 0) {
        av_frame_free(&frame);
        av_packet_free(&packet);
        return false;
    }

    bool ok = true;
    const auto drain = [&]() {
        while (avcodec_receive_packet(encoder, packet) == 0) {
            av_packet_rescale_ts(packet, encoder->time_base, stream->time_base);
            packet->stream_index = stream->index;
            if (av_interleaved_write_frame(output, packet) < 0) {
                ok = false;
            }
            av_packet_unref(packet);
        }
    };
    const int64_t totalSamples = static_cast<int64_t>(48000) * options.seconds;
    int64_t sampleOffset = 0;
    while (sampleOffset < totalSamples && ok) {
        if (av_frame_make_writable(frame) < 0) {
            ok = false;
            break;
        }
        const int channels = encoder->ch_layout.nb_channels;
        for (int channel = 0; channel < channels; ++channel) {
            auto* samples = reinterpret_cast<float*>(frame->data[channel]);
            for (int index = 0; index < frame->nb_samples; ++index) {
                const int64_t sample = sampleOffset + index;
                const int64_t beatPosition = sample % 96000;
                const bool beep = beatPosition < 4800;
                const double value =
                    beep ? 0.35 * std::sin(2.0 * 3.14159265358979323846 * 1000.0 *
                                           static_cast<double>(sample) / 48000.0)
                         : 0.0;
                samples[index] = static_cast<float>(value);
            }
        }
        frame->pts = sampleOffset;
        sampleOffset += frame->nb_samples;
        if (avcodec_send_frame(encoder, frame) < 0) {
            ok = false;
            break;
        }
        drain();
    }
    if (ok) {
        avcodec_send_frame(encoder, nullptr);
        drain();
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    return ok;
}

bool GenerateClip(const Options& options, int clipIndex, std::wstring& error) {
    const std::wstring fileName =
        options.prefix + L"_" + std::to_wstring(clipIndex) + L"_" +
        std::to_wstring(options.width) + L"x" + std::to_wstring(options.height) + L".mp4";
    const std::wstring path =
        (std::filesystem::path(options.outputDirectory) / fileName).wstring();

    AVFormatContext* output = nullptr;
    if (avformat_alloc_output_context2(&output, nullptr, "mp4", ToUtf8(path).c_str()) < 0 ||
        output == nullptr) {
        error = L"无法创建 MP4 输出上下文";
        return false;
    }
    const AVCodec* videoCodec = avcodec_find_encoder_by_name("h264_mf");
    if (videoCodec == nullptr) {
        avformat_free_context(output);
        error = L"系统缺少 h264_mf 编码器";
        return false;
    }
    AVCodecContext* videoEncoder = avcodec_alloc_context3(videoCodec);
    if (videoEncoder == nullptr) {
        avformat_free_context(output);
        error = L"无法创建视频编码器";
        return false;
    }
    videoEncoder->width = options.width;
    videoEncoder->height = options.height;
    videoEncoder->pix_fmt = AV_PIX_FMT_YUV420P;
    videoEncoder->time_base = AVRational{1, options.fps};
    videoEncoder->framerate = AVRational{options.fps, 1};
    videoEncoder->bit_rate = options.bitrate;
    videoEncoder->gop_size = options.fps * 2;
    videoEncoder->max_b_frames = 0;
    videoEncoder->profile = AV_PROFILE_H264_HIGH;
    if (avcodec_open2(videoEncoder, videoCodec, nullptr) < 0) {
        avcodec_free_context(&videoEncoder);
        avformat_free_context(output);
        error = L"无法打开 H.264 编码器";
        return false;
    }
    AVStream* videoStream = avformat_new_stream(output, nullptr);
    if (videoStream == nullptr ||
        avcodec_parameters_from_context(videoStream->codecpar, videoEncoder) < 0) {
        avcodec_free_context(&videoEncoder);
        avformat_free_context(output);
        error = L"无法创建视频流";
        return false;
    }
    videoStream->time_base = videoEncoder->time_base;
    if (options.rotationDegrees != 0) {
        int32_t matrix[9]{};
        av_display_rotation_set(matrix, static_cast<double>(options.rotationDegrees));
        AVPacketSideData* side = av_packet_side_data_new(
            &videoStream->codecpar->coded_side_data, &videoStream->codecpar->nb_coded_side_data,
            AV_PKT_DATA_DISPLAYMATRIX, sizeof(matrix), 0);
        if (side == nullptr) {
            avcodec_free_context(&videoEncoder);
            avformat_free_context(output);
            error = L"无法写入旋转矩阵";
            return false;
        }
        std::memcpy(side->data, matrix, sizeof(matrix));
    }

    AVCodecContext* audioEncoder = nullptr;
    AVStream* audioStream = nullptr;
    if (options.audio) {
        const AVCodec* audioCodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (audioCodec == nullptr) {
            avcodec_free_context(&videoEncoder);
            avformat_free_context(output);
            error = L"系统缺少 AAC 编码器";
            return false;
        }
        audioEncoder = avcodec_alloc_context3(audioCodec);
        if (audioEncoder == nullptr) {
            avcodec_free_context(&videoEncoder);
            avformat_free_context(output);
            error = L"无法创建音频编码器";
            return false;
        }
        audioEncoder->sample_fmt = AV_SAMPLE_FMT_FLTP;
        audioEncoder->sample_rate = 48000;
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        av_channel_layout_copy(&audioEncoder->ch_layout, &stereo);
        audioEncoder->bit_rate = 128'000;
        audioEncoder->time_base = AVRational{1, 48000};
        if (avcodec_open2(audioEncoder, audioCodec, nullptr) < 0) {
            avcodec_free_context(&audioEncoder);
            avcodec_free_context(&videoEncoder);
            avformat_free_context(output);
            error = L"无法打开 AAC 编码器";
            return false;
        }
        audioStream = avformat_new_stream(output, nullptr);
        if (audioStream == nullptr ||
            avcodec_parameters_from_context(audioStream->codecpar, audioEncoder) < 0) {
            avcodec_free_context(&audioEncoder);
            avcodec_free_context(&videoEncoder);
            avformat_free_context(output);
            error = L"无法创建音频流";
            return false;
        }
        audioStream->time_base = audioEncoder->time_base;
    }

    bool ok = avio_open(&output->pb, ToUtf8(path).c_str(), AVIO_FLAG_WRITE) >= 0 &&
              avformat_write_header(output, nullptr) >= 0;
    if (ok) {
        ok = EncodeVideo(output, videoEncoder, videoStream, options, clipIndex);
    }
    if (ok && audioEncoder != nullptr) {
        ok = EncodeAudio(output, audioEncoder, audioStream, options);
    }
    if (output->pb != nullptr) {
        av_write_trailer(output);
        avio_closep(&output->pb);
    }
    if (audioEncoder != nullptr) {
        avcodec_free_context(&audioEncoder);
    }
    avcodec_free_context(&videoEncoder);
    avformat_free_context(output);
    if (!ok) {
        error = L"写入媒体夹具失败";
        DeleteFileW(path.c_str());
        return false;
    }
    std::wprintf(L"生成：%s\n", path.c_str());
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    Options options;
    if (!ParseOptions(argc, argv, options)) {
        return 2;
    }
    std::error_code ec;
    std::filesystem::create_directories(options.outputDirectory, ec);
    if (ec) {
        std::fwprintf(stderr, L"无法创建输出目录\n");
        return 3;
    }
    std::wstring error;
    if (!mediapeek::FfmpegRuntime::EnsureLoaded(error)) {
        std::fwprintf(stderr, L"FFmpeg 运行库不可用：%s\n", error.c_str());
        return 4;
    }
    for (int index = 0; index < options.count; ++index) {
        if (!GenerateClip(options, index, error)) {
            std::fwprintf(stderr, L"生成失败：%s\n", error.c_str());
            return 5;
        }
    }
    return 0;
}
