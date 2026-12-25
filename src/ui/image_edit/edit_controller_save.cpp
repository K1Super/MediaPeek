#include "ui/image_edit/edit_controller.h"

#include <memory>

#include "foundation/messages/app_messages.h"
#include "foundation/diagnostics/perf_log.h"
#include "domain/edit/save_pipeline.h"
#include "foundation/platform/file_commit.h"
#include "foundation/platform/temp_journal.h"

namespace mediapeek {
namespace {

// 临时文件已被移走或删除后才移除日志；删除失败时保留条目，由启动清理兜底。
void ForgetJournalIfRemoved(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        TempJournal::Forget(path);
    }
}

}  // namespace

struct EditController::SaveResult {
    bool ok = false;
    bool nonPerfect = false;
    bool lossy = false;
    bool overwrite = false;
    uint32_t width = 0;
    uint32_t height = 0;
    std::wstring error;
};

struct EditController::SaveTaskState {
    std::wstring source;
    std::wstring destination;
    std::wstring finalTarget;
    bool overwrite = true;
    SourceCaps caps;
    EditState state;
};

void EditController::BeginSave(const std::wstring& sourcePath,
                               const std::wstring& destinationPath, bool overwrite,
                               bool allowLossy, const std::wstring& finalTarget) {
    if (saveThread_.joinable()) {
        saveThread_.join();
    }
    saving_ = true;
    saveCancel_.store(false);
    savePercent_ = 0;
    saveStatus_ = L"正在保存…";
    popup_ = EditPopup::None;
    // 保存面板接管界面：残留的退出过渡立即收束，避免保存条被裁剪覆盖层压住。
    EndCropTransition();
    saveStopwatch_.Restart();
    RequestRender();

    SaveTaskState task;
    task.source = sourcePath;
    task.destination = destinationPath;
    task.finalTarget = finalTarget;
    task.overwrite = overwrite;
    task.caps = caps_;
    task.state = state_;

    const HWND hwnd = hwnd_;
    saveThread_ = std::thread([this, hwnd, task, allowLossy] {
        auto result = std::make_unique<SaveResult>();
        result->overwrite = task.overwrite;
        std::wstring error;
        SourceLock lock;
        if (task.overwrite) {
            if (!lock.Open(task.source, error)) {
                result->error = error;
            } else if (!TempJournal::Record(task.destination, error)) {
                result->error = error;
            } else {
                SaveTask saveTask;
                saveTask.sourcePath = task.source;
                saveTask.destinationPath = task.destination;
                saveTask.caps = task.caps;
                saveTask.state = task.state;
                saveTask.allowLossyJpeg = allowLossy;
                const SaveOutcome outcome = ExecuteSaveTask(
                    saveTask, saveCancel_, [hwnd](int percent) {
                        PostMessageW(hwnd, WM_APP_EDIT_PROGRESS,
                                     static_cast<WPARAM>(percent), 0);
                    });
                result->nonPerfect = outcome.nonPerfect;
                result->lossy = outcome.lossy;
                result->width = outcome.width;
                result->height = outcome.height;
                if (!outcome.ok) {
                    result->error = outcome.error;
                    DeleteFileW(task.destination.c_str());
                } else if (!CommitOverwrite(lock, task.destination, error)) {
                    result->error = error;
                    DeleteFileW(task.destination.c_str());
                } else {
                    result->ok = true;
                }
                ForgetJournalIfRemoved(task.destination);
            }
        } else {
            if (!TempJournal::Record(task.destination, error)) {
                result->error = error;
            } else {
                SaveTask saveTask;
                saveTask.sourcePath = task.source;
                saveTask.destinationPath = task.destination;
                saveTask.caps = task.caps;
                saveTask.state = task.state;
                saveTask.allowLossyJpeg = allowLossy;
                const SaveOutcome outcome = ExecuteSaveTask(
                    saveTask, saveCancel_, [hwnd](int percent) {
                        PostMessageW(hwnd, WM_APP_EDIT_PROGRESS,
                                     static_cast<WPARAM>(percent), 0);
                    });
                result->nonPerfect = outcome.nonPerfect;
                result->lossy = outcome.lossy;
                result->width = outcome.width;
                result->height = outcome.height;
                if (!outcome.ok) {
                    result->error = outcome.error;
                    DeleteFileW(task.destination.c_str());
                } else if (!CommitNewFile(task.destination, task.finalTarget, error)) {
                    result->error = error;
                    DeleteFileW(task.destination.c_str());
                } else {
                    result->ok = true;
                }
                ForgetJournalIfRemoved(task.destination);
            }
        }
        SaveResult* raw = result.release();
        if (!PostMessageW(hwnd, WM_APP_EDIT_FINISHED, 0,
                          reinterpret_cast<LPARAM>(raw))) {
            delete raw;
        }
    });
}

void EditController::DiscardPendingSaveResult() {
    MSG message{};
    while (PeekMessageW(&message, hwnd_, WM_APP_EDIT_FINISHED, WM_APP_EDIT_FINISHED,
                        PM_REMOVE) != FALSE) {
        delete reinterpret_cast<SaveResult*>(message.lParam);
    }
}

void EditController::HandleSaveFinished(SaveResult* rawResult) {
    std::unique_ptr<SaveResult> result(rawResult);
    if (saveThread_.joinable()) {
        saveThread_.join();
    }
    saving_ = false;
    PerfLogEvent("edit_save_ms", saveStopwatch_.ElapsedMs());
    if (!result) {
        return;
    }
    if (result->nonPerfect) {
        saveStatus_.clear();
        popup_ = EditPopup::NonPerfect;
        if (setStatus_) {
            setStatus_(result->error.empty() ? L"该 JPEG 需要选择保存方式" : result->error, false);
        }
        RequestRender();
        return;
    }
    if (result->ok) {
        savePercent_ = 100;
        saveStatus_ = L"已保存";
        dirty_ = false;
        savedPreview_ = true;
        popup_ = EditPopup::None;
        if (setStatus_) {
            setStatus_(L"已保存", false);
        }
        const bool closeAfterSave = closeAfterSave_;
        closeAfterSave_ = false;
        std::function<void()> leave = std::move(pendingLeaveAction_);
        pendingLeaveAction_ = nullptr;
        if (onSaved_) {
            onSaved_();
        }
        RequestRender();
        if (leave) {
            leave();
        } else if (closeAfterSave) {
            PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
        return;
    }
    pendingLeaveAction_ = nullptr;
    closeAfterSave_ = false;
    saveStatus_ = result->error;
    if (setStatus_) {
        setStatus_(result->error.empty() ? L"保存失败" : result->error, true);
    }
    RequestRender();
}

}  // namespace mediapeek
