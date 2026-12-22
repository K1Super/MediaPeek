#pragma once

#include "domain/audio/tags/tag_reader.h"
#include "domain/audio/tags/tag_util.h"

namespace mediapeek::tags {

TagReadResult ReadFlacTags(FileReader& file);

}  // namespace mediapeek::tags
