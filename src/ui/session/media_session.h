#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

#include "foundation/diagnostics/perf.h"
#include "domain/image/image_loader.h"
#include "domain/media/folder_index.h"
#include "presentation/render/d3d_context.h"
#include "foundation/shell/delete_service.h"
#include "ui/widgets/modal_dialog.h"
#include "ui/video/video_presenter.h"
#include "domain/video/playback/video_request.h"

namespace mediapeek {

// 媒体会话拥有目录索引、图片解码、删除与视频服务，并通过事件通知窗口层刷新。
// 窗口层只保留窗口生命周期、输入路由、渲染编排与全屏，不直接管理后台服务。
class MediaSession {
public:
    enum class Event {
        Opened,
        ImageReady,
        ImageReloaded,
        IndexReady,
        DeleteFinished,
        ContentCleared,
    };

    using StatusCallback = std::function<void(std::wstring, bool)>;
    using RenderCallback = std::function<void()>;
    using FrameCallback = std::function<void(int64_t delayUs)>;
    using EventCallback = std::function<void(Event)>;
    // 导航前置守卫：拿到继续动作，返回 false 表示已阻止或延迟（确认后由接收方执行动作）。
    using NavigationAction = std::function<void()>;
    using NavigationGuard = std::function<bool(NavigationAction)>;
    // 音频重定向：音频由独立 AudioSession 处理，图片/视频会话必须 fail-closed。
    using AudioOpenCallback = std::function<void(const std::wstring&)>;

    MediaSession(HWND notifyWindow, D3DContext& renderer);
    ~MediaSession();

    MediaSession(const MediaSession&) = delete;
    MediaSession& operator=(const MediaSession&) = delete;

    void Initialize(StatusCallback statusCallback, RenderCallback renderCallback,
                    EventCallback eventCallback, ShowDialogCallback showDialog);
    void SetFrameCallback(FrameCallback callback) { frameCallback_ = std::move(callback); }
    void PrepareVideoStandby();
    void SetNavigationGuard(NavigationGuard guard) { navigationGuard_ = std::move(guard); }
    void SetAudioOpenCallback(AudioOpenCallback callback) {
        audioOpenCallback_ = std::move(callback);
    }
    void Shutdown();

    // 服务线程回投的窗口消息；返回 true 表示消息已被消费。
    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void Open(const std::wstring& path, bool rescanDirectory);
    // 清空当前内容：停止视频与预载、失效在途图片/索引结果、清空索引与删除事务。
    // 用于内容模式切换（音频界面接管窗口）；不影响音频会话。
    void Clear();
    void GoNext();
    void GoPrevious();
    // 合并后的滚轮导航：只移动索引，最终目标只发起一次打开与一次预载刷新。
    void NavigateBySteps(int steps);
    void DeleteCurrent(bool permanent);
    bool CanEditCurrent() const;
    // 保存后静默重载进行中：源文件与内存中的 caps 尚未同步。
    bool reload_pending() const { return reloadSilently_; }
    // 静默重载失败：内存帧与源文件可能不一致，禁止再次编辑。
    bool source_caps_stale() const { return sourceCapsStale_; }
    // 保存后静默重载：保留旧帧直到新帧解码完成。
    void ReloadCurrentSilently();

    // 设备丢失前释放设备相关资源，设备重建后按原媒体类型恢复。
    void PrepareForDeviceReset();
    void ReloadAfterDeviceReset();

    const std::wstring& current_path() const { return currentPath_; }
    // 当前视频请求标识；照片或空闲时为 kInvalidVideoRequestId。
    VideoRequestId current_video_request_id() const { return currentVideoRequestId_; }
    // 当前路径是否为视频；不依赖播放器是否成功建立，用于编辑路由。
    bool CurrentIsVideo() const;
    const ImageBitmap* image() const { return imageBitmap_.get(); }
    const SourceCaps& source_caps() const { return sourceCaps_; }
    VideoPresenter* video() { return videoPresenter_.get(); }
    bool VideoActive() const;
    const FolderIndex* index() const { return folderIndex_.get(); }

private:
    struct PreloadSlotState {
        std::wstring path;
        VideoRequestId requestId = kInvalidVideoRequestId;
    };

    void OnImageReady(std::unique_ptr<ImageLoadResult> result);
    void OnIndexReady(std::unique_ptr<FolderIndex::ScanResult> result);
    void OnDeleteResult(std::unique_ptr<DeleteResult> result);
    void OpenInternal(const std::wstring& path, bool rescanDirectory);
    void GoNextInternal();
    void GoPreviousInternal();
    void NavigateByStepsInternal(int steps);
    void DeleteCurrentInternal(bool permanent);
    void StartDelete(DeleteMode mode);
    void RequestPermanentDeleteConfirm();
    void RollbackPermanentDelete(uint64_t token);
    void RestoreCurrentAfterRollback();
    // 按当前索引位置同步前后两个方向的预载目标；路径未变时复用请求标识。
    void RefreshVideoPreloads();
    void ClearPreloadTargets();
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
    SourceCaps sourceCaps_{};
    std::wstring currentPath_;
    VideoRequestId nextVideoRequestId_ = 0;
    VideoRequestId currentVideoRequestId_ = kInvalidVideoRequestId;
    PreloadSlotState preloadPrevious_;
    PreloadSlotState preloadNext_;
    uint64_t currentGeneration_ = 0;
    Stopwatch mediaOpenStopwatch_;
    bool initialized_ = false;
    bool reloadingVideo_ = false;
    bool reloadSilently_ = false;
    bool sourceCapsStale_ = false;
    StatusCallback statusCallback_;
    RenderCallback renderCallback_;
    FrameCallback frameCallback_;
    EventCallback eventCallback_;
    ShowDialogCallback showDialog_;
    std::unordered_map<uint64_t, Stopwatch> deleteStopwatches_;
    NavigationGuard navigationGuard_;
    AudioOpenCallback audioOpenCallback_;
};

}  // namespace mediapeek
