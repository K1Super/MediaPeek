#pragma once

#include <span>
#include <string>
#include <string_view>

namespace mediapeek {

enum class MediaKind {
    Unknown,
    Image,
    Video,
    Audio,
};

// 仅接受路径的最后一段扩展名，避免把目录名中的点误判为媒体类型。
MediaKind ClassifyMediaExtension(std::wstring_view path);
bool IsSupportedImageExtension(std::wstring_view path);
bool IsSupportedVideoExtension(std::wstring_view path);
bool IsSupportedAudioExtension(std::wstring_view path);
std::span<const std::wstring_view> ImageExtensions();
std::span<const std::wstring_view> VideoExtensions();
std::span<const std::wstring_view> AudioExtensions();

std::wstring GetFileName(const std::wstring& path);
std::wstring GetExtension(const std::wstring& path);
std::wstring GetParentDirectory(const std::wstring& path);
std::wstring NormalizePath(const std::wstring& path);
bool IsDirectory(const std::wstring& path);

}  // namespace mediapeek
