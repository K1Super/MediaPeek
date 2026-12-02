#pragma once

#include <d2d1.h>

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

}  // namespace mediapeek
