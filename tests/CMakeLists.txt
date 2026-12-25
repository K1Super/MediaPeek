add_executable(MediaPeekTests
    test_main.cpp
    association_tests.cpp
    audio_tag_tests.cpp
    audio_queue_tests.cpp
    audio_layout_tests.cpp
    audio_session_tests.cpp
    audio_scan_tests.cpp
    smooth_scroll_tests.cpp
)
mediapeek_common_options(MediaPeekTests)
target_link_libraries(MediaPeekTests PRIVATE
    mediapeek_foundation
    mediapeek_media
    mediapeek_image
    mediapeek_edit
    mediapeek_audio_core
    mediapeek_video
    mediapeek_design
    mediapeek_interaction
    mediapeek_render
    windowscodecs
    ole32
    d2d1
    d3d11
    dxgi
    shlwapi
)
add_custom_command(TARGET MediaPeekTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${FFMPEG_ROOT}/bin" "$<TARGET_FILE_DIR:MediaPeekTests>/runtime"
    VERBATIM
)
add_test(NAME MediaPeekTests COMMAND MediaPeekTests)

add_executable(MediaPeekVideoTests
    video_transcode_tests.cpp
)
mediapeek_common_options(MediaPeekVideoTests)
target_include_directories(MediaPeekVideoTests SYSTEM PRIVATE "${FFMPEG_ROOT}/include")
target_link_libraries(MediaPeekVideoTests PRIVATE
    mediapeek_foundation
    mediapeek_image
    mediapeek_edit
    mediapeek_video
    delayimp
)
target_link_options(MediaPeekVideoTests PRIVATE ${FFMPEG_DELAYLOAD_OPTIONS})
add_custom_command(TARGET MediaPeekVideoTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${FFMPEG_ROOT}/bin" "$<TARGET_FILE_DIR:MediaPeekVideoTests>/runtime"
    VERBATIM
)
add_test(NAME MediaPeekVideoTests COMMAND MediaPeekVideoTests)
