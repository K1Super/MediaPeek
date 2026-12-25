#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstddef>
#include <string>
#include <vector>

#include "domain/audio/audio_queue.h"
#include "presentation/design/audio_layout.h"

namespace mediapeek {

// 队列面板绘制资源：由 AudioRenderer 持有并在每帧借出，面板渲染器不接管生命周期。
struct AudioQueueDrawResources {
    ID2D1DeviceContext* context = nullptr;
    IDWriteFactory* dwriteFactory = nullptr;
    IDWriteTextFormat* titleFormat = nullptr;
    IDWriteTextFormat* titleBoldFormat = nullptr;
    IDWriteTextFormat* smallFormat = nullptr;
    ID2D1SolidColorBrush* inkBrush = nullptr;
    ID2D1SolidColorBrush* mutedBrush = nullptr;
    ID2D1SolidColorBrush* hoverBrush = nullptr;
    ID2D1SolidColorBrush* pressedBrush = nullptr;
    ID2D1SolidColorBrush* glassFillBrush = nullptr;
    ID2D1SolidColorBrush* glassBorderBrush = nullptr;
    float scale = 1.0f;
};

// 队列面板渲染：暗场玻璃面板与固定槽位的行文本布局缓存。
// 滚动动画只改变列表偏移，缓存命中的行直接复用 IDWriteTextLayout，不再逐帧重排与分配字符串。
class AudioQueueRenderer {
public:
    // 释放缓存的文本布局；设备重建或文本格式/DPI 变化时调用。
    void Reset();
    void Draw(const AudioQueueDrawResources& resources, const AudioQueue& queue,
              size_t selected, int hoverRow, int pressedRow, float scrollPixels,
              float progress, float width, float height);

private:
    struct RowCache {
        bool valid = false;
        bool current = false;
        size_t rowIndex = 0;
        size_t trackIndex = 0;
        std::wstring sourceTitle;
        std::wstring sourceFileName;
        std::wstring sourceArtist;
        double durationSeconds = 0.0;
        float indexWidth = 0.0f;
        float titleWidth = 0.0f;
        float artistWidth = 0.0f;
        float durationWidth = 0.0f;
        float textHeight = 0.0f;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> indexLayout;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> titleLayout;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> artistLayout;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> durationLayout;
    };

    void RebuildRow(RowCache& cache, const AudioQueueDrawResources& resources, size_t row,
                    size_t trackIndex, bool current, const AudioTrackInfo& track,
                    float indexWidth, float titleWidth, float artistWidth,
                    float durationWidth, float textHeight);

    std::vector<RowCache> rows_;
};

}  // namespace mediapeek
