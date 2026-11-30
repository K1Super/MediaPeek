#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "diagnostics/perf.h"
#include "image/image_loader.h"
#include "media/folder_index.h"
#include "render/d3d_context.h"
#include "shell/delete_service.h"
#include "ui/video_presenter.h"

namespace mediapeek {

// 媒体会话拥有目录索引、图片解码、删除与视频服务，并通过事件通知窗口层刷新。
// 窗口层只保留窗口生命周期、输入路由、渲染编排与全屏，不直接管理后台服务。
class MediaSession {
public:
    enum class Event {
        Opened,
        ImageReady,
        IndexReady,
        DeleteFinished,
        ContentCleared,
    };

    using StatusCallback = std::function<void(std::wstring, bool)>;
    using RenderCallback = std::function<void()>;
    using EventCallback = std::function<void(Event)>;

    MediaSession(HWND notifyWindow, D3DContext& renderer);
    ~MediaSession();

    MediaSession(const MediaSession&) = delete;
    MediaSession& operator=(const MediaSession&) = delete;

    void Initialize(StatusCallback statusCallback, RenderCallback renderCallback,
                    EventCallback eventCallback);
    void Shutdown();

    // 服务线程回投的窗口消息；返回 true 表示消息已被消费。
    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void Open(const std::wstring& path, bool rescanDirectory);
    void GoNext();
    void GoPrevious();
    void DeleteCurrent(bool permanent);

    // 设备丢失前释放设备相关资源，设备重建后按原媒体类型恢复。
    void PrepareForDeviceReset();
    void ReloadAfterDeviceReset();

    const std::wstring& current_path() const { return currentPath_; }
    const ImageBitmap* image() const { return imageBitmap_.get(); }
    VideoPresenter* video() { return videoPresenter_.get(); }
    bool VideoActive() const;
    const FolderIndex* index() const { return folderIndex_.get(); }

private:
    void OnImageReady(std::unique_ptr<ImageLoadResult> result);
    void OnIndexReady(std::unique_ptr<FolderIndex::ScanResult> result);
    void OnDeleteResult(std::unique_ptr<DeleteResult> result);
    void RestoreCurrentAfterRollback();
    void SetStatus(std::wstring text, bool error);
    void RequestRender();
    void Emit(Event event);

    HWND notifyWindow_ = nullptr;
    D3DContext& renderer_;
    std::unique_ptr<FolderIndex> folderIndex_;
    std::unique_ptr<ImageLoader> imageLoader_;
    std::unique_ptr<DeleteService> deleteService_;
    std::unique_ptr<VideoPresenter> videoPresenter_;
    std::unique_ptr<ImageBitmap> imageBitmap_;
    std::wstring currentPath_;
    uint64_t currentGeneration_ = 0;
    Stopwatch mediaOpenStopwatch_;
    bool initialized_ = false;
    bool reloadingVideo_ = false;
    StatusCallback statusCallback_;
    RenderCallback renderCallback_;
    EventCallback eventCallback_;
};

}  // namespace mediapeek
