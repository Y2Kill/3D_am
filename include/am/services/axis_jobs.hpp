#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "am/jobs/executor.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/model_axis.hpp"

namespace am::model_axis {
inline constexpr char job_type[] = "asset.model_up_axis";
struct Request {
  std::string asset_id, axis;
  std::uint64_t expected_rev = 0;
  std::optional<std::string> expected_manifest_sha256;
  std::vector<std::string> file_ids;
  bool all = false, yes = false;
};
Result<Json> list(catalog::Catalog&, const std::string& asset);
Result<contracts::JobSpec> prepare(catalog::Catalog&, const Request&);
Result<void> register_jobs(jobs::HandlerRegistry&, catalog::Catalog&, std::string device,
                           std::optional<commit::FaultHooks> test_hooks = {});
Json outcome(const Request&, std::string_view library = {}, std::string_view job = {});
Json failure(Json, const Error&);
}  // namespace am::model_axis
