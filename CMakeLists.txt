cmake_minimum_required(VERSION 3.25)

project(MediaPeek VERSION 1.0.2.7 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# 统一产物目录：可执行文件与运行期依赖集中在 bin，静态库集中在 lib，发布路径不随目标目录漂移。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(MediaPeekCommon)

# libjpeg-turbo 明确不允许 add_subdirectory；用 ExternalProject 单独构建静态库。
include(ExternalProject)
set(JPEG_TURBO_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/jpeg-turbo")
set(JPEG_TURBO_BINARY_DIR "${CMAKE_BINARY_DIR}/jpeg-turbo")
ExternalProject_Add(jpeg_turbo_external
    SOURCE_DIR "${JPEG_TURBO_SOURCE_DIR}"
    BINARY_DIR "${JPEG_TURBO_BINARY_DIR}"
    CMAKE_ARGS
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>
        -DENABLE_SHARED=OFF
        -DENABLE_STATIC=ON
        -DWITH_SIMD=OFF
        -DWITH_ARITH_DEC=ON
        -DWITH_ARITH_ENC=ON
        -DWITH_TURBOJPEG=OFF
        -DWITH_JAVA=OFF
        -DWITH_FUZZ=OFF
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config $<CONFIG> --target jpeg-static
    INSTALL_COMMAND ""
    BUILD_BYPRODUCTS
        "${JPEG_TURBO_BINARY_DIR}/Release/jpeg-static.lib"
        "${JPEG_TURBO_BINARY_DIR}/Debug/jpeg-static.lib"
)
add_library(jpeg_static_imported STATIC IMPORTED GLOBAL)
set_target_properties(jpeg_static_imported PROPERTIES
    IMPORTED_CONFIGURATIONS "RELEASE;DEBUG"
    IMPORTED_LOCATION_RELEASE "${JPEG_TURBO_BINARY_DIR}/Release/jpeg-static.lib"
    IMPORTED_LOCATION_DEBUG "${JPEG_TURBO_BINARY_DIR}/Debug/jpeg-static.lib"
)
add_dependencies(jpeg_static_imported jpeg_turbo_external)

set(FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/verify_ffmpeg.cmake")
set(FFMPEG_DLLS
    avutil-61.dll
    avcodec-63.dll
    swresample-7.dll
    swscale-10.dll
    avfilter-12.dll
    avformat-63.dll
)
set(FFMPEG_TARGETS)
set(FFMPEG_DELAYLOAD_OPTIONS)
foreach(dll IN LISTS FFMPEG_DLLS)
    string(REGEX MATCH "^[a-z]+" ffmpeg_name "${dll}")
    get_filename_component(ffmpeg_dll_base "${dll}" NAME_WE)
    add_library(ffmpeg_${ffmpeg_name} SHARED IMPORTED)
    set_target_properties(ffmpeg_${ffmpeg_name} PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_ROOT}/bin/${dll}"
        IMPORTED_IMPLIB "${FFMPEG_ROOT}/lib/${ffmpeg_dll_base}.lib"
    )
    list(APPEND FFMPEG_TARGETS ffmpeg_${ffmpeg_name})
    list(APPEND FFMPEG_DELAYLOAD_OPTIONS "/DELAYLOAD:${dll}")
endforeach()

set(MPV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpv")
if(NOT EXISTS "${MPV_ROOT}/libmpv-2.dll" OR NOT EXISTS "${MPV_ROOT}/include/mpv/client.h")
    message(FATAL_ERROR "libmpv development files are missing under third_party/mpv")
endif()
file(SHA256 "${MPV_ROOT}/libmpv-2.dll" MPV_DLL_HASH)
if(NOT MPV_DLL_HASH STREQUAL "4e617d1867ec70d61c87fb5c625c0f9fabb885cc4655cf896344b5841594789c")
    message(FATAL_ERROR "libmpv-2.dll SHA256 mismatch: ${MPV_DLL_HASH}")
endif()

add_subdirectory(src)

enable_testing()
add_subdirectory(tests)
add_subdirectory(tools)

# 配置期结构门禁：唯一归属、单向依赖、目录平铺上限。
mediapeek_structure_gate()

set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT MediaPeek)
