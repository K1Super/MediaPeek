mediapeek_layer_library(mediapeek_design
    SOURCES
        ui_theme.cpp
        edit_icons.cpp
        media_icons.cpp
        edit_icon_paths.cpp
        edit_overlay_layout.cpp
        video_edit_layout.cpp
        audio_layout.cpp
        window_text.cpp
    DEPS
        mediapeek_foundation
    PRIVATE_DEPS
        d2d1
)

add_subdirectory(components)
