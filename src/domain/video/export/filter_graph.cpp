#include "domain/video/export/filter_graph.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/opt.h>
#include <libavutil/pixfmt.h>
}

namespace mediapeek {
namespace {

struct FilterSpec {
    const char* name;
    const char* arguments;
};

std::wstring AvErrorText(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    if (av_strerror(code, buffer, sizeof(buffer)) < 0) {
        return L"滤镜初始化失败";
    }
    std::wstring text;
    const int length = MultiByteToWideChar(CP_UTF8, 0, buffer, -1, nullptr, 0);
    if (length > 1) {
        text.resize(static_cast<size_t>(length - 1));
        MultiByteToWideChar(CP_UTF8, 0, buffer, -1, text.data(), length);
    }
    return text.empty() ? L"滤镜初始化失败" : text;
}

bool AddFilter(AVFilterGraph* graph, const char* name, const char* arguments,
               AVFilterContext*& context, std::wstring& error) {
    const AVFilter* filter = avfilter_get_by_name(name);
    if (filter == nullptr) {
        error = L"缺少滤镜组件：" + std::wstring(name, name + std::strlen(name));
        return false;
    }
    const int result = avfilter_graph_create_filter(&context, filter, name, arguments,
                                                    nullptr, graph);
    if (result < 0) {
        error = L"无法创建滤镜 " + std::wstring(name, name + std::strlen(name)) + L"（" +
                AvErrorText(result) + L"）";
        return false;
    }
    return true;
}

bool Link(AVFilterContext* from, AVFilterContext* to, std::wstring& error) {
    const int result = avfilter_link(from, 0, to, 0);
    if (result < 0) {
        error = L"无法连接滤镜（" + AvErrorText(result) + L"）";
        return false;
    }
    return true;
}

}  // namespace

VideoFilterGraph::~VideoFilterGraph() {
    if (graph != nullptr) {
        avfilter_graph_free(&graph);
    }
}

bool BuildVideoFilterGraph(int codedWidth, int codedHeight, int sourcePixelFormat,
                           AVRational sourceTimeBase, AVRational sampleAspectRatio,
                           VideoDisplayTransform transform, const PixelCrop& crop,
                           VideoFilterGraph& filters, std::wstring& error) {
    filters = {};
    if (codedWidth <= 0 || codedHeight <= 0 || crop.width <= 0 || crop.height <= 0) {
        error = L"滤镜输入尺寸无效";
        return false;
    }
    filters.graph = avfilter_graph_alloc();
    if (filters.graph == nullptr) {
        error = L"无法创建滤镜图";
        return false;
    }

    char sourceArguments[256]{};
    const int sarNum = sampleAspectRatio.num > 0 ? sampleAspectRatio.num : 1;
    const int sarDen = sampleAspectRatio.den > 0 ? sampleAspectRatio.den : 1;
    std::snprintf(sourceArguments, sizeof(sourceArguments),
                  "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=%d/%d",
                  codedWidth, codedHeight, sourcePixelFormat, sourceTimeBase.num,
                  sourceTimeBase.den, sarNum, sarDen);
    if (!AddFilter(filters.graph, "buffer", sourceArguments, filters.source, error)) {
        return false;
    }

    AVFilterContext* previous = filters.source;
    const auto append = [&](const char* name, const char* arguments) -> bool {
        AVFilterContext* context = nullptr;
        if (!AddFilter(filters.graph, name, arguments, context, error) ||
            !Link(previous, context, error)) {
            return false;
        }
        previous = context;
        return true;
    };

    switch (transform) {
        case VideoDisplayTransform::TransposeClock:
            if (!append("transpose", "clock")) {
                return false;
            }
            break;
        case VideoDisplayTransform::TransposeCClock:
            if (!append("transpose", "cclock")) {
                return false;
            }
            break;
        case VideoDisplayTransform::TransposeClockFlip:
            if (!append("transpose", "clock_flip")) {
                return false;
            }
            break;
        case VideoDisplayTransform::TransposeCClockFlip:
            if (!append("transpose", "cclock_flip")) {
                return false;
            }
            break;
        case VideoDisplayTransform::Rotate180:
            if (!append("hflip", nullptr) || !append("vflip", nullptr)) {
                return false;
            }
            break;
        case VideoDisplayTransform::FlipHorizontal:
            if (!append("hflip", nullptr)) {
                return false;
            }
            break;
        case VideoDisplayTransform::FlipVertical:
            if (!append("vflip", nullptr)) {
                return false;
            }
            break;
        case VideoDisplayTransform::None:
            break;
    }

    char cropArguments[128]{};
    std::snprintf(cropArguments, sizeof(cropArguments), "%d:%d:%d:%d", crop.width,
                  crop.height, crop.x, crop.y);
    AVFilterContext* cropFilter = nullptr;
    if (!AddFilter(filters.graph, "crop", cropArguments, cropFilter, error) ||
        !Link(previous, cropFilter, error)) {
        return false;
    }
    previous = cropFilter;

    AVFilterContext* formatFilter = nullptr;
    if (!AddFilter(filters.graph, "format", "pix_fmts=yuv420p", formatFilter, error) ||
        !Link(previous, formatFilter, error)) {
        return false;
    }
    previous = formatFilter;

    if (!AddFilter(filters.graph, "buffersink", nullptr, filters.sink, error) ||
        !Link(previous, filters.sink, error)) {
        return false;
    }

    const int result = avfilter_graph_config(filters.graph, nullptr);
    if (result < 0) {
        error = L"滤镜图配置失败（" + AvErrorText(result) + L"）";
        return false;
    }
    return true;
}

}  // namespace mediapeek
