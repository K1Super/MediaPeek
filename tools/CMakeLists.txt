add_executable(MediaPeekMediaGen
    media_fixture_gen.cpp
)
mediapeek_common_options(MediaPeekMediaGen)
target_include_directories(MediaPeekMediaGen SYSTEM PRIVATE "${FFMPEG_ROOT}/include")
target_link_libraries(MediaPeekMediaGen PRIVATE mediapeek_video delayimp)
target_link_options(MediaPeekMediaGen PRIVATE ${FFMPEG_DELAYLOAD_OPTIONS})
add_custom_command(TARGET MediaPeekMediaGen POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${FFMPEG_ROOT}/bin" "$<TARGET_FILE_DIR:MediaPeekMediaGen>/runtime"
    VERBATIM
)

add_executable(MediaPeekVideoSpikes
    video_spikes.cpp
)
mediapeek_common_options(MediaPeekVideoSpikes)
target_link_libraries(MediaPeekVideoSpikes PRIVATE mediapeek_mpv d3d11 dxgi)
add_custom_command(TARGET MediaPeekVideoSpikes POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:MediaPeekVideoSpikes>/runtime"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MPV_ROOT}/libmpv-2.dll"
        "$<TARGET_FILE_DIR:MediaPeekVideoSpikes>/runtime/libmpv-2.dll"
    VERBATIM
)

add_executable(MediaPeekBench
    bench.cpp
)
mediapeek_common_options(MediaPeekBench)
target_link_libraries(MediaPeekBench PRIVATE mediapeek_image windowscodecs ole32 propsys)
