#include "foundation/shell/file_dialog.h"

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
        {L"图片、视频和音乐",
         L"*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.gif;*.webp;*.bmp;*.dib;*.tif;*.tiff;*.ico;*.avif;"
         L"*.heic;*.heif;*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.wmv;*.flv;*.ts;*.m2ts;*.mts;"
         L"*.mpg;*.mpeg;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.wav;*.wma"},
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

std::optional<std::wstring> PromptOpenFolder(HWND owner) {
    ComPtr<IFileOpenDialog> dialog;
    const HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) {
        return std::nullopt;
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"打开音乐文件夹");
    if (FAILED(dialog->Show(owner))) {
        return std::nullopt;
    }
    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) {
        return std::nullopt;
    }
    LPWSTR folderPath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &folderPath)) ||
        folderPath == nullptr) {
        return std::nullopt;
    }
    std::wstring result(folderPath);
    CoTaskMemFree(folderPath);
    return result;
}

std::optional<std::wstring> PromptSaveImageFile(HWND owner, const std::wstring& defaultName,
                                                const std::wstring& defaultExtension) {
    ComPtr<IFileSaveDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) {
        return std::nullopt;
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    const COMDLG_FILTERSPEC filters[] = {
        {L"PNG 图像", L"*.png"},
        {L"JPEG 图像", L"*.jpg;*.jpeg"},
        {L"BMP 图像", L"*.bmp"},
        {L"TIFF 图像", L"*.tif;*.tiff"},
    };
    dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    UINT filterIndex = 1;
    if (_wcsicmp(defaultExtension.c_str(), L".jpg") == 0 ||
        _wcsicmp(defaultExtension.c_str(), L".jpeg") == 0) {
        filterIndex = 2;
    } else if (_wcsicmp(defaultExtension.c_str(), L".bmp") == 0) {
        filterIndex = 3;
    } else if (_wcsicmp(defaultExtension.c_str(), L".tif") == 0 ||
               _wcsicmp(defaultExtension.c_str(), L".tiff") == 0) {
        filterIndex = 4;
    }
    dialog->SetFileTypeIndex(filterIndex);
    dialog->SetDefaultExtension(defaultExtension.c_str());
    dialog->SetFileName(defaultName.c_str());
    dialog->SetTitle(L"另存图片");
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

std::optional<std::wstring> PromptSaveVideoFile(HWND owner, const std::wstring& defaultName) {
    ComPtr<IFileSaveDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) {
        return std::nullopt;
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    const COMDLG_FILTERSPEC filters[] = {
        {L"MP4 视频", L"*.mp4"},
    };
    dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    dialog->SetFileTypeIndex(1);
    dialog->SetDefaultExtension(L"mp4");
    dialog->SetFileName(defaultName.c_str());
    dialog->SetTitle(L"另存视频");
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
