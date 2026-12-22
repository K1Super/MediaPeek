#pragma once

#include <string>

extern "C" {
#include <libavfilter/avfilter.h>
}

#include "domain/video/edit/video_edit_state.h"
#include "domain/video/edit/video_probe.h"

namespace mediapeek {

// 旋转/镜像 → 裁剪 → yuv420p 的逐节点滤镜图。
struct VideoFilterGraph {
    AVFilterGraph* graph = nullptr;
    AVFilterContext* source = nullptr;
    AVFilterContext* sink = nullptr;
    ~VideoFilterGraph();
};

bool BuildVideoFilterGraph(int codedWidth, int codedHeight, int sourcePixelFormat,
                           AVRational sourceTimeBase, AVRational sampleAspectRatio,
                           VideoDisplayTransform transform, const PixelCrop& crop,
                           VideoFilterGraph& filters, std::wstring& error);

}  // namespace mediapeek
