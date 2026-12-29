#pragma once
#include <stop_token>
#include <mutex>
#include "am/foundation/tag_key.hpp"
#include "am/storage/db/index_store.hpp"
#include "am/storage/library/library.hpp"
#include "am/storage/db/job_store.hpp"
#include "am/storage/db/operation_log.hpp"

namespace am::match {
struct FeatureSnapshot;
}
namespace am::catalog {
struct Location {
  std::string rel_path, zip_size;
  std::int64_t zip_mtime_ns = 0;
  bool in_trash = false;
};
struct SkippedAsset {
  std::string path, reason, message_id;
};
struct RebuildOptions {
  std::stop_token stop;
  std::function<void(std::size_t done, std::size_t total)> progress;
};
struct RebuildTimings {
  std::chrono::nanoseconds read{}, write{}, longest_batch{}, pause{}, publication{}, longest_drop{};
  std::size_t batches = 0, rechecked = 0;
};
struct OnlineRebuildOptions {
  std::stop_token stop;
  std::function<void(std::size_t, std::size_t)> progress;
  std::size_t batch_size = 8;  // Hypothesis.
  // For an owner with no concurrent edits, such as one CLI command. Small
  // commits rewrite the same pages many times, which is very slow on an HDD.
  bool exclusive = false;
  RebuildTimings* timings = nullptr;
  // Request-local barriers and space override for deterministic fault tests.
  std::function<void(std::string_view)> checkpoint;
  std::optional<std::uintmax_t> available_bytes;
};
struct RebuildReport {
  std::size_t indexed = 0;
  std::vector<SkippedAsset> skipped;
  std::vector<std::string> ignored;
  std::int64_t duration_ms = 0;
};
struct SyncOptions {
  bool full = false;
  std::stop_token stop{};
};
struct SyncReport {
  std::size_t added = 0, updated = 0, unchanged = 0;
  std::vector<std::string> missing;
  std::vector<SkippedAsset> skipped;
  std::vector<std::string> ignored;
  std::int64_t duration_ms = 0;
  bool full = false;
};
enum class LibraryVerifyLevel { quick, full };
struct LibraryVerifyOptions {
  LibraryVerifyLevel level = LibraryVerifyLevel::quick;
  bool include_trash = true;
  std::function<void(std::size_t,std::size_t)> progress;
  std::function<bool()> cancelled;
};
struct LibraryVerifyStream { std::string id, path; };
struct LibraryVerifyItem {
  std::string asset_id, path, status, message_id;
  bool in_trash = false, indexed = false;
  std::optional<std::string> pointer;
  std::optional<LibraryVerifyStream> stream;
};
struct PreservedDamage {
  std::uint64_t count = 0, bytes = 0;
};
struct LibraryVerifyReport {
  LibraryVerifyLevel level = LibraryVerifyLevel::quick;
  std::size_t total = 0, checked = 0, ok = 0, warn = 0, corrupt = 0, unsupported = 0, unreadable = 0;
  bool cancelled = false, index_updated = false;
  std::vector<library::DatabaseCheck> databases;
  bool database_failed = false;
  std::vector<LibraryVerifyItem> items;
  std::vector<SkippedAsset> skipped;
  std::vector<std::string> ignored;
  std::vector<Error> warnings;
  std::int64_t duration_ms = 0;
  PreservedDamage damaged_preserved;
  std::size_t known_corrupt = 0;
};
// Reproject a clean index under the writer lock without recovery or ZIP reads.
Result<void> update_formats(const std::filesystem::path&, std::string_view expected_id);

enum class IndexPass { automatic, sync, full_sync, rebuild, rebuild_job };
struct OpenReport {
  std::optional<RebuildReport> rebuild;
  std::vector<commit::RecoveryItem> recovered;
  std::vector<std::string> reindexed;
  std::vector<std::string> jobs_requeued, jobs_failed;
  bool previous_session_unclosed = false;
  std::optional<SyncReport> sync;
  std::size_t pending_read_only = 0;
  std::vector<Error> warnings;
};
struct IndexerHooks {
  // Per-instance failure injection. No global state; empty in production.
  std::function<Result<void>(std::string_view)> before_update;
  std::function<Result<void>(std::size_t)> after_rebuild_insert;
  std::function<Result<void>(const std::filesystem::path&)> before_read;
  std::function<Result<void>(std::size_t)> after_sync_change;
  std::function<Result<void>(std::string_view)> before_log;
  std::function<void(const std::filesystem::path&)> after_read;
};
using unicode::tag_search_key;
class Indexer {
 public:
  Indexer(std::filesystem::path root, library::Library&, IndexerHooks = {}) noexcept;
  // original is the source text corresponding to the document, including opaque values.
  static Result<db::IndexRecord> map(const manifest::ManifestDocument&, std::string_view original, const Location&,
                                     const repository::VerificationReport&);
  Result<RebuildReport> rebuild(const RebuildOptions& = {});
  Result<SyncReport> sync(const SyncOptions& = {});
  Result<void> update(const repository::AssetRef&, bool in_trash = false, bool preserve_suggestions = false);
  Result<void> refresh(std::string_view asset_id);
  Result<LibraryVerifyReport> verify(const LibraryVerifyOptions&);
  Result<void> remove(std::string_view asset_id);
  Result<std::vector<db::IndexSummary>> list(bool include_trash = false) const;
  Result<bool> rebuild_required() const;
  Result<std::int64_t> count() const;
  Result<void> mark_rebuild_required();

 private:
  std::filesystem::path root_;
  library::Library& library_;
  db::IndexStore store_;
  IndexerHooks hooks_;
  friend class Catalog;
  mutable std::recursive_mutex mutex_;
  Result<RebuildReport> rebuild_impl(const RebuildOptions&, bool opening);
  struct Changes;
  Changes* changes_ = nullptr;
  void changed(std::string_view id, bool projected = false);
  Result<db::IndexRecord> read(const std::filesystem::path&, const std::string&, bool,
                               const match::FeatureSnapshot* features = nullptr) const;
};
struct CatalogChange {
  repository::ChangeResult change;
  std::vector<Error> warnings;
};
struct CatalogLifecycle {
  repository::LifecycleResult change;
  std::vector<Error> warnings;
};
struct CatalogCopy {
  repository::CopyResult copy;
  std::vector<Error> warnings;
};
// Owns the write owner and its observer. The stable Impl also keeps callbacks
// valid when Catalog is moved. Index failures never undo a committed ZIP.
class Catalog {
 public:
  static Result<Catalog> open(const std::filesystem::path&, library::OpenOptions = {}, IndexerHooks = {},
                              IndexPass = IndexPass::automatic, const RebuildOptions& = {});
  Catalog(Catalog&&) noexcept;
  Catalog& operator=(Catalog&&) noexcept;
  ~Catalog();
  Catalog(const Catalog&) = delete;
  Catalog& operator=(const Catalog&) = delete;
  library::Library& library() noexcept;
  Indexer& indexer() noexcept;
  const OpenReport& open_report() const noexcept;
  Result<RebuildReport> rebuild_online(const OnlineRebuildOptions& = {});
  const std::vector<Error>& operation_warnings() const noexcept;
  Result<void> refresh(std::string_view asset_id);
  Result<void> project_images(std::string_view asset_id, std::string_view manifest_sha256,
                              std::vector<db::IndexedImage> images);
  db::StateJobStore& job_store() noexcept;
  db::OperationLog& operation_log() noexcept;
  Result<LibraryVerifyReport> verify(const LibraryVerifyOptions& = {});
  Result<SyncReport> sync(const SyncOptions& = {});
  Result<CatalogChange> create(const repository::CreateRequest&);
  Result<CatalogChange> change(const repository::ChangeRequest&);
  Result<CatalogCopy> copy_independent(const repository::CopyRequest&);
  Result<CatalogLifecycle> trash(const repository::AssetRef&);
  Result<CatalogLifecycle> restore(const repository::AssetRef&);
  Result<CatalogLifecycle> purge(const repository::AssetRef&);
  Result<repository::ImportReadyResult> import_ready(const repository::ImportReadyRequest&,
                                                     repository::ImportReadyResult* failure_details = nullptr);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit Catalog(std::unique_ptr<Impl>);
};
}  // namespace am::catalog
