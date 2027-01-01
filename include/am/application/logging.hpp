#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <stop_token>

#include "am/foundation/log.hpp"
#include "am/foundation/paths.hpp"

namespace am::asset_zip { class RandomAccessSink; }
namespace am::application {
struct LoggingOptions {
  std::filesystem::path directory;
  log::Level level = log::Level::info;
  // Hypotheses; not storage or performance requirements.
  std::uint64_t max_file_bytes = 10ull << 20, max_total_bytes = 100ull << 20;
  unsigned max_files_per_process = 3;
  // Hypotheses: reserve one slot for the new log and amortize old backlogs.
  unsigned max_total_files = 512, max_cleanup_files = 64;
  std::chrono::milliseconds flush_interval{2000};
  // Per-instance fault injection; empty in production.
  std::function<Result<void>()> before_write;
  std::function<Result<void>()> before_flush;
  std::function<Result<void>(const std::filesystem::path&)> before_remove;
};
Result<std::shared_ptr<log::Sink>> open_file_log(const LoggingOptions&);
// Publish buffered records before reading a live process log for export.
void flush_file_log(const std::shared_ptr<log::Sink>&) noexcept;
struct DiagnosticReplacement {
  std::filesystem::path path;
  paths::FileIdentity identity;
};
struct DiagnosticOptions {
  // Only the interactive Save As dialog may authorize replacing an existing ZIP.
  std::optional<DiagnosticReplacement> replacement;

  // Per-request raw metadata tests/fault injection; not a plugin extension point.
  paths::NodeDataHook node_data;
  std::filesystem::path output;
  std::optional<std::filesystem::path> log_directory, library;
  std::optional<std::string> since;
  bool dry_run = false;
  bool include_logs = true;  // False also disables the AM_LOG_DIR fallback.
  // Redaction values/roots supplied by tests in addition to identities from the OS/environment.
  std::vector<std::string> users, hosts, roots;
  std::function<void(const std::filesystem::path&)> on_read;
  // Internal request-local tests/fault injection, not CLI/configuration/plugin API.
  std::function<Result<std::shared_ptr<asset_zip::RandomAccessSink>>(const std::filesystem::path&)> create_sink;
  std::function<void(const std::filesystem::path&)> before_publish;
};
struct UnavailableDiagnosticSource {
  std::string source_kind, name, reason;
};
struct DiagnosticReport {
  std::vector<std::string> entries;
  std::uint64_t path_replacements = 0, name_replacements = 0, user_replacements = 0, host_replacements = 0;
  bool logs_available = false;
  std::vector<UnavailableDiagnosticSource> unavailable;
  std::string skipped_summary;
  // Successful export warnings, such as am.storage.publish_not_durable (T-054).
  std::vector<Error> warnings;
};
struct DiagnosticPackage {
  std::map<std::string, std::string> files;
  DiagnosticReport report;
};
using DiagnosticPreview = std::shared_ptr<const DiagnosticPackage>;
// Preparation ignores the output path. Saving only uses the destination and publication hooks.
Result<DiagnosticPreview> prepare_diagnostics(const DiagnosticOptions&, std::stop_token = {});
Result<DiagnosticReplacement> diagnostic_replacement(const DiagnosticOptions&);
Result<DiagnosticReport> save_diagnostics(const DiagnosticPackage&, const DiagnosticOptions&);
Result<DiagnosticReport> export_diagnostics(const DiagnosticOptions&);
// Strict RFC3339 UTC, allowing optional fractional seconds and numeric offsets.
bool valid_diagnostic_timestamp(std::string_view) noexcept;
}  // namespace am::application
