#pragma once
#include "am/jobs/executor.hpp"
#include "am/services/metadata/service.hpp"

namespace am::metadata {
using BulkHook = std::function<void(std::string_view, std::size_t)>;
Result<Json> suggestions(catalog::Catalog&, const std::string& asset);
Result<bool> dismissed(catalog::Catalog&, const std::string& asset, const std::string& candidate,
                       const std::string& basis);
// Resolve the selection before queueing. Only the frozen parameters are executed.
Result<contracts::JobSpec> prepare_bulk(catalog::Catalog&, Json input);
Result<void> validate_bulk(const contracts::JobSpec&);
Result<void> register_bulk(jobs::HandlerRegistry&, catalog::Catalog&, BulkHook = {});
}  // namespace am::metadata
