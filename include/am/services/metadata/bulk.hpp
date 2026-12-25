#pragma once
#include "am/jobs/executor.hpp"
#include "am/services/metadata/service.hpp"

namespace am::metadata {
// Internal per-item notifications are independent of throttled job progress.
// A completed step is published only after its durable checkpoint.
struct BulkStep {
  std::string asset;
  size_t index, total;
  std::stop_token stop;
  bool completed = false;
  bool purged = false;
  std::optional<std::uint64_t> revision{};
  std::string job{};
};
using BulkObserver = std::function<void(const BulkStep&)>;
using BulkHook = std::function<void(std::string_view, std::size_t)>;
Result<Json> suggestions(catalog::Catalog&, const std::string& asset);
// Internal editor view retains the exact index row separately from the display values.
Result<Json> draft_suggestions(catalog::Catalog&, const std::string& asset);
// Use the exact version already checked by the details reader.
Result<Json> draft_suggestions(catalog::Catalog&, const repository::AssetSnapshot&);
Result<void> dismiss_suggestions(catalog::Catalog&, const std::string& asset, const Json& snapshots);
Result<bool> dismissed(catalog::Catalog&, const std::string& asset, const std::string& candidate,
                       const std::string& basis);
// Resolve the selection before queueing. Only the frozen parameters are executed.
Result<contracts::JobSpec> prepare_bulk(catalog::Catalog&, Json input);
Result<Json> plan_bulk(catalog::Catalog&, Json input, std::stop_token = {});
Result<void> validate_bulk(const contracts::JobSpec&);
Result<void> register_bulk(jobs::HandlerRegistry&, catalog::Catalog&, BulkHook = {}, BulkObserver = {});
}  // namespace am::metadata
