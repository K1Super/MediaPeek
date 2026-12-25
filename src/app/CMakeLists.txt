add_executable(MediaPeek WIN32
    main.cpp
    application.cpp
    single_instance.cpp
    resources.rc
    app.manifest
)
mediapeek_common_options(MediaPeek)
mediapeek_track_sources(MediaPeek
    main.cpp
    application.cpp
    single_instance.cpp
)
target_link_libraries(MediaPeek PRIVATE
    mediapeek_ui
    d3d11
    dxgi
    d2d1
    dwrite
    windowscodecs
    shlwapi
    shell32
    imm32
    advapi32
    ole32
    oleaut32
    uuid
    dwmapi
    propsys
    delayimp
)
target_link_options(MediaPeek PRIVATE
    ${FFMPEG_DELAYLOAD_OPTIONS}
    "/MANIFEST:EMBED"
    "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/app.manifest"
)

add_custom_command(TARGET MediaPeek POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -DMPV_DLL=${MPV_ROOT}/libmpv-2.dll
        -DEXPECTED_HASH=4e617d1867ec70d61c87fb5c625c0f9fabb885cc4655cf896344b5841594789c
        -P "${PROJECT_SOURCE_DIR}/cmake/verify_mpv.cmake"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:MediaPeek>/runtime"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:MediaPeek>/licenses"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/libmpv-2.dll" "$<TARGET_FILE_DIR:MediaPeek>/runtime/libmpv-2.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${FFMPEG_ROOT}/bin" "$<TARGET_FILE_DIR:MediaPeek>/runtime"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/NOTICE.txt" "$<TARGET_FILE_DIR:MediaPeek>/licenses/libmpv-NOTICE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/LICENSE-LGPL-2.1.txt"
        "$<TARGET_FILE_DIR:MediaPeek>/licenses/libmpv-LICENSE-LGPL-2.1.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/third_party/jpeg-turbo/LICENSE.md"
        "$<TARGET_FILE_DIR:MediaPeek>/licenses/jpeg-turbo-LICENSE.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/third_party/jpeg-turbo/README.ijg"
        "$<TARGET_FILE_DIR:MediaPeek>/licenses/jpeg-turbo-README.ijg"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${FFMPEG_ROOT}/LICENSE-LGPL-2.1.txt"
        "$<TARGET_FILE_DIR:MediaPeek>/licenses/ffmpeg-LICENSE-LGPL-2.1.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${FFMPEG_ROOT}/NOTICE.txt" "$<TARGET_FILE_DIR:MediaPeek>/licenses/ffmpeg-NOTICE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${FFMPEG_ROOT}/LICENSE-zlib.txt"
        "$<TARGET_FILE_DIR:MediaPeek>/licenses/ffmpeg-LICENSE-zlib.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${FFMPEG_ROOT}/LICENSE-winpthreads.txt"
        "$<TARGET_FILE_DIR:MediaPeek>/licenses/ffmpeg-LICENSE-winpthreads.txt"
    VERBATIM
)
