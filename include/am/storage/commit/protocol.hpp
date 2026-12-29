#pragma once
#include <stop_token>
#include <chrono>
#include <functional>
#include "am/storage/db/commit_journal.hpp"
#include "am/storage/asset_zip/writer.hpp"

namespace am::commit {
enum class FaultPoint { after_lock, after_prepared, mid_write, after_finish, after_verify, after_preserve,
  after_verified_journal, before_replace, after_replace, after_committed_journal, after_indexed_journal };
std::string_view point_name(FaultPoint point) noexcept;
enum class Replacement { posix_rename, move_file_ex, rename };
std::string_view replacement_name(Replacement method) noexcept;
enum class StorageMode { full, write_with_limits, read_only_default };
enum class Durability { unknown, assumed, verified };
struct StorageCapabilities {
  std::uint64_t max_file_size = UINT64_MAX;
  StorageMode mode = StorageMode::read_only_default;
  std::optional<bool> posix_rename, replace_file, locks_reliable;
  Durability durability = Durability::unknown;
  std::string filesystem;
  bool remote = false;
};
// Optional injection surfaces; empty in normal operation. Mid-write counts sink
// bytes emitted while the producer is active, excluding header backpatches.
struct FaultHooks {
  // Invoked on POSIX immediately before syncing a directory entry change.
  std::function<Result<void>(const std::filesystem::path&)> before_directory_sync;
  std::function<Result<void>(FaultPoint)> point;
  std::optional<std::uint64_t> mid_write_after_bytes;
  std::function<Result<std::uint64_t>(const std::filesystem::path&)> free_space;
  std::function<Result<std::shared_ptr<asset_zip::RandomAccessSink>>(const std::filesystem::path&)> create_sink;
  std::optional<std::uint32_t> rename_ex_error;
  std::function<Result<void>(const std::filesystem::path&)> before_fallback;
  // Native hardlink error and copy sink injection, local to this request only.
  std::optional<int> preserve_link_error;
  std::function<Result<std::shared_ptr<asset_zip::RandomAccessSink>>(const std::filesystem::path&)> create_preserve_sink;
};
class AssetLock {
 public:
  ~AssetLock();
  AssetLock(AssetLock&&) noexcept;
  AssetLock& operator=(AssetLock&&) noexcept;
  static Result<AssetLock> acquire(const std::filesystem::path& library_root, std::string_view asset_id,
                                    std::chrono::milliseconds timeout = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit AssetLock(std::unique_ptr<Impl> impl);
};
struct CopyFileSource {
  std::filesystem::path path;
  std::optional<db::BaseSnapshot> expected;
  // Called under the asset lock, before preparing the journal row.
  std::function<Result<std::optional<db::BaseSnapshot>>()> prepare;
  // A verified duplicate/conflict can finish without publishing the temporary copy.
  std::function<Result<bool>(const db::NewFileEvidence&)> publish;
  // One-shot handoff of the verified ready asset. Release it at the end of
  // copying, before the after_finish checkpoint and the source stat check.
  std::function<std::shared_ptr<const asset_zip::RandomAccessSource>()> take_source{};
};
// Bytes are deltas from packing or ready-copy only. Names are relative.
using ImportProgress = std::function<void(std::string_view stage, std::string_view name,
                                          std::uint64_t bytes, bool file_complete)>;
struct CommitRequest {
  explicit CommitRequest(asset_zip::ReadBudget& b) : budget(b) {}
  asset_zip::ReadBudget& budget;
  std::filesystem::path library_root, target_path;
  std::string asset_id, kind = "update", op_id;
  std::optional<db::BaseSnapshot> base;
  // Explicit opt-in, valid only for restore_backup with a whole-file base.
  bool allow_unreadable_restore = false;
  std::optional<std::int64_t> expected_rev;
  std::optional<std::string> job_id;
  std::uint64_t estimated_size = 0;
  StorageCapabilities capabilities;
  asset_zip::ZipLimits zip_limits;
  std::shared_ptr<db::CommitJournal> journal;
  std::chrono::milliseconds lock_timeout{};
  std::function<Result<void>(asset_zip::ZipWriter&)> producer;
  std::optional<CopyFileSource> copy_source;
  std::function<Result<void>(const asset_zip::ZipArchive&)> verifier;
  std::function<Result<void>(const db::PendingOperation&)> on_committed;
  // Persists the preservation method before the verified journal transition.
  std::function<Result<void>(const db::PendingOperation&, std::string_view)> on_preserved;
  FaultHooks hooks;
  std::stop_token stop;
  // Optional business precondition under AssetLock, before journal/temp creation.
  std::function<Result<void>()> precondition;
  unsigned cpu_slots = 1;
  ImportProgress progress{};
  asset_zip::ReadCheckpoint verification_checkpoint{};
};
struct CommitResult {
  std::string op_id;
  std::uint64_t size = 0;
  std::string manifest_sha256;
  std::int64_t mtime_ns = 0;
  Replacement replacement = Replacement::posix_rename;
  asset_zip::WriteSummary summary;
  double file_hash_seconds = 0;
  bool no_op = false;
  std::string preserve_kind = {}, preserved = {};
};
Result<CommitResult> commit_zip(const CommitRequest& request);
// Location operations never parse or rewrite ZIP bytes. They use stat identity
// and the same asset lock and journal as ZIP commits.
struct LifecycleRequest {
  std::filesystem::path library_root;
  std::string asset_id, kind;
  std::shared_ptr<db::CommitJournal> journal;
  std::chrono::milliseconds lock_timeout{};
  std::function<Result<void>(const db::PendingOperation&)> on_committed;
  FaultHooks hooks;
};
Result<std::string> commit_lifecycle(const LifecycleRequest&);
Result<db::BaseSnapshot> inspect_zip(const std::filesystem::path& path, asset_zip::ReadBudget& budget,
                                   const asset_zip::ZipLimits& limits = {});
Result<db::BaseSnapshot> inspect_copy_source(const std::filesystem::path& path, bool hash_file = false);
struct PreservedSummary { std::uint64_t files = 0, bytes = 0; };
Result<PreservedSummary> inspect_preserved(const std::filesystem::path& library_root);
enum class RecoveryOutcome { rolled_back, completed, already_committed, cleaned, skipped_locked, skipped, failed };
std::string_view outcome_name(RecoveryOutcome outcome) noexcept;
struct RecoveryItem {
  std::string op_id;
  std::filesystem::path path;
  RecoveryOutcome outcome = RecoveryOutcome::failed;
  bool verifier_skipped = false;
  std::optional<Error> error;
  std::string detail;
};
struct RecoveryOptions {
  std::shared_ptr<db::CommitJournal> journal;
  std::function<Result<void>(const db::PendingOperation&)> on_committed;
  std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
  std::chrono::seconds orphan_age = std::chrono::hours(24);
  std::chrono::milliseconds lock_timeout{};
  asset_zip::ZipLimits zip_limits;
  FaultHooks hooks;
  // The journal was lost in this opening: orphan identity cannot be reconstructed.
  // Report these files without deleting them; ordinary retention applies next time.
  bool preserve_orphans = false;
  std::string orphan_reason = "journal_recreated";
};
Result<std::vector<RecoveryItem>> recover(const std::filesystem::path& library_root, const RecoveryOptions& options = {});
}  // namespace am::commit
