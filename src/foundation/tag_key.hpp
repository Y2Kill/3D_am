#pragma once
#include "am/foundation/result.hpp"

namespace am::unicode {
// ADR-0052: NFKC, full default folding, trim and collapse Unicode whitespace.
Result<std::string> tag_search_key(std::string_view tag);
}
