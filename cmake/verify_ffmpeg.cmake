# 校验 third_party/ffmpeg 的 DLL 哈希与许可证文件，防止未记录或被替换的二进制进入构建。
# 配置期由 CMakeLists.txt include；也可用 cmake -DFFMPEG_ROOT=... -P 单独执行。
if(NOT DEFINED FFMPEG_ROOT)
    message(FATAL_ERROR "FFMPEG_ROOT 未设置")
endif()
if(NOT DEFINED FFMPEG_MANIFEST)
    set(FFMPEG_MANIFEST "${FFMPEG_ROOT}/MANIFEST.txt")
endif()
if(NOT EXISTS "${FFMPEG_MANIFEST}")
    message(FATAL_ERROR "缺少 FFmpeg 清单文件：${FFMPEG_MANIFEST}")
endif()

file(STRINGS "${FFMPEG_MANIFEST}" manifest_lines)
set(verified_dlls "")
foreach(line IN LISTS manifest_lines)
    if(line MATCHES "^dll\\.([^=]+)\\.sha256=([0-9A-Fa-f]+)$")
        set(dll_name "${CMAKE_MATCH_1}")
        set(expected_hash "${CMAKE_MATCH_2}")
        set(dll_path "${FFMPEG_ROOT}/bin/${dll_name}")
        if(NOT EXISTS "${dll_path}")
            message(FATAL_ERROR "清单记录的 FFmpeg 文件缺失：${dll_path}")
        endif()
        file(SHA256 "${dll_path}" actual_hash)
        string(TOLOWER "${actual_hash}" actual_hash)
        string(TOLOWER "${expected_hash}" expected_hash)
        if(NOT actual_hash STREQUAL expected_hash)
            message(FATAL_ERROR
                "FFmpeg 文件哈希不匹配：${dll_name}\n期望 ${expected_hash}\n实际 ${actual_hash}")
        endif()
        list(APPEND verified_dlls "${dll_name}")
    endif()
endforeach()

if(NOT verified_dlls)
    message(FATAL_ERROR "FFmpeg 清单未记录任何 DLL 哈希：${FFMPEG_MANIFEST}")
endif()

file(GLOB shipped_dlls RELATIVE "${FFMPEG_ROOT}/bin" "${FFMPEG_ROOT}/bin/*.dll")
foreach(dll_name IN LISTS shipped_dlls)
    if(NOT dll_name IN_LIST verified_dlls)
        message(FATAL_ERROR "发现清单未记录的 FFmpeg 运行时文件：${dll_name}")
    endif()
endforeach()

foreach(required IN ITEMS
        LICENSE-LGPL-2.1.txt
        LICENSE-zlib.txt
        LICENSE-winpthreads.txt
        NOTICE.txt)
    if(NOT EXISTS "${FFMPEG_ROOT}/${required}")
        message(FATAL_ERROR "缺少 FFmpeg 许可证或声明文件：${FFMPEG_ROOT}/${required}")
    endif()
endforeach()

message(STATUS "FFmpeg 运行时校验通过：${verified_dlls}")
