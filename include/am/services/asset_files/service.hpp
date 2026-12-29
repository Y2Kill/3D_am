#pragma once
#include "am/jobs/executor.hpp"
#include "am/services/catalog/indexer.hpp"

namespace am::asset_files {
using Json = repository::Json;
struct Request {
  std::string action, asset_id, title;
  std::vector<std::string> tags;
  std::vector<std::vector<std::string>> categories;
  std::vector<std::filesystem::path> paths;
  // CLI supplies just the ID. Editors also pass the digest of the version displayed.
  repository::FileVersion target, cover;
  bool yes = false, keep_duplicates = false;
  // Optional for legacy multi-file jobs. A confirmed working copy supplies one digest.
  std::optional<std::string> source_sha256{};
};

Result<Json> list(catalog::Catalog&, const std::string& asset);
Result<contracts::JobSpec> prepare(catalog::Catalog&, const Request&);
// Runs the same streaming checks as the writer. Call on a worker, before confirmation.
Result<Json> preview(catalog::Catalog&, Request, std::stop_token = {});
// Resolve a working-copy checkpoint against asset history without executing the job.
Result<std::optional<Json>> completed(catalog::Catalog&, const contracts::JobRecord&);
Result<void> register_jobs(jobs::HandlerRegistry&, catalog::Catalog&, std::string device,
                           std::optional<commit::FaultHooks> test_hooks = {});
Json outcome(std::string_view action, std::string_view state, int code,
             std::string_view library = {}, std::string_view asset = {}, std::string_view job = {});
Json failure(Json result, const Error&);
}  // namespace am::asset_files
