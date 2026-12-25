#pragma once
#include "am/services/import/draft.hpp"
namespace am::import {
Result<void> match_candidates(SourceInventory&, const ScanRequest&, MatchStamp* = nullptr);
Result<MatchStamp> current_match_stamp(const std::filesystem::path&);
}
