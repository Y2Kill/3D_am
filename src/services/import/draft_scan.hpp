#pragma once
#include "am/services/import/scan.hpp"

namespace am::import::detail {
// Only requested by ImportDraft. Preserve raw path ancestry and the scanner's
// original exclusion/link decisions even for files outside every candidate.
struct DraftScan {
  std::vector<std::size_t> parents;
  // Immutable per-node classification, independent of subsequent entry edits.
  std::vector<bool> payload;
  std::vector<PlanJson> outside;
};
Result<SourceInventory> inventory(const ScanRequest&, DraftScan*);
ImportPlan finish_plan(PlanJson);
}  // namespace am::import::detail
