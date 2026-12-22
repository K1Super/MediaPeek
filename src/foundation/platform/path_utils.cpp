#include "foundation/platform/path_utils.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <vector>

namespace mediapeek {
namespace {

std::wstring ExtensionOf(std::wstring_view path) {
    const size_t slash = path.find_last_of(L"\\/");
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring_view::npos || (slash != std::wstring_view::npos && dot < slash)) {
        return {};
    }
    std::wstring extension(path.substr(dot));
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return extension;
}

bool MatchesAny(std::wstring_view extension, const std::wstring_view* values, size_t count) {
    return std::any_of(values, values + count,
                       [extension](std::wstring_view value) { return extension == value; });
}

constexpr std::wstring_view kImageExtensions[] = {
    L".jpg", L".jpeg", L".jpe", L".jfif", L".png", L".gif", L".webp", L".bmp",
    L".dib", L".tif", L".tiff", L".ico", L".avif", L".heic", L".heif",
};

constexpr std::wstring_view kVideoExtensions[] = {
    L".mp4", L".m4v", L".mov", L".mkv", L".webm", L".avi", L".wmv",
    L".flv", L".ts", L".m2ts", L".mts", L".mpg", L".mpeg",
};

constexpr std::wstring_view kAudioExtensions[] = {
    L".flac", L".mp3", L".m4a", L".ogg", L".opus", L".wav", L".wma",
};

}  // namespace

MediaKind ClassifyMediaExtension(std::wstring_view path) {
    const std::wstring extension = ExtensionOf(path);
    if (MatchesAny(extension, kImageExtensions, std::size(kImageExtensions))) {
        return MediaKind::Image;
    }
    if (MatchesAny(extension, kVideoExtensions, std::size(kVideoExtensions))) {
        return MediaKind::Video;
    }
    if (MatchesAny(extension, kAudioExtensions, std::size(kAudioExtensions))) {
        return MediaKind::Audio;
    }
    return MediaKind::Unknown;
}

bool IsSupportedImageExtension(std::wstring_view path) {
    return ClassifyMediaExtension(path) == MediaKind::Image;
}

bool IsSupportedVideoExtension(std::wstring_view path) {
    return ClassifyMediaExtension(path) == MediaKind::Video;
}

bool IsSupportedAudioExtension(std::wstring_view path) {
    return ClassifyMediaExtension(path) == MediaKind::Audio;
}

std::span<const std::wstring_view> ImageExtensions() {
    return kImageExtensions;
}

std::span<const std::wstring_view> VideoExtensions() {
    return kVideoExtensions;
}

std::span<const std::wstring_view> AudioExtensions() {
    return kAudioExtensions;
}

std::wstring GetFileName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring GetExtension(const std::wstring& path) { return ExtensionOf(path); }

std::wstring GetParentDirectory(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return L".";
    }
    if (slash == 0) {
        return path.substr(0, 1);
    }
    if (slash == 2 && path.size() >= 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
        return path.substr(0, 3);
    }
    return path.substr(0, slash);
}

std::wstring NormalizePath(const std::wstring& path) {
    if (path.empty()) {
        return {};
    }
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD length = GetFullPathNameW(path.c_str(), static_cast<DWORD>(buffer.size()),
                                               buffer.data(), nullptr);
        if (length == 0) {
            return path;
        }
        if (length < buffer.size()) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(length + 1);
    }
}

bool IsDirectory(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

}  // namespace mediapeek
