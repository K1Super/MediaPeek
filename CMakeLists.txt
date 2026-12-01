cmake_minimum_required(VERSION 3.25)

project(MediaPeek VERSION 0.1.0 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(mediapeek_core STATIC
    src/platform/path_utils.cpp
    src/media/media_list.cpp
    src/ui/view_state.cpp
    src/ui/video_input.cpp
    src/ui/ui_theme.cpp
    src/ui/window_text.cpp
    src/edit/edit_geometry.cpp
    src/edit/crop_geometry.cpp
)
target_include_directories(mediapeek_core PUBLIC src)
target_compile_definitions(mediapeek_core PUBLIC
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
)
target_compile_options(mediapeek_core PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /EHsc)
target_link_libraries(mediapeek_core PUBLIC d2d1)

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

add_library(mediapeek_imaging STATIC
    src/image/wic_decoder.cpp
    src/image/jpeg_header_probe.cpp
    src/image/exif_transform.cpp
    src/image/jpeg_lossless.cpp
    src/image/metadata_fixer.cpp
    src/image/wic_transform.cpp
    src/image/save_render.cpp
    src/platform/file_commit.cpp
    src/platform/temp_journal.cpp
    src/edit/save_pipeline.cpp
    third_party/jpeg-turbo/src/transupp.c
)
target_include_directories(mediapeek_imaging PUBLIC src)
target_include_directories(mediapeek_imaging PRIVATE
    third_party/jpeg-turbo/src
    "${JPEG_TURBO_BINARY_DIR}"
)
target_compile_definitions(mediapeek_imaging PUBLIC
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
)
target_compile_options(mediapeek_imaging PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /EHsc)
target_link_libraries(mediapeek_imaging
    PUBLIC mediapeek_core
    PRIVATE jpeg_static_imported windowscodecs ole32 d2d1 d3d11 dxgi propsys
)

add_executable(MediaPeek WIN32
    src/main.cpp
    src/app/application.cpp
    src/app/single_instance.cpp
    src/ui/main_window.cpp
    src/ui/main_window_render.cpp
    src/ui/main_window_actions.cpp
    src/ui/main_window_session.cpp
    src/ui/media_session.cpp
    src/ui/edit_controller.cpp
    src/ui/edit_controller_state.cpp
    src/ui/edit_controller_input.cpp
    src/ui/edit_controller_save.cpp
    src/ui/edit_controller_draw.cpp
    src/ui/edit_icons.cpp
    src/ui/edit_icon_paths.cpp
    src/ui/media_counter.cpp
    src/ui/edit_overlay_layout.cpp
    src/ui/image_viewport_input.cpp
    src/ui/video_presenter.cpp
    src/ui/status_indicator.cpp
    src/ui/window_chrome.cpp
    src/render/d3d_context.cpp
    src/render/ui_renderer.cpp
    src/image/image_loader.cpp
    src/media/folder_index.cpp
    src/diagnostics/perf_log.cpp
    src/shell/association.cpp
    src/shell/delete_service.cpp
    src/shell/file_dialog.cpp
    src/shell/media_context_menu.cpp
    src/video/mpv_api.cpp
    src/video/mpv_video_engine.cpp
    src/app/resources.rc
    src/app/app.manifest
)
set(MPV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mpv")
if(NOT EXISTS "${MPV_ROOT}/libmpv-2.dll" OR NOT EXISTS "${MPV_ROOT}/include/mpv/client.h")
    message(FATAL_ERROR "libmpv development files are missing under third_party/mpv")
endif()
file(SHA256 "${MPV_ROOT}/libmpv-2.dll" MPV_DLL_HASH)
if(NOT MPV_DLL_HASH STREQUAL "4e617d1867ec70d61c87fb5c625c0f9fabb885cc4655cf896344b5841594789c")
    message(FATAL_ERROR "libmpv-2.dll SHA256 mismatch: ${MPV_DLL_HASH}")
endif()
target_include_directories(MediaPeek PRIVATE src "${MPV_ROOT}/include")
target_link_libraries(MediaPeek PRIVATE
    mediapeek_core
    mediapeek_imaging
    d3d11
    dxgi
    d2d1
    dwrite
    windowscodecs
    shlwapi
    shell32
    advapi32
    ole32
    oleaut32
    uuid
    dwmapi
    propsys
)
target_compile_options(MediaPeek PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /EHsc /MP)
target_link_options(MediaPeek PRIVATE
    "/MANIFEST:EMBED"
    "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app/app.manifest"
)
add_custom_command(TARGET MediaPeek POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -DMPV_DLL=${MPV_ROOT}/libmpv-2.dll
        -DEXPECTED_HASH=4e617d1867ec70d61c87fb5c625c0f9fabb885cc4655cf896344b5841594789c
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/verify_mpv.cmake"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/libmpv-2.dll" "$<TARGET_FILE_DIR:MediaPeek>/libmpv-2.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/NOTICE.txt" "$<TARGET_FILE_DIR:MediaPeek>/libmpv-NOTICE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/LICENSE-LGPL-2.1.txt" "$<TARGET_FILE_DIR:MediaPeek>/libmpv-LICENSE-LGPL-2.1.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/jpeg-turbo/LICENSE.md"
        "$<TARGET_FILE_DIR:MediaPeek>/jpeg-turbo-LICENSE.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/jpeg-turbo/README.ijg"
        "$<TARGET_FILE_DIR:MediaPeek>/jpeg-turbo-README.ijg"
    VERBATIM
)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT MediaPeek)

enable_testing()

add_executable(MediaPeekTests
    tests/test_main.cpp
    src/ui/edit_overlay_layout.cpp
)
target_include_directories(MediaPeekTests PRIVATE src)
target_link_libraries(MediaPeekTests PRIVATE
    mediapeek_core
    mediapeek_imaging
    windowscodecs
    ole32
    d2d1
    d3d11
    dxgi
)
target_compile_options(MediaPeekTests PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /EHsc)
add_test(NAME MediaPeekTests COMMAND MediaPeekTests)

add_executable(MediaPeekBench
    tools/bench.cpp
)
target_include_directories(MediaPeekBench PRIVATE src)
target_link_libraries(MediaPeekBench PRIVATE mediapeek_imaging windowscodecs ole32 propsys)
target_compile_options(MediaPeekBench PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /EHsc)
