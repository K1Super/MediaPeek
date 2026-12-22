#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mediapeek::tags {

// 标签读取的硬上限：所有声明尺寸都必须先通过这里，禁止按文件声明直接分配。
constexpr uint64_t kMaxTagHeaderBytes = 1024 * 1024;
constexpr uint64_t kMaxMetadataBlockBytes = 16 * 1024 * 1024;
constexpr size_t kMaxCommentBlockBytes = 4 * 1024 * 1024;
constexpr size_t kMaxCoverBytes = 12 * 1024 * 1024;
constexpr size_t kMaxTagItems = 256;
constexpr size_t kMaxTextFieldLength = 256;

class FileReader {
public:
    FileReader() = default;
    ~FileReader();

    FileReader(const FileReader&) = delete;
    FileReader& operator=(const FileReader&) = delete;

    bool Open(const std::wstring& path, std::wstring& error);
    uint64_t size() const { return size_; }
    // 越界返回 false，不进行部分读取。
    bool ReadAt(uint64_t offset, void* data, size_t size) const;
    bool ReadAt(uint64_t offset, std::vector<uint8_t>& out, size_t size) const;

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    uint64_t size_ = 0;
};

uint16_t ReadBe16(const uint8_t* data);
uint32_t ReadBe24(const uint8_t* data);
uint32_t ReadBe32(const uint8_t* data);
uint64_t ReadBe64(const uint8_t* data);
uint16_t ReadLe16(const uint8_t* data);
uint32_t ReadLe32(const uint8_t* data);
uint64_t ReadLe64(const uint8_t* data);
uint32_t ReadSyncSafe32(const uint8_t* data);

std::wstring DecodeLatin1(std::string_view bytes);
std::wstring DecodeUtf8(std::string_view bytes);
std::wstring DecodeUtf16(std::string_view bytes, bool bigEndian);
std::wstring SanitizeText(std::wstring text);
std::wstring NormalizeYear(std::wstring text);
bool KeyEquals(std::string_view key, const char* ascii);
bool ParseTrackNumber(std::string_view text, uint32_t& value);

}  // namespace mediapeek::tags
