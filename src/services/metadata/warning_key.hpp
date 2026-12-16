#pragma once
#include "am/foundation/result.hpp"

namespace am::metadata {
Result<std::string> tag_warning_key(std::string_view tag);
}
