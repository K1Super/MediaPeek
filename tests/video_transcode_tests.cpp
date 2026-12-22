#include <windows.h>
#include <objbase.h>

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/defs.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/display.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include "foundation/platform/file_commit.h"
#include "foundation/platform/path_utils.h"
#include "foundation/platform/temp_journal.h"
#include "domain/video/edit/video_edit_state.h"
#include "domain/video/edit/video_probe.h"
#include "domain/video/export/ffmpeg_runtime.h"
#include "domain/video/export/video_export_plan.h"
#include "domain/video/export/video_transcoder.h"

namespace {

int failures = 0;
std::wstring g_testDirectory;

void Expect(bool condition, const char* name) {
    if (!condition) {
        std::printf("FAIL: %s\n", name);
        ++failures;
    }
}

std::wstring TestPath(const wchar_t* name) {
    return g_testDirectory + L"\\" + name;
}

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

std::wstring AvErrorText(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return L"media error";
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, buffer, -1, nullptr, 0);
    std::wstring text(static_cast<size_t>(length > 1 ? length - 1 : 0), L'\0');
    if (length > 1) {
        MultiByteToWideChar(CP_UTF8, 0, buffer, -1, text.data(), length);
    }
    return text;
}

struct YuvColor {
    int y;
    int u;
    int v;
};

constexpr YuvColor kQuadrantColors[2][2] = {
    {{76, 85, 255}, {150, 44, 21}},
    {{29, 255, 107}, {226, 1, 149}},
};

void FillQuadrant(AVFrame* frame, int x, int y, int width, int height) {
    const int quadrantX = x < width / 2 ? 0 : 1;
    const int quadrantY = y < height / 2 ? 0 : 1;
    const auto& color = kQuadrantColors[quadrantY][quadrantX];
    frame->data[0][static_cast<size_t>(y) * frame->linesize[0] + x] =
        static_cast<uint8_t>(color.y);
    if ((x & 1) == 0 && (y & 1) == 0) {
        const int halfWidth = width / 2;
        const int chromaIndex =
            (y / 2) * frame->linesize[1] + x / 2;
        frame->data[1][chromaIndex] = static_cast<uint8_t>(color.u);
        frame->data[2][chromaIndex] = static_cast<uint8_t>(color.v);
        (void)halfWidth;
    }
}

bool GenerateFixture(const std::wstring& path, const int32_t* displayMatrix,
                     bool variableFrameRate, std::wstring& error,
                     int64_t initialOffsetMs = 0, int64_t audioOffsetMs = -1) {
    constexpr int kWidth = 320;
    constexpr int kHeight = 240;
    constexpr int kFps = 30;
    constexpr int kSeconds = 3;

    AVFormatContext* output = nullptr;
    const int allocResult =
        avformat_alloc_output_context2(&output, nullptr, "mp4", ToUtf8(path).c_str());
    if (allocResult < 0 || output == nullptr) {
        error = L"cannot create fixture muxer";
        return false;
    }

    const AVCodec* codec = avcodec_find_encoder_by_name("h264_mf");
    if (codec == nullptr) {
        avformat_free_context(output);
        error = L"h264_mf encoder unavailable";
        return false;
    }
    AVCodecContext* encoder = avcodec_alloc_context3(codec);
    if (encoder == nullptr) {
        avformat_free_context(output);
        error = L"cannot allocate fixture encoder";
        return false;
    }
    encoder->width = kWidth;
    encoder->height = kHeight;
    encoder->pix_fmt = AV_PIX_FMT_YUV420P;
    encoder->time_base = variableFrameRate ? AVRational{1, 1000} : AVRational{1, kFps};
    encoder->framerate = AVRational{kFps, 1};
    encoder->bit_rate = 1'000'000;
    encoder->gop_size = kFps * 2;
    encoder->max_b_frames = 0;
    encoder->profile = AV_PROFILE_H264_HIGH;
    if (avcodec_open2(encoder, codec, nullptr) < 0) {
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot open fixture encoder";
        return false;
    }
    AVStream* stream = avformat_new_stream(output, nullptr);
    if (stream == nullptr ||
        avcodec_parameters_from_context(stream->codecpar, encoder) < 0) {
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot create fixture stream";
        return false;
    }
    stream->time_base = encoder->time_base;
    if (displayMatrix != nullptr) {
        AVPacketSideData* side = av_packet_side_data_new(
            &stream->codecpar->coded_side_data, &stream->codecpar->nb_coded_side_data,
            AV_PKT_DATA_DISPLAYMATRIX, sizeof(int32_t) * 9, 0);
        if (side == nullptr) {
            avcodec_free_context(&encoder);
            avformat_free_context(output);
            error = L"cannot attach fixture display matrix";
            return false;
        }
        std::memcpy(side->data, displayMatrix, sizeof(int32_t) * 9);
    }

    const AVCodec* audioCodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    AVCodecContext* audioEncoder = audioCodec != nullptr ? avcodec_alloc_context3(audioCodec)
                                                         : nullptr;
    AVChannelLayout stereoLayout = AV_CHANNEL_LAYOUT_STEREO;
    if (audioEncoder == nullptr) {
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot allocate fixture audio encoder";
        return false;
    }
    audioEncoder->sample_fmt = AV_SAMPLE_FMT_FLTP;
    audioEncoder->sample_rate = 48000;
    av_channel_layout_copy(&audioEncoder->ch_layout, &stereoLayout);
    audioEncoder->bit_rate = 128'000;
    audioEncoder->time_base = AVRational{1, 48000};
    if (avcodec_open2(audioEncoder, audioCodec, nullptr) < 0) {
        avcodec_free_context(&audioEncoder);
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot open fixture audio encoder";
        return false;
    }
    AVStream* audioStream = avformat_new_stream(output, nullptr);
    if (audioStream == nullptr ||
        avcodec_parameters_from_context(audioStream->codecpar, audioEncoder) < 0) {
        avcodec_free_context(&audioEncoder);
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot create fixture audio stream";
        return false;
    }
    audioStream->time_base = audioEncoder->time_base;

    if (avio_open(&output->pb, ToUtf8(path).c_str(), AVIO_FLAG_WRITE) < 0) {
        avcodec_free_context(&audioEncoder);
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot open fixture file";
        return false;
    }
    if (avformat_write_header(output, nullptr) < 0) {
        avio_closep(&output->pb);
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot write fixture header";
        return false;
    }

    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    if (frame == nullptr || packet == nullptr) {
        av_frame_free(&frame);
        av_packet_free(&packet);
        avio_closep(&output->pb);
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot allocate fixture buffers";
        return false;
    }
    frame->format = AV_PIX_FMT_YUV420P;
    frame->width = kWidth;
    frame->height = kHeight;
    if (av_frame_get_buffer(frame, 0) < 0) {
        av_frame_free(&frame);
        av_packet_free(&packet);
        avio_closep(&output->pb);
        avcodec_free_context(&encoder);
        avformat_free_context(output);
        error = L"cannot allocate fixture frame";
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
    int64_t fixturePts = variableFrameRate ? initialOffsetMs : initialOffsetMs * kFps / 1000;
    for (int index = 0; index < kFps * kSeconds && ok; ++index) {
        if (av_frame_make_writable(frame) < 0) {
            ok = false;
            break;
        }
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                FillQuadrant(frame, x, y, kWidth, kHeight);
            }
        }
        if (index > 0) {
            fixturePts += variableFrameRate
                              ? (index % 3 == 1 ? 33 : (index % 3 == 2 ? 50 : 17))
                              : 1;
        }
        frame->pts = fixturePts;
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
    if (ok) {
        AVFrame* audioFrame = av_frame_alloc();
        if (audioFrame == nullptr) {
            ok = false;
        } else {
            audioFrame->format = AV_SAMPLE_FMT_FLTP;
            audioFrame->sample_rate = 48000;
            av_channel_layout_copy(&audioFrame->ch_layout, &stereoLayout);
            audioFrame->nb_samples = audioEncoder->frame_size;
            if (av_frame_get_buffer(audioFrame, 0) < 0) {
                ok = false;
            }
            const int64_t totalSamples = 48000 * kSeconds;
            for (int64_t sample = 0; ok && sample < totalSamples;
                 sample += audioEncoder->frame_size) {
                if (av_frame_make_writable(audioFrame) < 0) {
                    ok = false;
                    break;
                }
                const int count = static_cast<int>(
                    std::min<int64_t>(audioEncoder->frame_size, totalSamples - sample));
                for (int channel = 0; channel < 2; ++channel) {
                    auto* plane = reinterpret_cast<float*>(audioFrame->data[channel]);
                    for (int index = 0; index < audioEncoder->frame_size; ++index) {
                        plane[index] =
                            index < count
                                ? 0.2f * std::sin(2.0f * 3.14159265358979323846f * 440.0f *
                                                  static_cast<float>(sample + index) /
                                                  48000.0f)
                                : 0.0f;
                    }
                }
                audioFrame->nb_samples = audioEncoder->frame_size;
                const int64_t audioOffset =
                    audioOffsetMs >= 0 ? audioOffsetMs : initialOffsetMs;
                audioFrame->pts = audioOffset * 48 + sample;
                if (avcodec_send_frame(audioEncoder, audioFrame) < 0) {
                    ok = false;
                    break;
                }
                while (avcodec_receive_packet(audioEncoder, packet) == 0) {
                    av_packet_rescale_ts(packet, audioEncoder->time_base,
                                         audioStream->time_base);
                    packet->stream_index = audioStream->index;
                    if (av_interleaved_write_frame(output, packet) < 0) {
                        ok = false;
                    }
                    av_packet_unref(packet);
                }
            }
            av_frame_free(&audioFrame);
        }
        if (ok) {
            avcodec_send_frame(audioEncoder, nullptr);
            while (avcodec_receive_packet(audioEncoder, packet) == 0) {
                av_packet_rescale_ts(packet, audioEncoder->time_base,
                                     audioStream->time_base);
                packet->stream_index = audioStream->index;
                if (av_interleaved_write_frame(output, packet) < 0) {
                    ok = false;
                }
                av_packet_unref(packet);
            }
        }
    }
    if (ok) {
        av_write_trailer(output);
    }
    avcodec_free_context(&audioEncoder);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avio_closep(&output->pb);
    avcodec_free_context(&encoder);
    avformat_free_context(output);
    if (!ok) {
        DeleteFileW(path.c_str());
        error = L"fixture encoding failed";
    }
    return ok;
}

bool ReadCenterColor(const std::wstring& path, int& red, int& green, int& blue,
                     std::wstring& error) {
    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, ToUtf8(path).c_str(), nullptr, nullptr) < 0 ||
        input == nullptr) {
        error = L"cannot open output";
        return false;
    }
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index < 0) {
        avformat_close_input(&input);
        error = L"no output video stream";
        return false;
    }
    AVStream* stream = input->streams[index];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    AVCodecContext* context = decoder != nullptr ? avcodec_alloc_context3(decoder) : nullptr;
    if (context == nullptr || avcodec_parameters_to_context(context, stream->codecpar) < 0 ||
        avcodec_open2(context, decoder, nullptr) < 0) {
        avcodec_free_context(&context);
        avformat_close_input(&input);
        error = L"cannot open output decoder";
        return false;
    }

    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    bool decoded = false;
    while (packet != nullptr && frame != nullptr && av_read_frame(input, packet) >= 0) {
        if (packet->stream_index == index && avcodec_send_packet(context, packet) >= 0) {
            if (avcodec_receive_frame(context, frame) == 0) {
                decoded = true;
                av_packet_unref(packet);
                break;
            }
        }
        av_packet_unref(packet);
    }
    if (!decoded) {
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&context);
        avformat_close_input(&input);
        error = L"cannot decode output frame";
        return false;
    }

    SwsContext* scale = sws_getContext(frame->width, frame->height,
                                       static_cast<AVPixelFormat>(frame->format),
                                       frame->width, frame->height, AV_PIX_FMT_RGB24,
                                       SWS_BILINEAR, nullptr, nullptr, nullptr);
    AVFrame* rgb = av_frame_alloc();
    bool ok = scale != nullptr && rgb != nullptr;
    if (ok) {
        rgb->format = AV_PIX_FMT_RGB24;
        rgb->width = frame->width;
        rgb->height = frame->height;
        ok = av_frame_get_buffer(rgb, 0) >= 0;
    }
    if (ok) {
        ok = sws_scale(scale, frame->data, frame->linesize, 0, frame->height, rgb->data,
                       rgb->linesize) > 0;
    }
    if (ok) {
        const int x = rgb->width / 2;
        const int y = rgb->height / 2;
        const uint8_t* pixel = rgb->data[0] + y * rgb->linesize[0] + x * 3;
        red = pixel[0];
        green = pixel[1];
        blue = pixel[2];
    }
    if (scale != nullptr) {
        sws_freeContext(scale);
    }
    av_frame_free(&rgb);
    av_packet_free(&packet);
    av_frame_free(&frame);
    avcodec_free_context(&context);
    avformat_close_input(&input);
    if (!ok) {
        error = L"cannot convert output frame";
    }
    return ok;
}

enum class QuadrantColor { Red, Green, Blue, Yellow };

bool MatchesColor(int red, int green, int blue, QuadrantColor expected) {
    switch (expected) {
        case QuadrantColor::Red:
            return red > 150 && green < 100 && blue < 100;
        case QuadrantColor::Green:
            return green > 150 && red < 100 && blue < 100;
        case QuadrantColor::Blue:
            return blue > 150 && red < 100 && green < 100;
        case QuadrantColor::Yellow:
            return red > 150 && green > 150 && blue < 100;
    }
    return false;
}

bool ReadVideoPacketPts(const std::wstring& path, std::vector<int64_t>& milliseconds,
                        std::wstring& error) {
    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, ToUtf8(path).c_str(), nullptr, nullptr) < 0 ||
        input == nullptr) {
        error = L"cannot open output";
        return false;
    }
    if (avformat_find_stream_info(input, nullptr) < 0) {
        avformat_close_input(&input);
        error = L"cannot read output info";
        return false;
    }
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index < 0) {
        avformat_close_input(&input);
        error = L"no output video stream";
        return false;
    }
    const AVRational timeBase = input->streams[index]->time_base;
    AVPacket* packet = av_packet_alloc();
    if (packet == nullptr) {
        avformat_close_input(&input);
        error = L"cannot allocate packet";
        return false;
    }
    while (av_read_frame(input, packet) >= 0) {
        if (packet->stream_index == index && packet->pts != AV_NOPTS_VALUE) {
            const double seconds = static_cast<double>(packet->pts) * av_q2d(timeBase);
            milliseconds.push_back(static_cast<int64_t>(std::llround(seconds * 1000.0)));
        }
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    avformat_close_input(&input);
    return !milliseconds.empty();
}

bool ReadFirstAudibleAudioMs(const std::wstring& path, int64_t& audibleMilliseconds,
                             std::wstring& error) {
    audibleMilliseconds = -1;
    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, ToUtf8(path).c_str(), nullptr, nullptr) < 0 ||
        input == nullptr) {
        error = L"cannot open audio output";
        return false;
    }
    if (avformat_find_stream_info(input, nullptr) < 0) {
        avformat_close_input(&input);
        error = L"cannot read audio output info";
        return false;
    }
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (index < 0) {
        avformat_close_input(&input);
        error = L"no output audio stream";
        return false;
    }
    const AVCodec* codec = avcodec_find_decoder(input->streams[index]->codecpar->codec_id);
    AVCodecContext* decoder = codec != nullptr ? avcodec_alloc_context3(codec) : nullptr;
    if (decoder == nullptr ||
        avcodec_parameters_to_context(decoder, input->streams[index]->codecpar) < 0 ||
        avcodec_open2(decoder, codec, nullptr) < 0) {
        avcodec_free_context(&decoder);
        avformat_close_input(&input);
        error = L"cannot open audio decoder";
        return false;
    }
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    if (packet == nullptr || frame == nullptr) {
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&decoder);
        avformat_close_input(&input);
        error = L"cannot allocate audio buffers";
        return false;
    }
    const AVRational timeBase = input->streams[index]->time_base;
    const auto sampleValue = [](const AVFrame* audio, int channel, int sample) {
        const int bytes = av_get_bytes_per_sample(static_cast<AVSampleFormat>(audio->format));
        const bool planar = av_sample_fmt_is_planar(static_cast<AVSampleFormat>(audio->format));
        const uint8_t* data =
            planar ? audio->extended_data[channel]
                   : audio->extended_data[0] +
                         static_cast<size_t>(sample) * audio->ch_layout.nb_channels * bytes;
        if (planar) {
            data += static_cast<size_t>(sample) * bytes;
        }
        switch (audio->format) {
            case AV_SAMPLE_FMT_FLT:
            case AV_SAMPLE_FMT_FLTP: {
                float value = 0.0f;
                std::memcpy(&value, data, sizeof(value));
                return static_cast<double>(value);
            }
            case AV_SAMPLE_FMT_S16:
            case AV_SAMPLE_FMT_S16P: {
                int16_t value = 0;
                std::memcpy(&value, data, sizeof(value));
                return static_cast<double>(value) / 32768.0;
            }
            case AV_SAMPLE_FMT_S32:
            case AV_SAMPLE_FMT_S32P: {
                int32_t value = 0;
                std::memcpy(&value, data, sizeof(value));
                return static_cast<double>(value) / 2147483648.0;
            }
            case AV_SAMPLE_FMT_U8:
            case AV_SAMPLE_FMT_U8P: {
                return (static_cast<int>(*data) - 128) / 128.0;
            }
            default:
                return 0.0;
        }
    };
    while (audibleMilliseconds < 0 && av_read_frame(input, packet) >= 0) {
        if (packet->stream_index == index && avcodec_send_packet(decoder, packet) >= 0) {
            while (avcodec_receive_frame(decoder, frame) == 0) {
                const int64_t pts = frame->best_effort_timestamp != AV_NOPTS_VALUE
                                        ? frame->best_effort_timestamp
                                        : frame->pts;
                if (pts != AV_NOPTS_VALUE && frame->sample_rate > 0) {
                    for (int sample = 0; sample < frame->nb_samples; ++sample) {
                        bool audible = false;
                        for (int channel = 0; channel < frame->ch_layout.nb_channels; ++channel) {
                            if (std::abs(sampleValue(frame, channel, sample)) > 0.01) {
                                audible = true;
                                break;
                            }
                        }
                        if (audible) {
                            const double seconds = pts * av_q2d(timeBase) +
                                                   static_cast<double>(sample) /
                                                       frame->sample_rate;
                            audibleMilliseconds =
                                static_cast<int64_t>(std::llround(seconds * 1000.0));
                            break;
                        }
                    }
                }
                av_frame_unref(frame);
            }
        }
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    av_frame_free(&frame);
    avcodec_free_context(&decoder);
    avformat_close_input(&input);
    if (audibleMilliseconds < 0) {
        error = L"no audible audio sample";
        return false;
    }
    return true;
}

bool ReadFirstPacketPts(const std::wstring& path, int64_t& videoMilliseconds,
                        int64_t& audioMilliseconds, std::wstring& error) {
    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, ToUtf8(path).c_str(), nullptr, nullptr) < 0 ||
        input == nullptr) {
        error = L"cannot open output";
        return false;
    }
    if (avformat_find_stream_info(input, nullptr) < 0) {
        avformat_close_input(&input);
        error = L"cannot read output info";
        return false;
    }
    const int videoIndex = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const int audioIndex = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (videoIndex < 0) {
        avformat_close_input(&input);
        error = L"no output video stream";
        return false;
    }
    videoMilliseconds = INT64_MIN;
    audioMilliseconds = INT64_MIN;
    AVPacket* packet = av_packet_alloc();
    if (packet == nullptr) {
        avformat_close_input(&input);
        error = L"cannot allocate packet";
        return false;
    }
    while (av_read_frame(input, packet) >= 0) {
        if (packet->pts != AV_NOPTS_VALUE) {
            const AVRational timeBase = input->streams[packet->stream_index]->time_base;
            const int64_t milliseconds = static_cast<int64_t>(std::llround(
                static_cast<double>(packet->pts) * av_q2d(timeBase) * 1000.0));
            if (packet->stream_index == videoIndex && videoMilliseconds == INT64_MIN) {
                videoMilliseconds = milliseconds;
            } else if (packet->stream_index == audioIndex &&
                       audioMilliseconds == INT64_MIN) {
                audioMilliseconds = milliseconds;
            }
        }
        av_packet_unref(packet);
        if (videoMilliseconds != INT64_MIN &&
            (audioIndex < 0 || audioMilliseconds != INT64_MIN)) {
            break;
        }
    }
    av_packet_free(&packet);
    avformat_close_input(&input);
    return videoMilliseconds != INT64_MIN;
}

}  // namespace

int main() {
    wchar_t tempPath[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempPath);
    g_testDirectory = std::wstring(tempPath) + L"MediaPeekVideoTests-" +
                      std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(g_testDirectory.c_str(), nullptr);
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    std::wstring error;
    if (!mediapeek::FfmpegRuntime::EnsureLoaded(error)) {
        std::printf("FAIL: ffmpeg runtime loaded\n");
        std::wprintf(L"%ls\n", error.c_str());
        return 1;
    }
    Expect(true, "ffmpeg runtime loaded");
    const std::wstring fixture = TestPath(L"fixture.mp4");
    Expect(GenerateFixture(fixture, nullptr, false, error), "fixture generated");

    mediapeek::VideoProbeInfo sourceProbe;
    Expect(mediapeek::ProbeVideoFile(fixture, 1, sourceProbe, error), "source probe");
    Expect(sourceProbe.readable && sourceProbe.editable, "source editable");
    Expect(sourceProbe.displayWidth == 320 && sourceProbe.displayHeight == 240,
           "source display size");
    Expect(std::abs(sourceProbe.duration - 3.0) < 0.15, "source duration");

    {
        std::atomic<bool> cancel{true};
        mediapeek::VideoProbeInfo cancelledProbe;
        std::wstring cancelledError;
        Expect(!mediapeek::ProbeVideoFile(fixture, 99, cancelledProbe, cancelledError,
                                          &cancel),
               "cancelled probe returns false");
        Expect(cancelledError == L"已取消", "cancelled probe error");
    }

    mediapeek::VideoEditState state;
    state.hasCrop = true;
    state.crop = mediapeek::VideoCropRect{0.0f, 0.0f, 0.5f, 0.5f};
    state.hasTrim = true;
    state.trimIn = 0.5;
    state.trimOut = 2.5;

    const std::wstring output = TestPath(L"output.mp4");
    mediapeek::VideoExportRequest request;
    Expect(mediapeek::BuildVideoExportRequest(fixture, output, sourceProbe, state, request,
                                              error),
           "export request built");
    request.tempPath = output;

    mediapeek::VideoExportOutcome outcome;
    std::atomic<bool> cancelled{false};
    const bool exported = mediapeek::ExecuteVideoTranscode(
        request, cancelled, [](int) {}, outcome);
    Expect(exported && outcome.ok, "transcode completed");
    Expect(GetFileAttributesW(output.c_str()) != INVALID_FILE_ATTRIBUTES,
           "output file exists");

    mediapeek::VideoProbeInfo outputProbe;
    Expect(mediapeek::ProbeVideoFile(output, 2, outputProbe, error), "output probe");
    Expect(outputProbe.displayWidth == 160 && outputProbe.displayHeight == 120,
           "output crop size");
    Expect(std::abs(outputProbe.duration - 2.0) < 0.08, "output duration");
    std::printf("output duration: %.3f\n", outputProbe.duration);
    Expect(outputProbe.audioStreams == 1 && outputProbe.audioCodec == "aac",
           "output audio stream");

    int red = 0;
    int green = 0;
    int blue = 0;
    Expect(ReadCenterColor(output, red, green, blue, error), "output color decoded");
    Expect(red > 150 && green < 100 && blue < 100, "output crop content");
    int64_t firstVideoMs = 0;
    int64_t firstAudioMs = 0;
    Expect(ReadFirstPacketPts(output, firstVideoMs, firstAudioMs, error),
           "output start timestamps");
    std::printf("output start video: %lld ms audio: %lld ms\n",
                static_cast<long long>(firstVideoMs), static_cast<long long>(firstAudioMs));
    Expect(std::abs(firstVideoMs) <= 1, "output video starts at zero");
    Expect(firstAudioMs != INT64_MIN && std::abs(firstAudioMs - firstVideoMs) <= 40,
           "output audio video aligned");

    const auto transcodeCropFixture =
        [&](const std::wstring& inputPath, const mediapeek::VideoProbeInfo& probe,
            const std::wstring& outputPath, mediapeek::VideoExportOutcome& result) {
            mediapeek::VideoEditState cropState;
            cropState.hasCrop = true;
            cropState.crop = mediapeek::VideoCropRect{0.0f, 0.0f, 0.5f, 0.5f};
            mediapeek::VideoExportRequest cropRequest;
            if (!mediapeek::BuildVideoExportRequest(inputPath, outputPath, probe, cropState,
                                                    cropRequest, error)) {
                return false;
            }
            cropRequest.tempPath = outputPath;
            return mediapeek::ExecuteVideoTranscode(cropRequest, cancelled, [](int) {}, result);
        };

    int32_t matrix90[9]{};
    av_display_rotation_set(matrix90, 90);
    const std::wstring rotated90Path = TestPath(L"rotated90.mp4");
    Expect(GenerateFixture(rotated90Path, matrix90, false, error), "rotation 90 fixture");
    mediapeek::VideoProbeInfo rotated90Probe;
    Expect(mediapeek::ProbeVideoFile(rotated90Path, 10, rotated90Probe, error),
           "rotation 90 probe");
    Expect(rotated90Probe.editable, "rotation 90 editable");
    Expect(rotated90Probe.rotationDegrees == 90 &&
               rotated90Probe.displayTransform ==
                   mediapeek::VideoDisplayTransform::TransposeClock,
           "rotation 90 transform");
    Expect(rotated90Probe.displayWidth == 240 && rotated90Probe.displayHeight == 320,
           "rotation 90 display size");
    Expect(rotated90Probe.overwriteCompatible, "rotation 90 overwrite compatible");
    const std::wstring rotated90Output = TestPath(L"rotated90-out.mp4");
    mediapeek::VideoExportOutcome rotated90Outcome;
    Expect(transcodeCropFixture(rotated90Path, rotated90Probe, rotated90Output,
                                rotated90Outcome),
           "rotation 90 transcode");
    mediapeek::VideoProbeInfo rotated90OutputProbe;
    Expect(mediapeek::ProbeVideoFile(rotated90Output, 11, rotated90OutputProbe, error),
           "rotation 90 output probe");
    Expect(rotated90OutputProbe.displayWidth == 120 &&
               rotated90OutputProbe.displayHeight == 160,
           "rotation 90 output size");
    Expect(rotated90OutputProbe.rotationDegrees == 0 &&
               rotated90OutputProbe.displayTransform ==
                   mediapeek::VideoDisplayTransform::None,
           "rotation 90 baked");
    int rot90Red = 0;
    int rot90Green = 0;
    int rot90Blue = 0;
    Expect(ReadCenterColor(rotated90Output, rot90Red, rot90Green, rot90Blue, error) &&
               MatchesColor(rot90Red, rot90Green, rot90Blue, QuadrantColor::Blue),
           "rotation 90 content");

    int32_t matrix180[9]{};
    av_display_rotation_set(matrix180, 180);
    const std::wstring rotated180Path = TestPath(L"rotated180.mp4");
    Expect(GenerateFixture(rotated180Path, matrix180, false, error), "rotation 180 fixture");
    mediapeek::VideoProbeInfo rotated180Probe;
    Expect(mediapeek::ProbeVideoFile(rotated180Path, 12, rotated180Probe, error),
           "rotation 180 probe");
    Expect(rotated180Probe.rotationDegrees == 180 &&
               rotated180Probe.displayTransform ==
                   mediapeek::VideoDisplayTransform::Rotate180,
           "rotation 180 transform");
    Expect(rotated180Probe.displayWidth == 320 && rotated180Probe.displayHeight == 240,
           "rotation 180 display size");
    const std::wstring rotated180Output = TestPath(L"rotated180-out.mp4");
    mediapeek::VideoExportOutcome rotated180Outcome;
    Expect(transcodeCropFixture(rotated180Path, rotated180Probe, rotated180Output,
                                rotated180Outcome),
           "rotation 180 transcode");
    mediapeek::VideoProbeInfo rotated180OutputProbe;
    Expect(mediapeek::ProbeVideoFile(rotated180Output, 13, rotated180OutputProbe, error),
           "rotation 180 output probe");
    Expect(rotated180OutputProbe.displayWidth == 160 &&
               rotated180OutputProbe.displayHeight == 120,
           "rotation 180 output size");
    int rot180Red = 0;
    int rot180Green = 0;
    int rot180Blue = 0;
    Expect(ReadCenterColor(rotated180Output, rot180Red, rot180Green, rot180Blue, error) &&
               MatchesColor(rot180Red, rot180Green, rot180Blue, QuadrantColor::Yellow),
           "rotation 180 content");

    int32_t matrix270[9]{};
    av_display_rotation_set(matrix270, 270);
    const std::wstring rotated270Path = TestPath(L"rotated270.mp4");
    Expect(GenerateFixture(rotated270Path, matrix270, false, error), "rotation 270 fixture");
    mediapeek::VideoProbeInfo rotated270Probe;
    Expect(mediapeek::ProbeVideoFile(rotated270Path, 14, rotated270Probe, error),
           "rotation 270 probe");
    Expect(rotated270Probe.rotationDegrees == 270 &&
               rotated270Probe.displayTransform ==
                   mediapeek::VideoDisplayTransform::TransposeCClock,
           "rotation 270 transform");
    Expect(rotated270Probe.displayWidth == 240 && rotated270Probe.displayHeight == 320,
           "rotation 270 display size");
    const std::wstring rotated270Output = TestPath(L"rotated270-out.mp4");
    mediapeek::VideoExportOutcome rotated270Outcome;
    Expect(transcodeCropFixture(rotated270Path, rotated270Probe, rotated270Output,
                                rotated270Outcome),
           "rotation 270 transcode");
    mediapeek::VideoProbeInfo rotated270OutputProbe;
    Expect(mediapeek::ProbeVideoFile(rotated270Output, 15, rotated270OutputProbe, error),
           "rotation 270 output probe");
    Expect(rotated270OutputProbe.displayWidth == 120 &&
               rotated270OutputProbe.displayHeight == 160,
           "rotation 270 output size");
    int rot270Red = 0;
    int rot270Green = 0;
    int rot270Blue = 0;
    Expect(ReadCenterColor(rotated270Output, rot270Red, rot270Green, rot270Blue, error) &&
               MatchesColor(rot270Red, rot270Green, rot270Blue, QuadrantColor::Green),
           "rotation 270 content");

    int32_t mirrorMatrix[9]{};
    av_display_rotation_set(mirrorMatrix, 0);
    av_display_matrix_flip(mirrorMatrix, 1, 0);
    const std::wstring mirrorPath = TestPath(L"mirror.mp4");
    Expect(GenerateFixture(mirrorPath, mirrorMatrix, false, error), "mirror fixture");
    mediapeek::VideoProbeInfo mirrorProbe;
    Expect(mediapeek::ProbeVideoFile(mirrorPath, 16, mirrorProbe, error), "mirror probe");
    Expect(mirrorProbe.mirrored && mirrorProbe.displayTransform ==
                                       mediapeek::VideoDisplayTransform::FlipHorizontal,
           "mirror transform");
    Expect(!mirrorProbe.overwriteCompatible, "mirror blocks overwrite");
    const std::wstring mirrorOutput = TestPath(L"mirror-out.mp4");
    mediapeek::VideoExportOutcome mirrorOutcome;
    Expect(transcodeCropFixture(mirrorPath, mirrorProbe, mirrorOutput, mirrorOutcome),
           "mirror transcode");
    mediapeek::VideoProbeInfo mirrorOutputProbe;
    Expect(mediapeek::ProbeVideoFile(mirrorOutput, 17, mirrorOutputProbe, error),
           "mirror output probe");
    Expect(mirrorOutputProbe.displayWidth == 160 && mirrorOutputProbe.displayHeight == 120,
           "mirror output size");
    int mirrorRed = 0;
    int mirrorGreen = 0;
    int mirrorBlue = 0;
    Expect(ReadCenterColor(mirrorOutput, mirrorRed, mirrorGreen, mirrorBlue, error) &&
               MatchesColor(mirrorRed, mirrorGreen, mirrorBlue, QuadrantColor::Green),
           "mirror content");

    int32_t rotateHFlip[9]{};
    av_display_rotation_set(rotateHFlip, 90);
    av_display_matrix_flip(rotateHFlip, 1, 0);
    const std::wstring rotateHFlipPath = TestPath(L"rotated90-hflip.mp4");
    Expect(GenerateFixture(rotateHFlipPath, rotateHFlip, false, error),
           "rotation flip fixture");
    mediapeek::VideoProbeInfo rotateHFlipProbe;
    Expect(mediapeek::ProbeVideoFile(rotateHFlipPath, 20, rotateHFlipProbe, error),
           "rotation flip probe");
    Expect(rotateHFlipProbe.displayTransform ==
               mediapeek::VideoDisplayTransform::TransposeCClockFlip,
           "rotation flip transform");
    const std::wstring rotateHFlipOutput = TestPath(L"rotated90-hflip-out.mp4");
    mediapeek::VideoExportOutcome rotateHFlipOutcome;
    Expect(transcodeCropFixture(rotateHFlipPath, rotateHFlipProbe, rotateHFlipOutput,
                                rotateHFlipOutcome),
           "rotation flip transcode");
    int rotateHFlipRed = 0;
    int rotateHFlipGreen = 0;
    int rotateHFlipBlue = 0;
    Expect(ReadCenterColor(rotateHFlipOutput, rotateHFlipRed, rotateHFlipGreen,
                           rotateHFlipBlue, error) &&
               MatchesColor(rotateHFlipRed, rotateHFlipGreen, rotateHFlipBlue,
                            QuadrantColor::Red),
           "rotation flip content");

    int32_t rotateVFlip[9]{};
    av_display_rotation_set(rotateVFlip, 90);
    av_display_matrix_flip(rotateVFlip, 0, 1);
    const std::wstring rotateVFlipPath = TestPath(L"rotated90-vflip.mp4");
    Expect(GenerateFixture(rotateVFlipPath, rotateVFlip, false, error),
           "rotation vflip fixture");
    mediapeek::VideoProbeInfo rotateVFlipProbe;
    Expect(mediapeek::ProbeVideoFile(rotateVFlipPath, 21, rotateVFlipProbe, error),
           "rotation vflip probe");
    Expect(rotateVFlipProbe.displayTransform ==
               mediapeek::VideoDisplayTransform::TransposeClockFlip,
           "rotation vflip transform");
    const std::wstring rotateVFlipOutput = TestPath(L"rotated90-vflip-out.mp4");
    mediapeek::VideoExportOutcome rotateVFlipOutcome;
    Expect(transcodeCropFixture(rotateVFlipPath, rotateVFlipProbe, rotateVFlipOutput,
                                rotateVFlipOutcome),
           "rotation vflip transcode");
    int rotateVFlipRed = 0;
    int rotateVFlipGreen = 0;
    int rotateVFlipBlue = 0;
    Expect(ReadCenterColor(rotateVFlipOutput, rotateVFlipRed, rotateVFlipGreen,
                           rotateVFlipBlue, error) &&
               MatchesColor(rotateVFlipRed, rotateVFlipGreen, rotateVFlipBlue,
                            QuadrantColor::Yellow),
           "rotation vflip content");

    const std::wstring vfrPath = TestPath(L"vfr.mp4");
    Expect(GenerateFixture(vfrPath, nullptr, true, error), "vfr fixture");
    mediapeek::VideoProbeInfo vfrProbe;
    Expect(mediapeek::ProbeVideoFile(vfrPath, 22, vfrProbe, error), "vfr probe");
    std::printf("vfr flag: %d frame rate: %.3f duration: %.3f\n", vfrProbe.vfr ? 1 : 0,
                vfrProbe.averageFrameRate, vfrProbe.duration);
    mediapeek::VideoEditState vfrState;
    vfrState.hasTrim = true;
    vfrState.trimIn = 0.5;
    vfrState.trimOut = 2.0;
    const std::wstring vfrOutput = TestPath(L"vfr-out.mp4");
    mediapeek::VideoExportRequest vfrRequest;
    Expect(mediapeek::BuildVideoExportRequest(vfrPath, vfrOutput, vfrProbe, vfrState,
                                              vfrRequest, error),
           "vfr request");
    vfrRequest.tempPath = vfrOutput;
    mediapeek::VideoExportOutcome vfrOutcome;
    Expect(mediapeek::ExecuteVideoTranscode(vfrRequest, cancelled, [](int) {}, vfrOutcome),
           "vfr transcode");
    std::vector<int64_t> timestamps;
    Expect(ReadVideoPacketPts(vfrOutput, timestamps, error), "vfr timestamps");    int64_t minDelta = INT64_MAX;
    int64_t maxDelta = 0;
    for (size_t index = 1; index < timestamps.size(); ++index) {
        const int64_t delta = timestamps[index] - timestamps[index - 1];
        if (delta > 0) {
            minDelta = std::min(minDelta, delta);
            maxDelta = std::max(maxDelta, delta);
        }
    }
    std::printf("vfr output frames: %d min delta: %lld max delta: %lld\n",
                static_cast<int>(timestamps.size()), static_cast<long long>(minDelta),
                static_cast<long long>(maxDelta));
    Expect(timestamps.size() >= 40, "vfr frame count");
    Expect(minDelta <= 22 && maxDelta >= 45, "vfr intervals preserved");
    mediapeek::VideoProbeInfo vfrOutputProbe;
    Expect(mediapeek::ProbeVideoFile(vfrOutput, 23, vfrOutputProbe, error),
           "vfr output probe");
    Expect(std::abs(vfrOutputProbe.duration - 1.5) < 0.12, "vfr output duration");

    const std::wstring overwritePath = TestPath(L"overwrite.mp4");
    Expect(CopyFileW(fixture.c_str(), overwritePath.c_str(), FALSE) != FALSE,
           "overwrite fixture copied");
    mediapeek::SourceLock sourceLock;
    Expect(sourceLock.Open(overwritePath, error), "overwrite source locked");
    mediapeek::VideoProbeInfo overwriteProbe;
    Expect(mediapeek::ProbeVideoFile(overwritePath, 30, overwriteProbe, error),
           "overwrite probe");
    mediapeek::VideoEditState overwriteState;
    overwriteState.hasTrim = true;
    overwriteState.trimIn = 0.5;
    overwriteState.trimOut = 2.5;
    mediapeek::VideoExportRequest overwriteRequest;
    Expect(mediapeek::BuildVideoExportRequest(overwritePath, overwritePath, overwriteProbe,
                                              overwriteState, overwriteRequest, error),
           "overwrite request");
    Expect(overwriteRequest.overwrite, "overwrite request flag");
    overwriteRequest.tempPath =
        mediapeek::MakeSiblingTempPath(overwritePath, L"edit", L".mp4");
    mediapeek::VideoExportOutcome overwriteOutcome;
    Expect(mediapeek::ExecuteVideoTranscode(overwriteRequest, cancelled, [](int) {},
                                            overwriteOutcome),
           "overwrite transcode");
    Expect(mediapeek::CommitOverwrite(sourceLock, overwriteRequest.tempPath, error),
           "overwrite commit");
    mediapeek::VideoProbeInfo overwrittenProbe;
    Expect(mediapeek::ProbeVideoFile(overwritePath, 31, overwrittenProbe, error),
           "overwritten probe");
    Expect(overwrittenProbe.displayWidth == 320 && overwrittenProbe.displayHeight == 240,
           "overwritten size");
    Expect(std::abs(overwrittenProbe.duration - 2.0) < 0.08, "overwritten duration");

    const std::wstring saveAsPath = TestPath(L"saved.mp4");
    mediapeek::VideoEditState saveAsState;
    saveAsState.hasCrop = true;
    saveAsState.crop = mediapeek::VideoCropRect{0.25f, 0.25f, 0.75f, 0.75f};
    mediapeek::VideoExportRequest saveAsRequest;
    Expect(mediapeek::BuildVideoExportRequest(fixture, saveAsPath, sourceProbe, saveAsState,
                                              saveAsRequest, error),
           "save as request");
    Expect(!saveAsRequest.overwrite, "save as flag");
    saveAsRequest.tempPath =
        mediapeek::MakeSiblingTempPath(saveAsPath, L"edit", L".mp4");
    mediapeek::VideoExportOutcome saveAsOutcome;
    Expect(mediapeek::ExecuteVideoTranscode(saveAsRequest, cancelled, [](int) {},
                                            saveAsOutcome),
           "save as transcode");
    Expect(mediapeek::CommitNewFile(saveAsRequest.tempPath, saveAsPath, error),
           "save as commit");
    mediapeek::VideoProbeInfo saveAsProbe;
    Expect(mediapeek::ProbeVideoFile(saveAsPath, 32, saveAsProbe, error), "saved probe");
    Expect(saveAsProbe.displayWidth == 160 && saveAsProbe.displayHeight == 120,
           "saved size");

    // 模拟生产导出线程：工作线程内初始化 COM MTA，验证 MF 编码器可用。
    const std::wstring workerPath = TestPath(L"worker.mp4");
    mediapeek::VideoEditState workerState;
    workerState.hasTrim = true;
    workerState.trimIn = 0.25;
    workerState.trimOut = 1.25;
    mediapeek::VideoExportRequest workerRequest;
    Expect(mediapeek::BuildVideoExportRequest(fixture, workerPath, sourceProbe, workerState,
                                              workerRequest, error),
           "worker request");
    workerRequest.tempPath = mediapeek::MakeSiblingTempPath(workerPath, L"edit", L".mp4");
    mediapeek::VideoExportOutcome workerOutcome;
    std::atomic<bool> workerCancel{false};
    std::thread worker([&] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        mediapeek::VideoExportOutcome outcome;
        ExecuteVideoTranscode(workerRequest, workerCancel, [](int) {}, outcome);
        workerOutcome = outcome;
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
    });
    worker.join();
    Expect(workerOutcome.ok, "worker thread transcode");
    Expect(mediapeek::CommitNewFile(workerRequest.tempPath, workerPath, error),
           "worker commit");

    const std::wstring offsetPath = TestPath(L"offset.mp4");
    Expect(GenerateFixture(offsetPath, nullptr, false, error, 2000),
           "offset fixture generated");
    mediapeek::VideoProbeInfo offsetProbe;
    Expect(mediapeek::ProbeVideoFile(offsetPath, 40, offsetProbe, error), "offset probe");
    std::printf("offset start time: %.3f duration: %.3f\n", offsetProbe.startTime,
                offsetProbe.duration);
    mediapeek::VideoEditState offsetState;
    offsetState.hasTrim = true;
    offsetState.trimIn = 0.5;
    offsetState.trimOut = 2.5;
    const std::wstring offsetOutput = TestPath(L"offset-out.mp4");
    mediapeek::VideoExportRequest offsetRequest;
    Expect(mediapeek::BuildVideoExportRequest(offsetPath, offsetOutput, offsetProbe,
                                              offsetState, offsetRequest, error),
           "offset request");
    offsetRequest.tempPath = offsetOutput;
    mediapeek::VideoExportOutcome offsetOutcome;
    Expect(mediapeek::ExecuteVideoTranscode(offsetRequest, cancelled, [](int) {},
                                            offsetOutcome),
           "offset transcode");
    mediapeek::VideoProbeInfo offsetOutputProbe;
    Expect(mediapeek::ProbeVideoFile(offsetOutput, 41, offsetOutputProbe, error),
           "offset output probe");
    Expect(std::abs(offsetOutputProbe.duration - 2.0) < 0.1, "offset output duration");
    int64_t offsetVideoMs = 0;
    int64_t offsetAudioMs = 0;
    Expect(ReadFirstPacketPts(offsetOutput, offsetVideoMs, offsetAudioMs, error),
           "offset output start");
    Expect(std::abs(offsetVideoMs) <= 1 && offsetAudioMs != INT64_MIN &&
               std::abs(offsetAudioMs - offsetVideoMs) <= 40,
           "offset output aligned");

    // 音轨从 0 开始、视频从 2 秒开始：媒体零点必须取首个视频帧而非容器起点。
    const std::wstring leadAudioPath = TestPath(L"lead-audio.mp4");
    Expect(GenerateFixture(leadAudioPath, nullptr, false, error, 2000, 0),
           "lead audio fixture generated");
    mediapeek::VideoProbeInfo leadAudioProbe;
    Expect(mediapeek::ProbeVideoFile(leadAudioPath, 42, leadAudioProbe, error),
           "lead audio probe");
    int64_t leadVideoMs = 0;
    int64_t leadAudioMs = 0;
    Expect(ReadFirstPacketPts(leadAudioPath, leadVideoMs, leadAudioMs, error),
           "lead audio source start");
    std::printf("lead audio source video: %lld ms audio: %lld ms\n",
                static_cast<long long>(leadVideoMs), static_cast<long long>(leadAudioMs));
    mediapeek::VideoEditState leadAudioState;
    leadAudioState.hasTrim = true;
    leadAudioState.trimIn = 0.5;
    leadAudioState.trimOut = 2.5;
    const std::wstring leadAudioOutput = TestPath(L"lead-audio-out.mp4");
    mediapeek::VideoExportRequest leadAudioRequest;
    Expect(mediapeek::BuildVideoExportRequest(leadAudioPath, leadAudioOutput,
                                              leadAudioProbe, leadAudioState,
                                              leadAudioRequest, error),
           "lead audio request");
    leadAudioRequest.tempPath = leadAudioOutput;
    mediapeek::VideoExportOutcome leadAudioOutcome;
    Expect(mediapeek::ExecuteVideoTranscode(leadAudioRequest, cancelled, [](int) {},
                                            leadAudioOutcome),
           "lead audio transcode");
    mediapeek::VideoProbeInfo leadAudioOutputProbe;
    Expect(mediapeek::ProbeVideoFile(leadAudioOutput, 43, leadAudioOutputProbe, error),
           "lead audio output probe");
    Expect(std::abs(leadAudioOutputProbe.duration - 2.0) < 0.12,
           "lead audio output duration");

    // 视频从 0 开始、音轨从 2 秒开始：导出后音频必须保留 1.5 秒静音，
    // 不能把本应延迟的声音直接放到时间 0。
    const std::wstring delayedAudioPath = TestPath(L"delayed-audio.mp4");
    Expect(GenerateFixture(delayedAudioPath, nullptr, false, error, 0, 2000),
           "delayed audio fixture generated");
    mediapeek::VideoProbeInfo delayedAudioProbe;
    Expect(mediapeek::ProbeVideoFile(delayedAudioPath, 44, delayedAudioProbe, error),
           "delayed audio probe");
    mediapeek::VideoEditState delayedAudioState;
    delayedAudioState.hasTrim = true;
    delayedAudioState.trimIn = 0.5;
    delayedAudioState.trimOut = 2.5;
    const std::wstring delayedAudioOutput = TestPath(L"delayed-audio-out.mp4");
    mediapeek::VideoExportRequest delayedAudioRequest;
    Expect(mediapeek::BuildVideoExportRequest(delayedAudioPath, delayedAudioOutput,
                                              delayedAudioProbe, delayedAudioState,
                                              delayedAudioRequest, error),
           "delayed audio request");
    delayedAudioRequest.tempPath = delayedAudioOutput;
    mediapeek::VideoExportOutcome delayedAudioOutcome;
    Expect(mediapeek::ExecuteVideoTranscode(delayedAudioRequest, cancelled, [](int) {},
                                            delayedAudioOutcome),
           "delayed audio transcode");
    mediapeek::VideoProbeInfo delayedAudioOutputProbe;
    Expect(mediapeek::ProbeVideoFile(delayedAudioOutput, 45, delayedAudioOutputProbe, error),
           "delayed audio output probe");
    Expect(std::abs(delayedAudioOutputProbe.duration - 2.0) < 0.12,
           "delayed audio output duration");
    int64_t firstAudibleMs = -1;
    Expect(ReadFirstAudibleAudioMs(delayedAudioOutput, firstAudibleMs, error),
           "delayed audio decode");
    std::printf("delayed audio first audible: %lld ms\n",
                static_cast<long long>(firstAudibleMs));
    Expect(firstAudibleMs >= 1400 && firstAudibleMs <= 1700,
           "delayed audio kept silent lead-in");

    const std::wstring cancelOutput = TestPath(L"cancel.mp4");
    mediapeek::VideoExportRequest cancelRequest = request;
    cancelRequest.tempPath = cancelOutput;
    mediapeek::VideoExportOutcome cancelOutcome;
    const bool cancelResult = mediapeek::ExecuteVideoTranscode(
        cancelRequest, cancelled,
        [&cancelled](int percent) {
            if (percent >= 1) {
                cancelled.store(true);
            }
        },
        cancelOutcome);
    Expect(!cancelResult && cancelOutcome.cancelled, "transcode cancellation");
    Expect(GetFileAttributesW(cancelOutput.c_str()) == INVALID_FILE_ATTRIBUTES,
           "cancelled temporary removed");

    DeleteFileW(fixture.c_str());
    DeleteFileW(output.c_str());
    DeleteFileW(rotated90Path.c_str());
    DeleteFileW(rotated90Output.c_str());
    DeleteFileW(rotated180Path.c_str());
    DeleteFileW(rotated180Output.c_str());
    DeleteFileW(rotated270Path.c_str());
    DeleteFileW(rotated270Output.c_str());
    DeleteFileW(mirrorPath.c_str());
    DeleteFileW(mirrorOutput.c_str());
    DeleteFileW(rotateHFlipPath.c_str());
    DeleteFileW(rotateHFlipOutput.c_str());
    DeleteFileW(rotateVFlipPath.c_str());
    DeleteFileW(rotateVFlipOutput.c_str());
    DeleteFileW(vfrPath.c_str());
    DeleteFileW(vfrOutput.c_str());
    DeleteFileW(overwritePath.c_str());
    DeleteFileW(saveAsPath.c_str());
    DeleteFileW(workerPath.c_str());
    DeleteFileW(offsetPath.c_str());
    DeleteFileW(offsetOutput.c_str());
    DeleteFileW(leadAudioPath.c_str());
    DeleteFileW(leadAudioOutput.c_str());
    DeleteFileW(delayedAudioPath.c_str());
    DeleteFileW(delayedAudioOutput.c_str());
    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    RemoveDirectoryW(g_testDirectory.c_str());
    if (failures == 0) {
        std::printf("All video tests passed\n");
        return 0;
    }
    std::printf("%d video test(s) failed\n", failures);
    return 1;
}
