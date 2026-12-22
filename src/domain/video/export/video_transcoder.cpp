#include "domain/video/export/video_transcoder.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/defs.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include "foundation/platform/path_utils.h"
#include "domain/video/edit/video_edit_state.h"
#include "domain/video/export/encoder_select.h"
#include "domain/video/export/ffmpeg_runtime.h"
#include "domain/video/export/ffmpeg_text.h"
#include "domain/video/export/filter_graph.h"
#include "domain/video/export/h264_encoder.h"

namespace mediapeek {
namespace {

int64_t BestPts(const AVFrame* frame) {
    return frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp
                                                          : frame->pts;
}

class TranscodeSession {
public:
    TranscodeSession(const VideoExportRequest& request, const std::atomic<bool>& cancelled,
                     const VideoExportProgress& progress, VideoExportOutcome& outcome)
        : request_(request), cancelled_(cancelled), progress_(progress), outcome_(outcome) {}

    ~TranscodeSession() {
        if (videoDecoder_ != nullptr) {
            avcodec_free_context(&videoDecoder_);
        }
        if (audioDecoder_ != nullptr) {
            avcodec_free_context(&audioDecoder_);
        }
        if (videoEncoder_ != nullptr) {
            avcodec_free_context(&videoEncoder_);
        }
        if (audioEncoder_ != nullptr) {
            avcodec_free_context(&audioEncoder_);
        }
        if (resampler_ != nullptr) {
            swr_free(&resampler_);
        }
        if (audioFifo_ != nullptr) {
            av_audio_fifo_free(audioFifo_);
        }
        CloseOutput();
        if (input_ != nullptr) {
            avformat_close_input(&input_);
        }
    }

    bool Run(std::wstring& error) {
        if (!OpenInput(error) || !PrepareVideo(error) || !PrepareAudio(error) ||
            !FindOrigin(error) || !OpenOutput(error) || !WriteHeader(error) ||
            !Transcode(error) || !FlushPipeline(error)) {
            return false;
        }
        if (av_write_trailer(output_) < 0) {
            error = L"无法完成视频文件写入";
            return false;
        }
        CloseOutput();
        outcome_.outputWidth = geometry_.outputWidth;
        outcome_.outputHeight = geometry_.outputHeight;
        outcome_.outputDuration = geometry_.outputDuration;
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (GetFileAttributesExW(request_.tempPath.c_str(), GetFileExInfoStandard, &attributes)) {
            outcome_.outputBytes =
                (static_cast<uint64_t>(attributes.nFileSizeHigh) << 32) |
                static_cast<uint64_t>(attributes.nFileSizeLow);
        }
        return true;
    }

    bool Cancelled() const { return cancelled_.load(); }

    void DeleteTempFile() const { DeleteFileW(request_.tempPath.c_str()); }

    void CloseOutput() {
        if (output_ != nullptr) {
            if (output_->pb != nullptr) {
                avio_closep(&output_->pb);
            }
            avformat_free_context(output_);
            output_ = nullptr;
        }
    }

private:
    bool OpenInput(std::wstring& error) {
        const int openResult = avformat_open_input(&input_, ToUtf8(request_.sourcePath).c_str(),
                                                   nullptr, nullptr);
        if (openResult < 0 || input_ == nullptr) {
            error = L"无法打开视频：" + AvErrorText(openResult);
            return false;
        }
        if (avformat_find_stream_info(input_, nullptr) < 0) {
            error = L"无法读取视频信息";
            return false;
        }
        videoIndex_ = av_find_best_stream(input_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (videoIndex_ >= 0 &&
            (input_->streams[videoIndex_]->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
            videoIndex_ = -1;
        }
        if (videoIndex_ < 0) {
            for (unsigned int index = 0; index < input_->nb_streams; ++index) {
                const AVStream* stream = input_->streams[index];
                if (stream != nullptr && stream->codecpar != nullptr &&
                    stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                    (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
                    videoIndex_ = static_cast<int>(index);
                    break;
                }
            }
        }
        if (videoIndex_ < 0) {
            error = L"未找到可解码的视频流";
            return false;
        }
        videoStream_ = input_->streams[videoIndex_];
        audioIndex_ = av_find_best_stream(input_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (audioIndex_ >= 0) {
            audioStream_ = input_->streams[audioIndex_];
        }
        // 媒体零点由 FindFirstVideoTime 以首个视频帧建立；此处仅保留 0 初始值。
        baseSeconds_ = 0.0;
        const double duration =
            videoStream_->duration != AV_NOPTS_VALUE
                ? videoStream_->duration * av_q2d(videoStream_->time_base)
                : request_.probe.duration;
        geometry_ = ComputeVideoEditGeometry(request_.state, request_.probe.displayWidth,
                                             request_.probe.displayHeight, duration,
                                             request_.probe.averageFrameRate);
        if (geometry_.outputWidth <= 0 || geometry_.outputHeight <= 0 ||
            geometry_.outputDuration <= 0.0) {
            error = L"视频编辑参数无效";
            return false;
        }
        trimIn_ = request_.state.hasTrim ? request_.state.trimIn : 0.0;
        trimOut_ = request_.state.hasTrim ? request_.state.trimOut : duration;
        if (trimOut_ <= trimIn_) {
            error = L"截取范围无效";
            return false;
        }
        return true;
    }

    bool PrepareVideo(std::wstring& error) {
        const AVCodec* decoder = avcodec_find_decoder(videoStream_->codecpar->codec_id);
        if (decoder == nullptr) {
            error = L"缺少视频解码器";
            return false;
        }
        videoDecoder_ = avcodec_alloc_context3(decoder);
        if (videoDecoder_ == nullptr ||
            avcodec_parameters_to_context(videoDecoder_, videoStream_->codecpar) < 0 ||
            avcodec_open2(videoDecoder_, decoder, nullptr) < 0) {
            error = L"无法初始化视频解码器";
            return false;
        }

        const double frameRate =
            request_.probe.averageFrameRate > 0.0 ? request_.probe.averageFrameRate : 30.0;
        H264EncoderSettings settings;
        settings.width = geometry_.outputWidth;
        settings.height = geometry_.outputHeight;
        settings.bitrate = ComputeVideoTargetBitrate(
            geometry_.outputWidth, geometry_.outputHeight, frameRate,
            request_.probe.sourceVideoBitrate);
        settings.frameRate = frameRate;
        settings.colorRange = request_.probe.colorRange;
        settings.colorSpace = request_.probe.colorSpace;
        settings.colorPrimaries = request_.probe.colorPrimaries;
        settings.colorTrc = request_.probe.colorTrc;
        videoEncoder_ = OpenH264MfEncoder(settings, error);
        if (videoEncoder_ == nullptr) {
            return false;
        }

        const AVRational sampleAspect =
            av_guess_sample_aspect_ratio(input_, videoStream_, nullptr);
        if (!BuildVideoFilterGraph(videoStream_->codecpar->width,
                                   videoStream_->codecpar->height,
                                   videoStream_->codecpar->format,
                                   videoStream_->time_base, sampleAspect,
                                   request_.probe.displayTransform, geometry_.crop, filters_,
                                   error)) {
            return false;
        }
        return true;
    }

    bool PrepareAudio(std::wstring& error) {
        if (audioStream_ == nullptr) {
            return true;
        }
        const AVCodec* decoder = avcodec_find_decoder(audioStream_->codecpar->codec_id);
        if (decoder == nullptr) {
            error = L"缺少音频解码器";
            return false;
        }
        audioDecoder_ = avcodec_alloc_context3(decoder);
        if (audioDecoder_ == nullptr ||
            avcodec_parameters_to_context(audioDecoder_, audioStream_->codecpar) < 0 ||
            avcodec_open2(audioDecoder_, decoder, nullptr) < 0) {
            error = L"无法初始化音频解码器";
            return false;
        }

        const AVCodec* encoder = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (encoder == nullptr) {
            error = L"缺少 AAC 编码器";
            return false;
        }
        audioEncoder_ = avcodec_alloc_context3(encoder);
        if (audioEncoder_ == nullptr) {
            error = L"无法创建音频编码器";
            return false;
        }
        audioEncoder_->sample_fmt = AV_SAMPLE_FMT_FLTP;
        audioEncoder_->sample_rate = audioDecoder_->sample_rate;
        if (audioDecoder_->ch_layout.nb_channels > 8) {
            // 超过 8 声道时统一降混为 5.1，避免原生 AAC 拒绝非常规布局。
            const AVChannelLayout surround = AV_CHANNEL_LAYOUT_5POINT1;
            av_channel_layout_copy(&audioEncoder_->ch_layout, &surround);
        } else {
            av_channel_layout_copy(&audioEncoder_->ch_layout, &audioDecoder_->ch_layout);
        }
        const int channels = audioEncoder_->ch_layout.nb_channels;
        audioEncoder_->bit_rate = channels > 2 ? 384'000 : 192'000;
        audioEncoder_->time_base = AVRational{1, audioEncoder_->sample_rate};
        audioEncoder_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(audioEncoder_, encoder, nullptr) < 0) {
            error = L"无法打开 AAC 编码器";
            return false;
        }
        if (audioEncoder_->frame_size <= 0) {
            error = L"AAC 编码器帧尺寸无效";
            return false;
        }

        SwrContext* resampler = nullptr;
        if (swr_alloc_set_opts2(&resampler, &audioEncoder_->ch_layout,
                                audioEncoder_->sample_fmt, audioEncoder_->sample_rate,
                                &audioDecoder_->ch_layout, audioDecoder_->sample_fmt,
                                audioDecoder_->sample_rate, 0, nullptr) < 0 ||
            resampler == nullptr || swr_init(resampler) < 0) {
            if (resampler != nullptr) {
                swr_free(&resampler);
            }
            error = L"无法初始化音频重采样";
            return false;
        }
        resampler_ = resampler;
        audioFifo_ = av_audio_fifo_alloc(audioEncoder_->sample_fmt, channels,
                                         audioEncoder_->frame_size * 4);
        if (audioFifo_ == nullptr) {
            error = L"无法初始化音频缓冲";
            return false;
        }
        return true;
    }

    bool FindFirstVideoTime(std::wstring& error) {
        // 以首个实际视频帧作为媒体原点，避免音轨前导或容器偏移被当成截取零点。
        if (!SeekTo(0, error)) {
            error.clear();
            int64_t target = 0;
            if (input_->start_time != AV_NOPTS_VALUE) {
                target = av_rescale_q(input_->start_time, AV_TIME_BASE_Q,
                                      videoStream_->time_base);
            }
            if (!SeekTo(target, error)) {
                return false;
            }
        }
        avcodec_flush_buffers(videoDecoder_);
        AVPacket* packet = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        bool found = false;
        while (packet != nullptr && frame != nullptr && av_read_frame(input_, packet) >= 0) {
            if (packet->stream_index != videoIndex_) {
                av_packet_unref(packet);
                continue;
            }
            if (avcodec_send_packet(videoDecoder_, packet) >= 0) {
                while (avcodec_receive_frame(videoDecoder_, frame) == 0) {
                    const int64_t pts = BestPts(frame);
                    if (pts != AV_NOPTS_VALUE) {
                        baseSeconds_ = pts * av_q2d(videoStream_->time_base);
                        found = true;
                    }
                    av_frame_unref(frame);
                    if (found) {
                        break;
                    }
                }
            }
            av_packet_unref(packet);
            if (found) {
                break;
            }
        }
        av_packet_free(&packet);
        av_frame_free(&frame);
        if (!found) {
            error = L"无法确定视频起始时间";
            return false;
        }
        avcodec_flush_buffers(videoDecoder_);
        return true;
    }

    bool FindOrigin(std::wstring& error) {
        if (!FindFirstVideoTime(error)) {
            return false;
        }
        const double absoluteIn = baseSeconds_ + trimIn_;
        seekTargetPts_ =
            absoluteIn > 0.0
                ? static_cast<int64_t>(
                      std::llround(absoluteIn / av_q2d(videoStream_->time_base)))
                : 0;
        if (!SeekTo(seekTargetPts_, error)) {
            return false;
        }
        avcodec_flush_buffers(videoDecoder_);

        AVPacket* packet = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        bool found = false;
        while (packet != nullptr && frame != nullptr && av_read_frame(input_, packet) >= 0) {
            if (packet->stream_index != videoIndex_) {
                av_packet_unref(packet);
                continue;
            }
            if (avcodec_send_packet(videoDecoder_, packet) >= 0) {
                while (avcodec_receive_frame(videoDecoder_, frame) == 0) {
                    const int64_t pts = BestPts(frame);
                    if (pts != AV_NOPTS_VALUE) {
                        const double seconds = pts * av_q2d(videoStream_->time_base);
                        if (seconds + 1e-6 >= absoluteIn) {
                            originPts_ = pts;
                            originSeconds_ = seconds;
                            found = true;
                        }
                    }
                    av_frame_unref(frame);
                    if (found) {
                        break;
                    }
                }
            }
            av_packet_unref(packet);
            if (found) {
                break;
            }
        }
        av_packet_free(&packet);
        av_frame_free(&frame);
        if (!found) {
            error = L"截取起点超出视频时长";
            return false;
        }
        avcodec_flush_buffers(videoDecoder_);
        return SeekTo(seekTargetPts_, error);
    }

    bool SeekTo(int64_t targetPts, std::wstring& error) {
        const int result = avformat_seek_file(input_, videoIndex_, INT64_MIN, targetPts,
                                              targetPts, AVSEEK_FLAG_BACKWARD);
        if (result < 0) {
            error = L"无法定位到截取起点";
            return false;
        }
        if (audioDecoder_ != nullptr) {
            avcodec_flush_buffers(audioDecoder_);
        }
        avcodec_flush_buffers(videoDecoder_);
        return true;
    }

    bool OpenOutput(std::wstring& error) {
        const std::string path = ToUtf8(request_.tempPath);
        if (avformat_alloc_output_context2(&output_, nullptr, "mp4", path.c_str()) < 0 ||
            output_ == nullptr) {
            error = L"无法创建视频封装器";
            return false;
        }
        videoOutput_ = avformat_new_stream(output_, nullptr);
        if (videoOutput_ == nullptr ||
            avcodec_parameters_from_context(videoOutput_->codecpar, videoEncoder_) < 0) {
            error = L"无法创建视频流";
            return false;
        }
        videoOutput_->time_base = videoEncoder_->time_base;
        if (audioEncoder_ != nullptr) {
            audioOutput_ = avformat_new_stream(output_, nullptr);
            if (audioOutput_ == nullptr ||
                avcodec_parameters_from_context(audioOutput_->codecpar, audioEncoder_) < 0) {
                error = L"无法创建音频流";
                return false;
            }
            audioOutput_->time_base = audioEncoder_->time_base;
        }
        if ((output_->oformat->flags & AVFMT_NOFILE) == 0) {
            if (avio_open(&output_->pb, path.c_str(), AVIO_FLAG_WRITE) < 0) {
                error = L"无法写入目标文件";
                return false;
            }
        }
        return true;
    }

    bool WriteHeader(std::wstring& error) {
        AVDictionary* options = nullptr;
        av_dict_set(&options, "movflags", "+faststart", 0);
        const int result = avformat_write_header(output_, &options);
        av_dict_free(&options);
        if (result < 0) {
            error = L"无法写入视频头：" + AvErrorText(result);
            return false;
        }
        return true;
    }

    bool Transcode(std::wstring& error) {
        AVPacket* packet = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        AVFrame* filtered = av_frame_alloc();
        if (packet == nullptr || frame == nullptr || filtered == nullptr) {
            av_packet_free(&packet);
            av_frame_free(&frame);
            av_frame_free(&filtered);
            error = L"无法分配转码缓冲";
            return false;
        }

        bool videoDone = false;
        bool audioDone = audioStream_ == nullptr;
        bool ok = true;
        while (ok && !Cancelled() && !(videoDone && audioDone)) {
            const int readResult = av_read_frame(input_, packet);
            if (readResult == AVERROR_EOF) {
                break;
            }
            if (readResult < 0) {
                error = L"读取视频数据失败：" + AvErrorText(readResult);
                ok = false;
                break;
            }
            if (packet->stream_index == videoIndex_ && !videoDone) {
                ok = ProcessVideoPacket(packet, frame, filtered, videoDone, error);
            } else if (packet->stream_index == audioIndex_ && !audioDone) {
                ok = ProcessAudioPacket(packet, frame, audioDone, error);
            }
            av_packet_unref(packet);
        }
        av_packet_free(&packet);
        av_frame_free(&frame);
        av_frame_free(&filtered);
        if (!ok) {
            return false;
        }
        if (Cancelled()) {
            return false;
        }
        return true;
    }

    bool ProcessVideoPacket(AVPacket* packet, AVFrame* frame, AVFrame* filtered,
                            bool& videoDone, std::wstring& error) {
        if (avcodec_send_packet(videoDecoder_, packet) < 0) {
            return true;  // 坏包不终止整段导出，由后续解码与 EOF 判定结果。
        }
        while (avcodec_receive_frame(videoDecoder_, frame) == 0) {
            const int64_t pts = BestPts(frame);
            if (pts == AV_NOPTS_VALUE) {
                av_frame_unref(frame);
                continue;
            }
            const double seconds = pts * av_q2d(videoStream_->time_base);
            if (seconds + 1e-6 < originSeconds_) {
                av_frame_unref(frame);
                continue;
            }
            if (seconds - baseSeconds_ > trimOut_ + 1e-6) {
                videoDone = true;
                av_frame_unref(frame);
                break;
            }
            frame->pts = pts;
            if (av_buffersrc_add_frame_flags(filters_.source, frame,
                                             AV_BUFFERSRC_FLAG_KEEP_REF) < 0) {
                error = L"无法向滤镜送入视频帧";
                av_frame_unref(frame);
                return false;
            }
            av_frame_unref(frame);
            while (av_buffersink_get_frame(filters_.sink, filtered) == 0) {
                const int64_t sourcePts = filtered->pts;
                const double processed =
                    static_cast<double>(sourcePts - originPts_) *
                    av_q2d(videoStream_->time_base);
                filtered->pts = av_rescale_q(sourcePts - originPts_,
                                             videoStream_->time_base,
                                             videoEncoder_->time_base);
                filtered->pkt_dts = filtered->pts;
                if (!EncodeFrame(videoEncoder_, videoOutput_, filtered, error)) {
                    av_frame_unref(filtered);
                    return false;
                }
                av_frame_unref(filtered);
                if (!ReportProgress(processed)) {
                    return false;
                }
            }
        }
        return true;
    }

    bool ProcessAudioPacket(AVPacket* packet, AVFrame* frame, bool& audioDone,
                            std::wstring& error) {
        if (avcodec_send_packet(audioDecoder_, packet) < 0) {
            return true;
        }
        while (avcodec_receive_frame(audioDecoder_, frame) == 0) {
            if (frame->pts != AV_NOPTS_VALUE) {
                const double seconds = frame->pts * av_q2d(audioStream_->time_base);
                if (seconds - baseSeconds_ > trimOut_ + 1e-6) {
                    audioDone = true;
                    av_frame_unref(frame);
                    break;
                }
            }
            if (!ProcessAudioFrame(frame, error)) {
                av_frame_unref(frame);
                return false;
            }
            av_frame_unref(frame);
        }
        return true;
    }

    bool AppendSilenceSamples(int64_t samples, std::wstring& error) {
        constexpr int64_t kChunkSamples = 4096;
        while (samples > 0) {
            const int chunk = static_cast<int>(std::min<int64_t>(samples, kChunkSamples));
            AVFrame* silence = av_frame_alloc();
            if (silence == nullptr) {
                error = L"无法分配静音帧";
                return false;
            }
            silence->format = audioEncoder_->sample_fmt;
            av_channel_layout_copy(&silence->ch_layout, &audioEncoder_->ch_layout);
            silence->sample_rate = audioEncoder_->sample_rate;
            silence->nb_samples = chunk;
            if (av_frame_get_buffer(silence, 0) < 0) {
                av_frame_free(&silence);
                error = L"无法分配静音缓冲";
                return false;
            }
            av_samples_set_silence(silence->extended_data, 0, chunk,
                                   audioEncoder_->ch_layout.nb_channels,
                                   audioEncoder_->sample_fmt);
            const int written = av_audio_fifo_write(
                audioFifo_, reinterpret_cast<void**>(silence->extended_data), chunk);
            av_frame_free(&silence);
            if (written < chunk) {
                error = L"静音缓冲写入失败";
                return false;
            }
            samples -= chunk;
        }
        return true;
    }

    bool ProcessAudioFrame(AVFrame* frame, std::wstring& error) {
        const int outputSamples = swr_get_out_samples(resampler_, frame->nb_samples);
        if (outputSamples <= 0) {
            return true;
        }
        AVFrame* converted = av_frame_alloc();
        if (converted == nullptr) {
            error = L"无法分配音频转换帧";
            return false;
        }
        converted->format = audioEncoder_->sample_fmt;
        av_channel_layout_copy(&converted->ch_layout, &audioEncoder_->ch_layout);
        converted->sample_rate = audioEncoder_->sample_rate;
        converted->nb_samples = outputSamples;
        if (av_frame_get_buffer(converted, 0) < 0) {
            av_frame_free(&converted);
            error = L"无法分配音频缓冲";
            return false;
        }
        const int convertedSamples =
            swr_convert(resampler_, converted->data, outputSamples,
                        (const uint8_t**)frame->extended_data, frame->nb_samples);
        if (convertedSamples < 0) {
            av_frame_free(&converted);
            error = L"音频重采样失败";
            return false;
        }
        converted->nb_samples = convertedSamples;

        const bool hasPts = frame->pts != AV_NOPTS_VALUE;
        double frameStart = 0.0;
        if (hasPts) {
            frameStart = frame->pts * av_q2d(audioStream_->time_base);
            if (frameStart > originSeconds_ + 1e-6) {
                // 音轨起始晚于视频原点时，先补对应时长静音，避免导出音频整体提前。
                const int64_t desiredStart = static_cast<int64_t>(std::llround(
                    (frameStart - originSeconds_) * audioEncoder_->sample_rate));
                if (desiredStart > audioTimelineSamples_ &&
                    !AppendSilenceSamples(desiredStart - audioTimelineSamples_, error)) {
                    av_frame_free(&converted);
                    return false;
                }
            }
        }

        if (av_audio_fifo_write(audioFifo_, reinterpret_cast<void**>(converted->extended_data),
                                convertedSamples) < convertedSamples) {
            av_frame_free(&converted);
            error = L"音频缓冲写入失败";
            return false;
        }
        av_frame_free(&converted);

        if (hasPts) {
            if (frameStart < originSeconds_) {
                const int64_t skip = static_cast<int64_t>(std::llround(
                    (originSeconds_ - frameStart) * audioEncoder_->sample_rate));
                const int available = av_audio_fifo_size(audioFifo_);
                const int drain = static_cast<int>(
                    std::clamp<int64_t>(skip, 0, static_cast<int64_t>(available)));
                if (drain > 0) {
                    av_audio_fifo_drain(audioFifo_, drain);
                }
            }
            const double frameEnd =
                frameStart + static_cast<double>(convertedSamples) / audioEncoder_->sample_rate;
            const int64_t endSample = static_cast<int64_t>(
                std::llround((frameEnd - originSeconds_) * audioEncoder_->sample_rate));
            audioTimelineSamples_ = std::max(audioTimelineSamples_, std::max<int64_t>(0, endSample));
        } else {
            audioTimelineSamples_ += convertedSamples;
        }
        while (av_audio_fifo_size(audioFifo_) >= audioEncoder_->frame_size) {
            AVFrame* output = av_frame_alloc();
            if (output == nullptr) {
                error = L"无法分配音频编码帧";
                return false;
            }
            output->format = audioEncoder_->sample_fmt;
            av_channel_layout_copy(&output->ch_layout, &audioEncoder_->ch_layout);
            output->sample_rate = audioEncoder_->sample_rate;
            output->nb_samples = audioEncoder_->frame_size;
            if (av_frame_get_buffer(output, 0) < 0 ||
                av_audio_fifo_read(audioFifo_,
                                   reinterpret_cast<void**>(output->extended_data),
                                   audioEncoder_->frame_size) < audioEncoder_->frame_size) {
                av_frame_free(&output);
                error = L"音频缓冲读取失败";
                return false;
            }
            output->pts = audioOutSamples_;
            audioOutSamples_ += audioEncoder_->frame_size;
            const bool ok = EncodeFrame(audioEncoder_, audioOutput_, output, error);
            av_frame_free(&output);
            if (!ok) {
                return false;
            }
        }
        return true;
    }

    bool FlushPipeline(std::wstring& error) {
        const int flushResult = av_buffersrc_add_frame_flags(filters_.source, nullptr, 0);
        if (flushResult < 0) {
            error = L"无法刷新视频滤镜";
            return false;
        }
        AVFrame* filtered = av_frame_alloc();
        if (filtered == nullptr) {
            error = L"无法分配视频刷新帧";
            return false;
        }
        while (av_buffersink_get_frame(filters_.sink, filtered) == 0) {
            const int64_t sourcePts = filtered->pts;
            filtered->pts = av_rescale_q(sourcePts - originPts_, videoStream_->time_base,
                                         videoEncoder_->time_base);
            filtered->pkt_dts = filtered->pts;
            const bool ok = EncodeFrame(videoEncoder_, videoOutput_, filtered, error);
            av_frame_unref(filtered);
            if (!ok) {
                av_frame_free(&filtered);
                return false;
            }
        }
        av_frame_free(&filtered);
        if (!EncodeFrame(videoEncoder_, videoOutput_, nullptr, error)) {
            return false;
        }

        if (audioEncoder_ != nullptr) {
            const int remaining = av_audio_fifo_size(audioFifo_);
            if (remaining > 0) {
                AVFrame* output = av_frame_alloc();
                if (output == nullptr) {
                    error = L"无法分配音频刷新帧";
                    return false;
                }
                output->format = audioEncoder_->sample_fmt;
                av_channel_layout_copy(&output->ch_layout, &audioEncoder_->ch_layout);
                output->sample_rate = audioEncoder_->sample_rate;
                output->nb_samples = audioEncoder_->frame_size;
                if (av_frame_get_buffer(output, 0) < 0) {
                    av_frame_free(&output);
                    error = L"无法分配音频刷新缓冲";
                    return false;
                }
                av_samples_set_silence(output->extended_data, 0, audioEncoder_->frame_size,
                                       audioEncoder_->ch_layout.nb_channels,
                                       audioEncoder_->sample_fmt);
                if (av_audio_fifo_read(audioFifo_,
                                       reinterpret_cast<void**>(output->extended_data),
                                       remaining) < remaining) {
                    av_frame_free(&output);
                    error = L"音频刷新读取失败";
                    return false;
                }
                output->pts = audioOutSamples_;
                audioOutSamples_ += audioEncoder_->frame_size;
                const bool ok = EncodeFrame(audioEncoder_, audioOutput_, output, error);
                av_frame_free(&output);
                if (!ok) {
                    return false;
                }
            }
            if (!EncodeFrame(audioEncoder_, audioOutput_, nullptr, error)) {
                return false;
            }
        }
        return true;
    }

    bool EncodeFrame(AVCodecContext* encoder, AVStream* stream, AVFrame* frame,
                     std::wstring& error) {
        const wchar_t* label = encoder == audioEncoder_ ? L"音频" : L"视频";
        const int sendResult = avcodec_send_frame(encoder, frame);
        if (sendResult < 0 && sendResult != AVERROR_EOF) {
            error = std::wstring(label) + L"编码失败：" + AvErrorText(sendResult);
            return false;
        }
        AVPacket* packet = av_packet_alloc();
        if (packet == nullptr) {
            error = L"无法分配编码包";
            return false;
        }
        while (true) {
            const int result = avcodec_receive_packet(encoder, packet);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
                break;
            }
            if (result < 0) {
                error = std::wstring(label) + L"编码失败：" + AvErrorText(result);
                av_packet_free(&packet);
                return false;
            }
            av_packet_rescale_ts(packet, encoder->time_base, stream->time_base);
            packet->stream_index = stream->index;
            const int writeResult = av_interleaved_write_frame(output_, packet);
            av_packet_unref(packet);
            if (writeResult < 0) {
                error = std::wstring(label) + L"数据写入失败：" + AvErrorText(writeResult);
                av_packet_free(&packet);
                return false;
            }
        }
        av_packet_free(&packet);
        return true;
    }

    bool ReportProgress(double processedSeconds) {
        const double total = trimOut_ - trimIn_;
        if (total <= 0.0 || !progress_) {
            return true;
        }
        const int percent = static_cast<int>(
            std::clamp(processedSeconds / total * 100.0, 0.0, 99.0));
        const auto now = std::chrono::steady_clock::now();
        if (percent != lastPercent_ ||
            (now - lastProgressTime_) >= std::chrono::milliseconds(100)) {
            lastPercent_ = percent;
            lastProgressTime_ = now;
            progress_(percent);
        }
        return !Cancelled();
    }

    const VideoExportRequest& request_;
    const std::atomic<bool>& cancelled_;
    const VideoExportProgress& progress_;
    VideoExportOutcome& outcome_;

    AVFormatContext* input_ = nullptr;
    AVFormatContext* output_ = nullptr;
    AVCodecContext* videoDecoder_ = nullptr;
    AVCodecContext* audioDecoder_ = nullptr;
    AVCodecContext* videoEncoder_ = nullptr;
    AVCodecContext* audioEncoder_ = nullptr;
    SwrContext* resampler_ = nullptr;
    AVAudioFifo* audioFifo_ = nullptr;
    VideoFilterGraph filters_;
    AVStream* videoStream_ = nullptr;
    AVStream* audioStream_ = nullptr;
    AVStream* videoOutput_ = nullptr;
    AVStream* audioOutput_ = nullptr;
    VideoEditGeometry geometry_{};
    int videoIndex_ = -1;
    int audioIndex_ = -1;
    int64_t seekTargetPts_ = 0;
    int64_t originPts_ = 0;
    double baseSeconds_ = 0.0;
    double originSeconds_ = 0.0;
    double trimIn_ = 0.0;
    double trimOut_ = 0.0;
    // 已进入输出时间轴（origin 之后）的累计音频样本数，用于补齐晚起播音轨。
    int64_t audioTimelineSamples_ = 0;
    int64_t audioOutSamples_ = 0;
    int lastPercent_ = -1;
    std::chrono::steady_clock::time_point lastProgressTime_{};
};

}  // namespace

bool ExecuteVideoTranscode(const VideoExportRequest& request,
                           const std::atomic<bool>& cancelled,
                           const VideoExportProgress& progress,
                           VideoExportOutcome& outcome) {
    outcome = {};
    std::wstring error;
    if (!FfmpegRuntime::EnsureLoaded(error)) {
        outcome.error = error;
        return false;
    }
    if (!HasH264MfEncoder(error)) {
        outcome.error = error;
        return false;
    }
    if (request.tempPath.empty()) {
        outcome.error = L"临时文件路径为空";
        return false;
    }

    TranscodeSession session(request, cancelled, progress, outcome);
    const bool ok = session.Run(error);
    session.CloseOutput();
    if (!ok) {
        session.DeleteTempFile();
        outcome.error = cancelled.load() ? std::wstring() : error;
        outcome.cancelled = cancelled.load();
        return false;
    }
    outcome.ok = true;
    return true;
}

}  // namespace mediapeek
