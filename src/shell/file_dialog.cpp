#include "shell/file_dialog.h"

#include <shobjidl.h>
#include <wrl/client.h>

#include <iterator>
#include <optional>
#include <string>

namespace mediapeek {
namespace {

using Microsoft::WRL::ComPtr;

}  // namespace

std::optional<std::wstring> PromptOpenMediaFile(HWND owner) {
    ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) {
        return std::nullopt;
    }

    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    const COMDLG_FILTERSPEC filters[] = {
        {L"图片和视频",
         L"*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.gif;*.webp;*.bmp;*.dib;*.tif;*.tiff;*.ico;*.avif;"
         L"*.heic;*.heif;*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.wmv;*.flv;*.ts;*.m2ts;*.mts;"
         L"*.mpg;*.mpeg"},
        {L"所有文件", L"*.*"},
    };
    dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    dialog->SetFileTypeIndex(1);
    dialog->SetTitle(L"打开媒体");

    hr = dialog->Show(owner);
    if (FAILED(hr)) {
        return std::nullopt;
    }

    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) {
        return std::nullopt;
    }
    LPWSTR filePath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &filePath)) || filePath == nullptr) {
        return std::nullopt;
    }
    std::wstring result(filePath);
    CoTaskMemFree(filePath);
    return result;
}

}  // namespace mediapeek
