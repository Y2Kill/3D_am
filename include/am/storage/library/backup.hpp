#pragma once
#include <string_view>
#include <optional>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <map>
#include <set>
#include "am/storage/library/library.hpp"

namespace am::library {
// State-v2 operational setting, deliberately absent from userdata backups.
struct BackupSchedule {
  std::string to;
  std::int64_t interval_seconds = 0;
  bool include_trash = true, verify_source = false;
  std::optional<std::int64_t> last_run, last_success, last_failure;
  std::optional<std::string> last_error, last_job_id;
  std::optional<std::string> last_completeness, last_outcome;
  std::optional<std::int64_t> last_finished_attempt;
};
Result<std::optional<BackupSchedule>> backup_schedule(sqlite3* state);
Result<void> set_backup_schedule(sqlite3* state, const BackupSchedule&);
Result<void> clear_backup_schedule(sqlite3* state);
Result<void> backup_schedule_started(sqlite3* state, std::string_view job_id, std::int64_t now);
// A hint for readers. The queue transaction always checks again.
Result<bool> backup_due(sqlite3* state, std::int64_t now);
Result<void> finish_backup_schedule(sqlite3* state, std::int64_t now);
// Reconciles the previous attempt and atomically queues at most one due job.
// UTC seconds are injected by the caller; missed intervals never accumulate.
Result<std::optional<std::string>> queue_backup_schedule(sqlite3* state, std::int64_t now);
struct DatabaseCopyOptions {
  int pages_per_step = 32; // hypothesis: cancellation and fault-injection granularity
  std::stop_token stop;
  // Internal request-local tests/fault injection, never a plugin extension point.
  std::function<Result<void>(int remaining, int total)> after_step;
};
struct UserdataInfo {
  int schema_version = 0;
  std::uint64_t page_count = 0, page_size = 0;
};
// Reads the existing connection, including committed WAL pages. Does not checkpoint it.
Result<UserdataInfo> inspect_userdata(sqlite3*, std::optional<int> expected_version = {});
// A closed backup snapshot: inspect only the recorded main file, ignoring any
// unlisted WAL/journal sidecars. Does not create SQLite working files.
Result<UserdataInfo> inspect_userdata(const std::filesystem::path&, std::optional<int> expected_version = {});
// Only for the verified, disposable copy owned by selective restore.
Result<void> upgrade_staged_userdata(const std::filesystem::path&);
// The destination must not exist. SQLite writes the copy; no filesystem copying.
Result<void> backup_database(sqlite3* source, const std::filesystem::path& destination,
                             const DatabaseCopyOptions& = {});
// Called while repository commits are paused. Waits for an existing userdata
// transaction, blocks new calls on the owner's connection, and holds a SQLite
// write reservation while copying through a separate read connection. RAII
// releases both protections on failure; does not alter the owner's busy handler.
Result<void> backup_database_epoch(sqlite3* owner, const std::filesystem::path& destination,
                                   const DatabaseCopyOptions& = {});
// Explicit replacement of a private, initialized database using SQLite's backup API.
// Callers must close every destination connection first; source is a closed
// backup snapshot opened immutable/read-only, never supplemented by sidecars.
Result<void> restore_database(const std::filesystem::path& source, const std::filesystem::path& destination,
                              const DatabaseCopyOptions& = {});
struct UserdataMergeOptions {
  std::vector<std::string> tables;
  std::string on_conflict; // empty requires a decision; keep or backup
  bool yes = false, dry_run = false;
  std::stop_token stop;
  bool other_library = false;
  // Used only for --with-userdata. Empty optional means all rows.
  std::optional<std::map<std::string,std::string>> asset_ids;
  std::set<std::string> present_assets;
  // Consult the canonical placement of an unindexed endpoint on demand.
  std::function<bool(std::string_view)> endpoint_exists;
  // Internal request-local fault injection, never a plugin extension point.
  std::function<Result<void>(std::string_view table, std::size_t changed)> after_row;
  // Internal request-local hook between the read-only plan and the apply transaction.
  std::function<Result<void>()> before_apply;
};
struct UserdataMergeResult {
  repository::Json plan = repository::Json::array();
  bool unresolved = false, confirmation_required = false, partial = false, committed = false;
  std::size_t inserted = 0, updated = 0;
};
// Plan and merge run under one SQLite transaction. Dry runs and unresolved
// decisions roll back all provisional changes; target-only rows are never deleted.
Result<UserdataMergeResult> merge_userdata(sqlite3* target, const std::filesystem::path& source,
                                          const UserdataMergeOptions& = {});
// Index hints for restore planning (T-055). They never authorize a write:
// replacements still check revision and manifest under the commit lock.
struct IndexedAsset {
  std::string rel_path, zip_size, manifest_sha256, health;
  std::uint64_t revision = 0;
  std::int64_t zip_mtime_ns = 0;
  bool in_trash = false;
};
// Empty when the index requires a rebuild; otherwise the IDs of present assets:
// rows that are not missing and whose file under library_root exists.
Result<std::optional<std::set<std::string>>> indexed_present_assets(sqlite3* index, const std::filesystem::path& library_root);
Result<std::optional<IndexedAsset>> indexed_asset(sqlite3* index, std::string_view asset_id);
// The same modification time the indexer records for its sync by stat.
Result<std::int64_t> file_mtime_ns(const std::filesystem::path&);
// Read existing T-021 provenance in index.manifest_json; no new index columns.
Result<std::vector<std::string>> backup_copies(sqlite3* index, std::string_view source_asset_id);
// An active temporary backup directory must not be removed by another backup's
// orphan collector. Release the lease before publishing on Windows. No sidecar.
Result<std::shared_ptr<void>> lease_backup_directory(const std::filesystem::path&, bool for_cleanup = false);
} // namespace am::library
