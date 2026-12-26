#pragma once
#include "am/application/asset_service.hpp"
#include <set>
#include "am/services/import/run.hpp"
#include "am/services/import/scan.hpp"
#include "am/services/import/research.hpp"
#include "am/application/job_service.hpp"

namespace am::application {
Result<import::ImportProfile> load_import_profile(std::string_view id_or_path = "default");
struct AnalyzeOptions {
  std::vector<std::filesystem::path> roots;
  std::string profile = "default";
  import::ResearchLevel level = import::ResearchLevel::structure;
  std::filesystem::path output;
  std::optional<std::filesystem::path> reuse;
  bool redact = false;
};
Result<AssetOutcome> analyze_sources(const AnalyzeOptions&, std::stop_token = {});

// Presentation counters are separate from the published JSON summary.
struct ScanConfidence {
  std::size_t high = 0, medium = 0, low = 0;
  std::optional<std::size_t> outside_files;
};
Result<AssetOutcome> scan_import(import::ScanRequest request, const std::filesystem::path& output,
                                 ScanConfidence* confidence = nullptr);
// Persist only this run's selected candidates in the owned library.
Result<import::QueuedRun> queue_import(catalog::Catalog&, import::ImportPlan, const std::set<std::string>&);
Result<AssetOutcome> run_import(const std::filesystem::path& plan,const std::filesystem::path& library,
                                bool enqueue_only=false,const JobServiceOptions& = {},std::stop_token = {});
}  // namespace am::application
