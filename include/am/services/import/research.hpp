#pragma once
#include <map>

#include "am/services/import/scan.hpp"
#include "am/storage/archive/zip_input.hpp"

namespace am::import {
enum class ResearchLevel { inventory, structure, deep };
// Request-local controls for the common scanner. Import leaves these absent.
struct ResearchScan {
  struct ImageStream {
    std::function<Result<void>(std::span<const std::byte>)> write;
    std::function<Result<PlanJson>()> finish;
  };
  std::function<ImageStream()> image_stream;
  ResearchLevel level = ResearchLevel::structure;
  // Lookup reuses the walker without changing import/analysis defaults.
  bool lookup = false;
  std::optional<std::uint64_t> max_object_hash_bytes;
  std::filesystem::path temporary;
  // Only stat-identical files/subtrees approved by the analysis cache are supplied.
  std::function<std::optional<PlanJson>(const PlanJson&)> reuse_file;
  std::function<Result<std::uint64_t>(const std::filesystem::path&)> free_space;
  struct Budget {
    std::shared_ptr<archive::ZipInputJob> job;
    std::uint64_t bytes = 0, temp = 0, padded_bytes = 0, padded_temp = 0;
    std::uint64_t observed_bytes = 0, observed_temp = 0;
  };
  std::map<archive::ZipInputJob*, Budget> budgets;
  std::shared_ptr<archive::ZipInputJob> active;
  std::uint64_t max_bytes = 0, consumed_bytes = 0, temporary_bytes = 0;
  std::uint64_t peak_temp_bytes = 0;
  bool bookkeeping = false;
};
// Reservations account for bytes already consumed by other container contexts.
// Each context retains its own sticky error; the actual run budget stays common.
Result<void> prepare_research_job(const ScanRequest&, const std::shared_ptr<archive::ZipInputJob>&);
bool research_budget_exhausted(const ScanRequest&);
}  // namespace am::import
