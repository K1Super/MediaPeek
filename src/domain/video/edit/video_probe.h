#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace mediapeek {

// 视频编辑拒绝原因；None 表示可编辑。
enum class VideoEditReject {
    None,
    Unreadable,
    UnknownDuration,
    UnsupportedContainer,
    UnsupportedCodec,
    TenBitOrHdr,
    NonSquarePixels,
    NonOrthogonalRotation,
};

// 探测结果绑定到具体文件版本，用于丢弃过期的异步结果。
struct VideoSourceToken {
    std::wstring path;
    uint64_t volumeSerial = 0;
    uint64_t fileId = 0;
    uint64_t size = 0;
    FILETIME lastWrite{};
    uint64_t generation = 0;
};

// 显示矩阵折算出的正交变换，用于把旋转与镜像烘焙进输出像素。
enum class VideoDisplayTransform {
    None,
    TransposeClock,
    TransposeCClock,
    TransposeClockFlip,
    TransposeCClockFlip,
    Rotate180,
    FlipHorizontal,
    FlipVertical,
};

// 该变换是否交换输出宽高。
bool VideoDisplayTransformTransposes(VideoDisplayTransform transform);

// 播放器几何与转码策略共用的探测数据，不包含任何 FFmpeg 类型。
struct VideoProbeInfo {
    bool readable = false;
    bool editable = false;
    VideoEditReject reject = VideoEditReject::None;
    std::wstring rejectDetail;

    double duration = 0.0;
    double startTime = 0.0;
    bool hasEditList = false;
    int codedWidth = 0;
    int codedHeight = 0;
    int displayWidth = 0;
    int displayHeight = 0;
    int rotationDegrees = 0;  // 顺时针 0/90/180/270，仅用于信息展示
    bool mirrored = false;
    VideoDisplayTransform displayTransform = VideoDisplayTransform::None;
    bool vfr = false;
    double averageFrameRate = 0.0;

    int videoStreams = 0;
    int audioStreams = 0;
    int audioChannels = 0;
    int subtitleStreams = 0;
    int attachments = 0;
    int chapters = 0;

    std::string videoCodec;
    std::string audioCodec;
    std::string container;
    int64_t sourceVideoBitrate = 0;
    // 有效 SDR 色彩标签；0 表示未指定，不向输出写入臆测值。
    int colorRange = 0;
    int colorSpace = 0;
    int colorPrimaries = 0;
    int colorTrc = 0;

    bool overwriteCompatible = false;
    std::wstring overwriteRejectDetail;

    VideoSourceToken token;
};

// 读取流信息并给出可编辑、可覆盖结论。
// generation 写入 token，用于异步结果与当前媒体版本比对。
// cancel 非空时通过 AVIOInterruptCB 中断打开与读取；取消后返回 false。
bool ProbeVideoFile(const std::wstring& path, uint64_t generation, VideoProbeInfo& info,
                    std::wstring& error, const std::atomic<bool>* cancel = nullptr);

}  // namespace mediapeek
