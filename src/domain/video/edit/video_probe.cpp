#include "domain/video/edit/video_probe.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <string>
#include <utility>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/pixdesc.h>
}

#include "foundation/platform/path_utils.h"
#include "foundation/platform/win32_error.h"
#include "domain/video/export/video_export_plan.h"
#include "domain/video/export/encoder_select.h"
#include "domain/video/export/ffmpeg_runtime.h"

namespace mediapeek {
namespace {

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

int InterruptProbe(void* opaque) {
    const auto* cancel = static_cast<const std::atomic<bool>*>(opaque);
    return cancel != nullptr && cancel->load() ? 1 : 0;
}

bool IsCancelled(const std::atomic<bool>* cancel) {
    return cancel != nullptr && cancel->load();
}

std::wstring AvErrorText(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return L"未知的媒体错误";
    }
    return FromUtf8(buffer);
}

struct FormatGuard {
    AVFormatContext* context = nullptr;
    ~FormatGuard() {
        if (context != nullptr) {
            avformat_close_input(&context);
        }
    }
};

struct PacketGuard {
    AVPacket* packet = av_packet_alloc();
    ~PacketGuard() {
        if (packet != nullptr) {
            av_packet_free(&packet);
        }
    }
};

struct FrameGuard {
    AVFrame* frame = av_frame_alloc();
    ~FrameGuard() {
        if (frame != nullptr) {
            av_frame_free(&frame);
        }
    }
};

struct CodecGuard {
    AVCodecContext* context = nullptr;
    ~CodecGuard() {
        if (context != nullptr) {
            avcodec_free_context(&context);
        }
    }
};

bool IsSupportedContainer(const std::string& name) {
    return name.find("mp4") != std::string::npos ||
           name.find("mov") != std::string::npos ||
           name.find("matroska") != std::string::npos;
}

bool IsMp4Family(const std::string& name) {
    return name.find("mp4") != std::string::npos ||
           name.find("mov") != std::string::npos;
}

bool IsMp4OrM4vExtension(const std::wstring& path) {
    std::wstring extension = GetExtension(path);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return extension == L".mp4" || extension == L".m4v";
}

void SetReject(VideoProbeInfo& info, VideoEditReject reject, std::wstring detail) {
    info.editable = false;
    info.reject = reject;
    info.rejectDetail = std::move(detail);
}

bool MatrixIsOrthogonal(const int32_t matrix[9]) {
    const auto is_step = [](int32_t value) {
        return value == 0 || std::abs(value) == 65536;
    };
    // 第 9 个元素为 2.30 定点数的齐次分量，标准值为 1 << 30；兼容少数使用 16.16 的文件。
    return is_step(matrix[0]) && is_step(matrix[1]) && is_step(matrix[3]) &&
           is_step(matrix[4]) && matrix[2] == 0 && matrix[5] == 0 &&
           matrix[6] == 0 && matrix[7] == 0 &&
           (matrix[8] == (1 << 30) || matrix[8] == 65536);
}

void ApplyDisplayMatrix(const int32_t matrix[9], VideoProbeInfo& info) {
    const double counterClockwise = av_display_rotation_get(matrix);
    if (!std::isfinite(counterClockwise)) {
        SetReject(info, VideoEditReject::NonOrthogonalRotation,
                  L"暂不支持非正交旋转的视频");
        return;
    }
    const double wrapped = std::fmod(counterClockwise, 360.0);
    const int quarters = static_cast<int>(std::lround(wrapped / 90.0));
    if (std::abs(wrapped - static_cast<double>(quarters) * 90.0) > 0.5) {
        SetReject(info, VideoEditReject::NonOrthogonalRotation,
                  L"暂不支持非正交旋转的视频");
        return;
    }
    // 与 FFmpeg autorotate 一致：把矩阵折算为顺时针旋转角与翻转滤镜组合。
    const int clockwise = ((-quarters * 90) % 360 + 360) % 360;
    info.rotationDegrees = clockwise;
    const int64_t determinant =
        static_cast<int64_t>(matrix[0]) * matrix[4] -
        static_cast<int64_t>(matrix[1]) * matrix[3];
    info.mirrored = determinant < 0;

    const bool negativeA = matrix[0] < 0;
    const bool negativeD = matrix[4] < 0;
    switch (clockwise) {
        case 90:
            info.displayTransform = matrix[3] > 0 ? VideoDisplayTransform::TransposeCClockFlip
                                                  : VideoDisplayTransform::TransposeClock;
            break;
        case 270:
            info.displayTransform = matrix[3] < 0 ? VideoDisplayTransform::TransposeClockFlip
                                                  : VideoDisplayTransform::TransposeCClock;
            break;
        case 180:
            if (negativeA && negativeD) {
                info.displayTransform = VideoDisplayTransform::Rotate180;
            } else if (negativeA) {
                info.displayTransform = VideoDisplayTransform::FlipHorizontal;
            } else {
                info.displayTransform = VideoDisplayTransform::FlipVertical;
            }
            break;
        default:
            info.displayTransform =
                negativeD ? VideoDisplayTransform::FlipVertical : VideoDisplayTransform::None;
            break;
    }
}

bool ReadFrameDisplayMatrix(AVFormatContext* format, int videoStreamIndex,
                            int32_t matrix[9], const std::atomic<bool>* cancel) {
    const AVStream* stream = format->streams[videoStreamIndex];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (decoder == nullptr) {
        return false;
    }
    CodecGuard codec;
    codec.context = avcodec_alloc_context3(decoder);
    if (codec.context == nullptr ||
        avcodec_parameters_to_context(codec.context, stream->codecpar) < 0 ||
        avcodec_open2(codec.context, decoder, nullptr) < 0) {
        return false;
    }
    PacketGuard packet;
    FrameGuard frame;
    if (packet.packet == nullptr || frame.frame == nullptr) {
        return false;
    }
    int decodedFrames = 0;
    while (!IsCancelled(cancel) && av_read_frame(format, packet.packet) >= 0) {
        if (packet.packet->stream_index != videoStreamIndex) {
            av_packet_unref(packet.packet);
            continue;
        }
        if (avcodec_send_packet(codec.context, packet.packet) >= 0) {
            while (avcodec_receive_frame(codec.context, frame.frame) == 0) {
                ++decodedFrames;
                const AVFrameSideData* side =
                    av_frame_get_side_data(frame.frame, AV_FRAME_DATA_DISPLAYMATRIX);
                if (side != nullptr && side->size >= sizeof(int32_t) * 9) {
                    std::memcpy(matrix, side->data, sizeof(int32_t) * 9);
                    av_frame_unref(frame.frame);
                    av_packet_unref(packet.packet);
                    return true;
                }
                av_frame_unref(frame.frame);
                // 显示矩阵只可能出现在早期帧；最多解码 3 帧，避免无旋转视频整片扫描。
                if (decodedFrames >= 3) {
                    av_packet_unref(packet.packet);
                    return false;
                }
            }
        }
        av_packet_unref(packet.packet);
    }
    return false;
}

void FillSourceToken(const std::wstring& path, uint64_t generation, VideoSourceToken& token) {
    token.path = path;
    token.generation = generation;
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    BY_HANDLE_FILE_INFORMATION handleInfo{};
    if (GetFileInformationByHandle(file, &handleInfo)) {
        token.volumeSerial = handleInfo.dwVolumeSerialNumber;
        token.fileId = (static_cast<uint64_t>(handleInfo.nFileIndexHigh) << 32) |
                       static_cast<uint64_t>(handleInfo.nFileIndexLow);
        token.size = (static_cast<uint64_t>(handleInfo.nFileSizeHigh) << 32) |
                     static_cast<uint64_t>(handleInfo.nFileSizeLow);
        token.lastWrite = handleInfo.ftLastWriteTime;
    }
    CloseHandle(file);
}

void ComputeOverwriteCompatibility(const std::wstring& path, VideoProbeInfo& info) {
    std::wstring reason;
    if (!info.editable) {
        reason = L"当前视频不支持编辑";
    } else if (info.mirrored) {
        reason = L"镜像显示矩阵的视频不支持覆盖";
    } else if (!IsMp4OrM4vExtension(path)) {
        reason = L"只有 MP4/M4V 文件支持覆盖";
    } else if (!IsMp4Family(info.container)) {
        reason = L"仅 MP4/MOV 家族容器支持覆盖";
    } else if (info.videoStreams != 1) {
        reason = L"多视频流文件不支持覆盖";
    } else if (info.audioStreams > 1) {
        reason = L"多音轨文件不支持覆盖";
    } else if (info.audioStreams == 1 && info.audioCodec != "aac") {
        reason = L"非 AAC 音轨不支持覆盖";
    } else if (info.audioChannels > 8) {
        reason = L"超过 8 声道的音轨不支持覆盖，请使用另存为";
    } else if (info.subtitleStreams > 0 || info.attachments > 0 || info.chapters > 0) {
        reason = L"含字幕、附件或章节的文件不支持覆盖";
    } else {
        std::wstring preflightError;
        if (!EnsureOverwriteSupported(path, preflightError)) {
            reason = preflightError;
        }
    }
    info.overwriteCompatible = reason.empty();
    info.overwriteRejectDetail = std::move(reason);
}

bool HasHdrMetadata(const AVCodecParameters* parameters) {
    if (parameters->color_trc == AVCOL_TRC_SMPTE2084 ||
        parameters->color_trc == AVCOL_TRC_ARIB_STD_B67 ||
        parameters->color_primaries == AVCOL_PRI_BT2020) {
        return true;
    }
    const auto* mastering = av_packet_side_data_get(
        parameters->coded_side_data, parameters->nb_coded_side_data,
        AV_PKT_DATA_MASTERING_DISPLAY_METADATA);
    const auto* light = av_packet_side_data_get(
        parameters->coded_side_data, parameters->nb_coded_side_data,
        AV_PKT_DATA_CONTENT_LIGHT_LEVEL);
    return mastering != nullptr || light != nullptr;
}

}  // namespace

bool VideoDisplayTransformTransposes(VideoDisplayTransform transform) {
    switch (transform) {
        case VideoDisplayTransform::TransposeClock:
        case VideoDisplayTransform::TransposeCClock:
        case VideoDisplayTransform::TransposeClockFlip:
        case VideoDisplayTransform::TransposeCClockFlip:
            return true;
        default:
            return false;
    }
}

bool ProbeVideoFile(const std::wstring& path, uint64_t generation, VideoProbeInfo& info,
                    std::wstring& error, const std::atomic<bool>* cancel) {
    info = {};
    error.clear();
    if (IsCancelled(cancel)) {
        error = L"已取消";
        return false;
    }
    FillSourceToken(path, generation, info.token);

    std::wstring loadError;
    if (!FfmpegRuntime::EnsureLoaded(loadError)) {
        info.reject = VideoEditReject::Unreadable;
        info.rejectDetail = loadError;
        error = loadError;
        return false;
    }

    FormatGuard format;
    format.context = avformat_alloc_context();
    if (format.context == nullptr) {
        error = L"无法创建视频探测上下文";
        return false;
    }
    format.context->interrupt_callback.callback = &InterruptProbe;
    format.context->interrupt_callback.opaque = const_cast<std::atomic<bool>*>(cancel);
    const std::string utf8Path = ToUtf8(path);
    int result = avformat_open_input(&format.context, utf8Path.c_str(), nullptr, nullptr);
    if (result < 0 || format.context == nullptr) {
        info.reject = VideoEditReject::Unreadable;
        info.rejectDetail = IsCancelled(cancel) ? L"已取消" : AvErrorText(result);
        error = IsCancelled(cancel) ? L"已取消" : L"无法打开视频：" + info.rejectDetail;
        return false;
    }
    result = avformat_find_stream_info(format.context, nullptr);
    if (result < 0) {
        info.reject = VideoEditReject::Unreadable;
        info.rejectDetail = IsCancelled(cancel) ? L"已取消" : AvErrorText(result);
        error = IsCancelled(cancel) ? L"已取消" : L"无法读取视频信息：" + info.rejectDetail;
        return false;
    }
    if (IsCancelled(cancel)) {
        error = L"已取消";
        return false;
    }
    info.readable = true;

    const char* formatName =
        format.context->iformat != nullptr && format.context->iformat->name != nullptr
            ? format.context->iformat->name
            : "";
    info.container = formatName;

    int audioStreamIndex = -1;
    for (unsigned int index = 0; index < format.context->nb_streams; ++index) {
        const AVCodecParameters* parameters = format.context->streams[index]->codecpar;
        if (parameters == nullptr) {
            continue;
        }
        switch (parameters->codec_type) {
            case AVMEDIA_TYPE_VIDEO:
                if ((format.context->streams[index]->disposition &
                     AV_DISPOSITION_ATTACHED_PIC) == 0) {
                    ++info.videoStreams;
                }
                break;
            case AVMEDIA_TYPE_AUDIO:
                ++info.audioStreams;
                break;
            case AVMEDIA_TYPE_SUBTITLE:
                ++info.subtitleStreams;
                break;
            case AVMEDIA_TYPE_ATTACHMENT:
                ++info.attachments;
                break;
            default:
                break;
        }
    }
    info.chapters = static_cast<int>(format.context->nb_chapters);

    int videoStreamIndex =
        av_find_best_stream(format.context, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (videoStreamIndex >= 0 &&
        (format.context->streams[videoStreamIndex]->disposition &
         AV_DISPOSITION_ATTACHED_PIC) != 0) {
        videoStreamIndex = -1;
    }
    if (videoStreamIndex < 0) {
        // 跳过封面图等附加视频流，选择真正的视频流。
        for (unsigned int index = 0; index < format.context->nb_streams; ++index) {
            const AVStream* stream = format.context->streams[index];
            if (stream != nullptr && stream->codecpar != nullptr &&
                stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
                videoStreamIndex = static_cast<int>(index);
                break;
            }
        }
    }
    if (videoStreamIndex < 0) {
        SetReject(info, VideoEditReject::UnsupportedCodec, L"未找到可解码的视频流");
        error = info.rejectDetail;
        return false;
    }
    AVStream* videoStream = format.context->streams[videoStreamIndex];
    const AVCodecParameters* videoParameters = videoStream->codecpar;

    if (format.context->duration != AV_NOPTS_VALUE) {
        info.duration = static_cast<double>(format.context->duration) / AV_TIME_BASE;
    } else if (videoStream->duration != AV_NOPTS_VALUE) {
        info.duration = static_cast<double>(videoStream->duration) *
                        av_q2d(videoStream->time_base);
    }
    if (format.context->start_time != AV_NOPTS_VALUE) {
        info.startTime = static_cast<double>(format.context->start_time) / AV_TIME_BASE;
    } else if (videoStream->start_time != AV_NOPTS_VALUE) {
        info.startTime = static_cast<double>(videoStream->start_time) *
                         av_q2d(videoStream->time_base);
    }
    // 非零起始时间通常来自编辑列表或容器偏移，导出时以实际首帧为原点重基。
    info.hasEditList = videoStream->start_time != AV_NOPTS_VALUE &&
                       videoStream->start_time != 0;

    const AVCodec* videoDecoder = avcodec_find_decoder(videoParameters->codec_id);
    if (videoDecoder == nullptr) {
        info.videoCodec = avcodec_get_name(videoParameters->codec_id);
    } else {
        info.videoCodec = avcodec_get_name(videoParameters->codec_id);
    }
    info.codedWidth = videoParameters->width;
    info.codedHeight = videoParameters->height;

    const AVPacketSideData* displayMatrix = av_packet_side_data_get(
        videoParameters->coded_side_data, videoParameters->nb_coded_side_data,
        AV_PKT_DATA_DISPLAYMATRIX);
    int32_t matrix[9]{};
    bool hasDisplayMatrix = false;
    if (displayMatrix != nullptr && displayMatrix->size >= sizeof(matrix)) {
        std::memcpy(matrix, displayMatrix->data, sizeof(matrix));
        hasDisplayMatrix = true;
    } else {
        hasDisplayMatrix =
            ReadFrameDisplayMatrix(format.context, videoStreamIndex, matrix, cancel);
        if (IsCancelled(cancel)) {
            error = L"已取消";
            return false;
        }
    }
    if (hasDisplayMatrix) {
        if (!MatrixIsOrthogonal(matrix)) {
            SetReject(info, VideoEditReject::NonOrthogonalRotation,
                      L"暂不支持非正交旋转的视频");
        } else {
            ApplyDisplayMatrix(matrix, info);
        }
    }

    const bool rotated = VideoDisplayTransformTransposes(info.displayTransform);
    info.displayWidth = rotated ? info.codedHeight : info.codedWidth;
    info.displayHeight = rotated ? info.codedWidth : info.codedHeight;

    const AVPixFmtDescriptor* descriptor =
        av_pix_fmt_desc_get(static_cast<AVPixelFormat>(videoParameters->format));
    const bool tenBit = descriptor != nullptr && descriptor->comp[0].depth > 8;
    const bool not420 = descriptor != nullptr &&
                        (descriptor->log2_chroma_w != 1 || descriptor->log2_chroma_h != 1);
    const bool hdr = HasHdrMetadata(videoParameters);

    const AVRational sampleAspect =
        av_guess_sample_aspect_ratio(format.context, videoStream, nullptr);
    const bool nonSquarePixels = sampleAspect.num > 0 && sampleAspect.den > 0 &&
                                 sampleAspect.num != sampleAspect.den;

    const AVRational frameRate =
        av_guess_frame_rate(format.context, videoStream, nullptr);
    if (frameRate.num > 0 && frameRate.den > 0) {
        info.averageFrameRate = av_q2d(frameRate);
    }
    if (videoStream->r_frame_rate.num > 0 && videoStream->r_frame_rate.den > 0 &&
        info.averageFrameRate > 0.0) {
        const double constantRate = av_q2d(videoStream->r_frame_rate);
        info.vfr = std::abs(constantRate - info.averageFrameRate) >
                   std::max(0.01 * info.averageFrameRate, 0.001);
    }

    info.sourceVideoBitrate = videoParameters->bit_rate;
    if (info.sourceVideoBitrate <= 0 && info.duration > 0.0 && info.token.size > 0) {
        info.sourceVideoBitrate = static_cast<int64_t>(
            static_cast<double>(info.token.size) * 8.0 / info.duration);
    }
    if (videoParameters->color_range != AVCOL_RANGE_UNSPECIFIED) {
        info.colorRange = static_cast<int>(videoParameters->color_range);
    }
    if (videoParameters->color_space != AVCOL_SPC_UNSPECIFIED &&
        videoParameters->color_space != AVCOL_SPC_RESERVED) {
        info.colorSpace = static_cast<int>(videoParameters->color_space);
    }
    if (videoParameters->color_primaries != AVCOL_PRI_UNSPECIFIED &&
        videoParameters->color_primaries != AVCOL_PRI_RESERVED) {
        info.colorPrimaries = static_cast<int>(videoParameters->color_primaries);
    }
    if (videoParameters->color_trc != AVCOL_TRC_UNSPECIFIED &&
        videoParameters->color_trc != AVCOL_TRC_RESERVED) {
        info.colorTrc = static_cast<int>(videoParameters->color_trc);
    }

    if (audioStreamIndex < 0) {
        audioStreamIndex =
            av_find_best_stream(format.context, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    }
    if (audioStreamIndex >= 0) {
        const AVCodecParameters* audioParameters =
            format.context->streams[audioStreamIndex]->codecpar;
        info.audioCodec = avcodec_get_name(audioParameters->codec_id);
        info.audioChannels = audioParameters->ch_layout.nb_channels;
    }

    if (info.reject == VideoEditReject::None) {
        if (!(info.duration > 0.0)) {
            SetReject(info, VideoEditReject::UnknownDuration, L"无法确定视频时长");
        } else if (!IsSupportedContainer(info.container)) {
            SetReject(info, VideoEditReject::UnsupportedContainer,
                      L"暂不支持该视频容器");
        } else if (info.videoCodec != "h264") {
            SetReject(info, VideoEditReject::UnsupportedCodec,
                      L"暂只支持 H.264 8-bit 视频编辑");
        } else if (tenBit || hdr) {
            SetReject(info, VideoEditReject::TenBitOrHdr,
                      L"暂不支持 HDR 或 10-bit 视频编辑");
        } else if (not420) {
            SetReject(info, VideoEditReject::UnsupportedCodec,
                      L"暂只支持 4:2:0 视频编辑");
        } else if (nonSquarePixels) {
            SetReject(info, VideoEditReject::NonSquarePixels,
                      L"暂不支持非 1:1 像素比视频");
        } else if (info.audioStreams > 0 && audioStreamIndex < 0) {
            SetReject(info, VideoEditReject::UnsupportedCodec,
                      L"暂不支持该音频编码");
        } else {
            std::wstring encoderError;
            if (!HasH264MfEncoder(encoderError)) {
                SetReject(info, VideoEditReject::UnsupportedCodec, encoderError);
            } else {
                info.editable = true;
                info.reject = VideoEditReject::None;
                info.rejectDetail.clear();
            }
        }
    }
    if (info.editable && (info.displayWidth <= 0 || info.displayHeight <= 0)) {
        SetReject(info, VideoEditReject::UnsupportedCodec, L"视频尺寸无效");
    }

    ComputeOverwriteCompatibility(path, info);
    if (!info.editable) {
        error = info.rejectDetail;
    }
    return info.readable;
}

}  // namespace mediapeek
