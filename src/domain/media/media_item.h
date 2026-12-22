#pragma once

#include <string>

#include "foundation/platform/path_utils.h"

namespace mediapeek {

enum class MediaItemState {
    Visible,
    PendingDelete,
    Deleted,
};

struct MediaItem {
    std::wstring path;
    std::wstring name;
    MediaKind kind = MediaKind::Unknown;
    MediaItemState state = MediaItemState::Visible;
};

}  // namespace mediapeek
