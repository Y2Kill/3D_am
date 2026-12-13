#pragma once
#include "am/services/import/scan.hpp"
namespace am::import {
Result<void> match_candidates(SourceInventory&, const ScanRequest&);
}
