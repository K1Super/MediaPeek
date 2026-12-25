#pragma once

#include <cstdint>

#include <d2d1.h>

#include "domain/video/edit/video_edit_state.h"

namespace mediapeek {

// 视频编辑右侧工具栏：与照片编辑共用同一几何骨架。
enum class VideoDockAction {
    None,
    Edit,
    Reset,
    Save,
    SaveAs,
    Delete,
};

struct VideoEditLayout {
    D2D1_RECT_F content{};
    D2D1_RECT_F dock{};
    D2D1_RECT_F dockItems[5]{};
};

VideoEditLayout ComputeVideoEditLayout(float contentWidth, float contentHeight, float topBar,
                                       float dpiScale);

// 点是否落在工具栏面板内（含内边距）；用于消息消费与光标形状。
bool IsInsideVideoDock(const VideoEditLayout& layout, float x, float y);

// 命中具体按钮；落在面板内边距时返回 None。
VideoDockAction HitTestVideoDock(const VideoEditLayout& layout, float x, float y);

struct VideoCropLayout {
    D2D1_RECT_F bar{};
    D2D1_RECT_F ratios[6]{};
    D2D1_RECT_F lengthChip{};
    D2D1_RECT_F readout{};
    D2D1_RECT_F cancel{};
    D2D1_RECT_F apply{};
};

VideoCropLayout ComputeVideoCropLayout(float width, float height, float dpiScale);

// 裁剪底栏占用的窗口底部高度（底栏 + 底部间距）。
float VideoCropReservedPixels(float dpiScale);

struct VideoTrimLayout {
    D2D1_RECT_F bar{};
    D2D1_RECT_F play{};
    D2D1_RECT_F readout{};
    D2D1_RECT_F track{};
    D2D1_RECT_F cropTool{};
    D2D1_RECT_F cancel{};
    D2D1_RECT_F apply{};
};

VideoTrimLayout ComputeVideoTrimLayout(float width, float height, float dpiScale);

struct VideoExportLayout {
    D2D1_RECT_F panel{};
    D2D1_RECT_F cancel{};
};

VideoExportLayout ComputeVideoExportLayout(float width, float height, float topBar,
                                           float dpiScale);

struct VideoConfirmLayout {
    D2D1_RECT_F popup{};
    D2D1_RECT_F primary{};
    D2D1_RECT_F cancel{};
};

VideoConfirmLayout ComputeVideoConfirmLayout(float width, float height, float topBar,
                                             float dpiScale);

// 视频画面在客户区中的等比 contain 矩形，黑边不可选。
D2D1_RECT_F ComputeVideoContentRect(float width, float height, float topBar,
                                    float bottomInset, int displayWidth,
                                    int displayHeight);

// 视频画布帧：画面在客户区中的目标矩形与纹理内源矩形，以及画面之外的底色遮罩。
// 浏览态、编辑画布与进出编辑的过渡帧共用同一描述，视频绘制与裁剪遮罩据此保持严格同源。
struct VideoCanvasFrame {
    D2D1_RECT_F destination{};
    D2D1_RECT_F source{};
    // 纹理内整幅视频内容矩形；源矩形相对它的归一化区间用于映射裁剪框。
    D2D1_RECT_F contentSource{};
    float backdropAlpha = 0.0f;
    uint32_t backdropColor = 0x000000;
};

// 浏览态画面帧：有裁剪时按裁剪区域放大居中，否则整幅等比铺满内容区。
VideoCanvasFrame ComputeVideoBrowseFrame(float width, float height, float topBar,
                                         int displayWidth, int displayHeight,
                                         const VideoCropRect* crop);
// 编辑画布帧：视频整幅绘制在底部让出编辑底栏的内容区，不铺底色遮罩。
VideoCanvasFrame ComputeVideoEditFrame(float width, float height, float topBar,
                                       float bottomInset, int displayWidth,
                                       int displayHeight);
// 过渡帧插值：矩形四边、底色透明度与颜色分量同步线性插值。
VideoCanvasFrame LerpVideoCanvasFrame(const VideoCanvasFrame& from, const VideoCanvasFrame& to,
                                      float progress);
// 把归一化裁剪框映射为画面帧上的屏幕矩形；源矩形随过渡收缩时自动贴合裁剪区域。
D2D1_RECT_F MapVideoCropFrame(const VideoCropRect& crop, const VideoCanvasFrame& frame);

}  // namespace mediapeek
