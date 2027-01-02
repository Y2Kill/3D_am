#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <ostream>
#include <nlohmann/json.hpp>

#include "am/foundation/paths.hpp"
#include "am/foundation/result.hpp"
#include "am/storage/archive/host_client.hpp"
#include "am/services/match/match.hpp"

namespace am::import {
// Hypotheses for untrusted Internet Shortcut suggestions, independent of inventory limits.
inline constexpr std::size_t kShortcutBytes = 1024 * 1024;
inline constexpr std::size_t kShortcutLineBytes = 64 * 1024;
inline constexpr std::size_t kShortcutLinks = 256;
struct ResearchScan;
using PlanJson = nlohmann::json;
struct ImportProfile {
  PlanJson settings;
  std::string sha256;
  bool uses_payload_dir() const;
};
// Validates all v1 sections, including those deferred to import run.
Result<void> validate_profile(const ImportProfile&);
struct ImportPlan {
  PlanJson value;
};
// Folder diagnostics are service data only. The stable plan uses the v6 reason vocabulary.
enum class BoundaryReason {
  own_payload, parts_only, mixed, multiple_archives, branching, intermediate, loose, outside, manual
};
struct BoundaryDetail {
  std::string node, candidate;
  BoundaryReason reason;
  std::size_t child_folders = 0, archive_bases = 0, outside_files = 0;
};
// Common in-memory scan facts, before either import-plan or analysis serialization.
// There is no format/version envelope and no dependency on an output schema.
struct SourceInventory {
  PlanJson value;
  std::vector<BoundaryDetail> boundaries{};
  // Absent when projecting a saved plan, which omits the boundary strategy.
  std::optional<bool> payload_dir{};
};
enum class ScanStage { walk, archives, hashes, matching };
struct ScanProgress {
  std::uint64_t nodes = 0, files = 0;
  ScanStage stage = ScanStage::walk;
  std::filesystem::path current{};
  // Only raw input hashing has a bounded byte count. Archive probes are separate work.
  std::uint64_t hashed_bytes = 0;
  std::optional<std::uint64_t> hash_total{};
};
enum class ScanIo { stat, enumerate, open, header, hash, shortcut, zip_probe };
struct ScanHooks {
  // Per-request tests/fault injection of raw OS metadata; not a plugin extension point.
  paths::NodeDataHook node_data;
  std::function<Result<void>(const std::filesystem::path&, ScanIo)> before_io;
  // All source opens are read-only; also observes ZIP and shortcut probes.
  std::function<void(const std::filesystem::path&, bool writable)> on_open;
  std::function<void(const std::filesystem::path&)> on_library_asset_read;
  std::function<std::chrono::system_clock::time_point()> clock;
  std::function<std::chrono::steady_clock::time_point()> archive_clock;
  std::function<void(const std::filesystem::path&,std::size_t)> on_archive_read;
  // Request-local tests/fault injection, not a plugin extension point.
  archive::HostOptions archive_host;
  std::function<void(const std::filesystem::path&)> on_archive_hash;
  std::function<void(std::uint64_t)> on_archive_temporary;
  // Request-local observer of actual host openings; excludes the native ZIP reader.
  std::function<void(const std::vector<std::filesystem::path>&)> on_archive_open;
  std::function<void(std::size_t)> on_pending;
};
struct ScanRequest {
  match::Options matching;
  double min_crc_overlap = 0.3, near_crc_overlap = 0.9;  // Hypotheses, independent of Jaccard.
  std::vector<std::filesystem::path> roots;
  ImportProfile profile;
  bool single_candidate = false;
  std::optional<std::filesystem::path> library;
  bool hash_inputs = false, skip_identical = false;
  std::function<bool()> cancelled;
  std::function<void(const ScanProgress&)> on_progress;
  ScanHooks hooks;
  std::shared_ptr<ResearchScan> research;
  std::stop_token stop;
};
// Optional presentation count from the same inventory, never serialized in the plan.
Result<ImportPlan> scan(const ScanRequest&, std::size_t* outside_files = nullptr);
Result<SourceInventory> scan_sources(const ScanRequest&);
// Display and raw path facts shared with external-query presentation.
PlanJson describe_source_path(const std::filesystem::path&);
// Shared preflight for source/library overlap and optional plan publication.
Result<void> validate_scan_paths(const ScanRequest&, const std::optional<std::filesystem::path>& output = {});
// Returns an empty string if serialization cannot complete.
std::string serialize_plan(const ImportPlan&) noexcept;
Result<ImportPlan> parse_plan(std::string_view);
Result<void> validate_plan(const ImportPlan&);
Result<void> write_plan(const ImportPlan&, std::ostream&);
}  // namespace am::import
