#include "domain/image/jpeg_lossless.h"

#include <windows.h>
#include <jpeglib.h>
extern "C" {
#include <transupp.h>
}

#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "foundation/platform/win32_error.h"

#pragma warning(push)
// jmp_buf 在 x64 下要求 16 字节对齐，pub 必须保持首成员以匹配 libjpeg 的 jpeg_error_mgr 指针回投，内部填充属预期布局。
#pragma warning(disable : 4324)
#pragma warning(disable : 4611)  // libjpeg 以 setjmp 处理错误；状态对象在堆上，不经析构路径。

namespace mediapeek {
namespace {

constexpr size_t kMaxJpegBytes = 1024ull * 1024ull * 1024ull;

struct JpegErrorManager {
    jpeg_error_mgr pub;
    jmp_buf jump;
    char message[JMSG_LENGTH_MAX]{};
};

void ErrorExit(j_common_ptr cinfo) {
    auto* error = reinterpret_cast<JpegErrorManager*>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, error->message);
    longjmp(error->jump, 1);
}

std::wstring WidenMessage(const char* message) {
    if (message == nullptr || *message == '\0') {
        return L"JPEG 编解码失败";
    }
    const int length = MultiByteToWideChar(CP_ACP, 0, message, -1, nullptr, 0);
    if (length <= 1) {
        return L"JPEG 编解码失败";
    }
    std::wstring result(static_cast<size_t>(length - 1), L'\0');
    MultiByteToWideChar(CP_ACP, 0, message, -1, result.data(), length);
    return result;
}

JXFORM_CODE ToJxform(Dihedral transform) {
    switch (transform) {
        case Dihedral::Identity:
            return JXFORM_NONE;
        case Dihedral::FlipHorizontal:
            return JXFORM_FLIP_H;
        case Dihedral::Rotate180:
            return JXFORM_ROT_180;
        case Dihedral::FlipVertical:
            return JXFORM_FLIP_V;
        case Dihedral::Transpose:
            return JXFORM_TRANSPOSE;
        case Dihedral::Rotate90:
            return JXFORM_ROT_90;
        case Dihedral::Transverse:
            return JXFORM_TRANSVERSE;
        case Dihedral::Rotate270:
            return JXFORM_ROT_270;
    }
    return JXFORM_NONE;
}

struct TransformState {
    jpeg_decompress_struct source{};
    jpeg_compress_struct destination{};
    JpegErrorManager error{};
    jvirt_barray_ptr* sourceCoefficients = nullptr;
    jvirt_barray_ptr* destinationCoefficients = nullptr;
    FILE* outputFile = nullptr;
    bool sourceCreated = false;
    bool destinationCreated = false;
};

void Cleanup(TransformState& state) {
    if (state.destinationCreated) {
        jpeg_destroy_compress(&state.destination);
        state.destinationCreated = false;
    }
    if (state.sourceCreated) {
        jpeg_destroy_decompress(&state.source);
        state.sourceCreated = false;
    }
    if (state.outputFile != nullptr) {
        std::fclose(state.outputFile);
        state.outputFile = nullptr;
    }
}

bool Finish(TransformState* state, bool result) {
    Cleanup(*state);
    delete state;
    return result;
}

bool InspectWithManager(const uint8_t* data, size_t size, Dihedral transform,
                        JpegInspection& inspection, std::wstring& error) {
    inspection = JpegInspection{};
    auto* state = new TransformState();
    state->source.err = jpeg_std_error(&state->error.pub);
    state->error.pub.error_exit = ErrorExit;
    if (setjmp(state->error.jump) != 0) {
        error = WidenMessage(state->error.message);
        return Finish(state, false);
    }
    jpeg_create_decompress(&state->source);
    state->sourceCreated = true;
    jpeg_mem_src(&state->source, const_cast<unsigned char*>(data),
                 static_cast<unsigned long>(size));
    jpeg_read_header(&state->source, TRUE);

    inspection.width = state->source.image_width;
    inspection.height = state->source.image_height;
    inspection.componentCount = state->source.num_components;
    inspection.maxHorizontalSampling = state->source.max_h_samp_factor;
    inspection.maxVerticalSampling = state->source.max_v_samp_factor;
    inspection.progressive = state->source.progressive_mode != FALSE;
    inspection.arithmetic = state->source.arith_code != FALSE;
    inspection.perfect = jtransform_perfect_transform(
                             inspection.width, inspection.height,
                             inspection.maxHorizontalSampling * DCTSIZE,
                             inspection.maxVerticalSampling * DCTSIZE, ToJxform(transform)) != FALSE;
    inspection.ok = inspection.width > 0 && inspection.height > 0;
    return Finish(state, true);
}

}  // namespace

bool InspectJpegBytes(const std::vector<uint8_t>& source, Dihedral transform,
                      JpegInspection& inspection, std::wstring& error) {
    if (source.empty()) {
        error = L"JPEG 数据为空";
        return false;
    }
    return InspectWithManager(source.data(), source.size(), transform, inspection, error);
}

bool TransformJpegBytes(const std::vector<uint8_t>& source, Dihedral transform,
                        std::vector<uint8_t>& out, bool& perfect, std::wstring& error) {
    perfect = false;
    out.clear();
    if (source.empty()) {
        error = L"JPEG 数据为空";
        return false;
    }
    auto* state = new TransformState();
    state->source.err = jpeg_std_error(&state->error.pub);
    state->error.pub.error_exit = ErrorExit;
    if (setjmp(state->error.jump) != 0) {
        error = WidenMessage(state->error.message);
        return Finish(state, false);
    }

    jpeg_create_decompress(&state->source);
    state->sourceCreated = true;
    jpeg_mem_src(&state->source, const_cast<unsigned char*>(source.data()),
                 static_cast<unsigned long>(source.size()));
    jcopy_markers_setup(&state->source, JCOPYOPT_ALL);
    jpeg_read_header(&state->source, TRUE);

    if (state->source.num_components != 1 && state->source.num_components != 3) {
        error = L"CMYK/YCCK JPEG 暂不支持编辑保存";
        return Finish(state, false);
    }

    const JXFORM_CODE jxform = ToJxform(transform);
    perfect = jtransform_perfect_transform(
                  state->source.image_width, state->source.image_height,
                  state->source.max_h_samp_factor * DCTSIZE,
                  state->source.max_v_samp_factor * DCTSIZE, jxform) != FALSE;
    if (!perfect) {
        return Finish(state, true);
    }

    jpeg_transform_info options{};
    options.transform = jxform;
    options.perfect = TRUE;
    options.trim = FALSE;
    if (!jtransform_request_workspace(&state->source, &options)) {
        perfect = false;
        return Finish(state, true);
    }

    state->sourceCoefficients = jpeg_read_coefficients(&state->source);
    state->destination.err = &state->error.pub;
    jpeg_create_compress(&state->destination);
    state->destinationCreated = true;
    jpeg_copy_critical_parameters(&state->source, &state->destination);

    state->destination.progressive_mode = state->source.progressive_mode;
    state->destination.arith_code = state->source.arith_code;
    state->destination.optimize_coding = TRUE;
    FILE* outputFile = nullptr;
    if (tmpfile_s(&outputFile) != 0 || outputFile == nullptr) {
        error = L"无法创建 JPEG 临时输出";
        return Finish(state, false);
    }
    state->outputFile = outputFile;
    jpeg_stdio_dest(&state->destination, state->outputFile);

    state->destinationCoefficients = jtransform_adjust_parameters(
        &state->source, &state->destination, state->sourceCoefficients, &options);
    jpeg_write_coefficients(&state->destination, state->destinationCoefficients);
    jcopy_markers_execute(&state->source, &state->destination, JCOPYOPT_ALL);
    jtransform_execute_transform(&state->source, &state->destination,
                                 state->sourceCoefficients, &options);
    jpeg_finish_compress(&state->destination);
    state->destinationCreated = false;
    jpeg_destroy_compress(&state->destination);
    jpeg_finish_decompress(&state->source);
    state->sourceCreated = false;
    jpeg_destroy_decompress(&state->source);

    if (state->outputFile != nullptr) {
        std::fflush(state->outputFile);
        if (std::fseek(state->outputFile, 0, SEEK_END) == 0) {
            const long size = std::ftell(state->outputFile);
            if (size > 0 && std::fseek(state->outputFile, 0, SEEK_SET) == 0) {
                out.resize(static_cast<size_t>(size));
                if (std::fread(out.data(), 1, out.size(), state->outputFile) != out.size()) {
                    out.clear();
                }
            }
        }
        std::fclose(state->outputFile);
        state->outputFile = nullptr;
    }
    return Finish(state, !out.empty());
}

bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out, std::wstring& error) {
    out.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法读取文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 ||
        static_cast<uint64_t>(size.QuadPart) > kMaxJpegBytes) {
        CloseHandle(file);
        error = L"文件尺寸无效或过大";
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    size_t offset = 0;
    while (offset < out.size()) {
        const DWORD chunk = static_cast<DWORD>(
            (out.size() - offset) > 1024 * 1024 ? 1024 * 1024 : (out.size() - offset));
        DWORD read = 0;
        if (!ReadFile(file, out.data() + offset, chunk, &read, nullptr) || read == 0) {
            CloseHandle(file);
            error = L"读取文件失败（" + FormatWin32Error(GetLastError()) + L"）";
            return false;
        }
        offset += read;
    }
    CloseHandle(file);
    return true;
}

bool WriteWholeFile(const std::wstring& path, const uint8_t* data, size_t size,
                    std::wstring& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法写入文件（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    size_t offset = 0;
    while (offset < size) {
        const DWORD chunk = static_cast<DWORD>(
            (size - offset) > 1024 * 1024 ? 1024 * 1024 : (size - offset));
        DWORD written = 0;
        if (!WriteFile(file, data + offset, chunk, &written, nullptr) || written == 0) {
            CloseHandle(file);
            error = L"写入文件失败（" + FormatWin32Error(GetLastError()) + L"）";
            return false;
        }
        offset += written;
    }
    if (!FlushFileBuffers(file)) {
        CloseHandle(file);
        error = L"刷新文件失败（" + FormatWin32Error(GetLastError()) + L"）";
        return false;
    }
    CloseHandle(file);
    return true;
}

}  // namespace mediapeek

#pragma warning(pop)
