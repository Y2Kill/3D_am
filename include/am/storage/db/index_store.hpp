#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "am/storage/db/sqlite.hpp"

namespace am::db {
enum class IndexDate { created, modified };
// The SQL spelling must match the expression index, including the treatment of malformed dates.
std::string_view index_date_key(IndexDate) noexcept;

struct IndexedFile {
  std::string id, storage_path, name, size, sha256, origin_kind;
  std::optional<std::string> type_id;
  std::string name_key{};
};
struct IndexedEntry {
  std::string id, input_id, object_id, path, name, kind, result;
  std::optional<std::string> size, crc32, file_id;
};
struct IndexedObject {
  std::string id, input_id, kind, name;
  std::int64_t volume_index = -1;
  std::optional<std::string> size, sha256;
  std::string name_key{};
};
struct IndexedSource {
  std::string id, kind;
  std::optional<std::string> name, url;
};
struct IndexedField {
  std::string scope, owner_id, field_id;
  std::optional<std::string> type_id, txt, unit;
  std::optional<double> num;
};
struct IndexSummary {
  std::string asset_id, health;
  std::int64_t revision = 0, file_count = 0;
  std::optional<std::string> title, content_bytes;
  bool in_trash = false;
  bool operator==(const IndexSummary&) const = default;
};
struct IndexedImage {
  std::string ref, sha256;
  std::int64_t phash = 0, dhash = 0, w = 0, h = 0, algo_ver = 1;
  bool operator==(const IndexedImage&) const = default;
};
struct IndexRecord {
  std::vector<IndexedImage> images;
  IndexSummary summary;
  std::optional<std::string> set_sha256;
  std::vector<std::byte> minhash_sig;
  std::array<std::int64_t, 32> lsh_buckets{};
  std::string rel_path, zip_size, manifest_sha256, created_at, modified_at, formats = "[]", manifest_json;
  std::int64_t zip_mtime_ns = 0, format_major = 1, format_minor = 0;
  bool incomplete = false;
  bool stream_damage = false;
  std::optional<std::string> description, health_detail, primary_preview;
  std::string authors_text, tags_text, sources_text;
  std::vector<IndexedFile> files;
  std::vector<IndexedEntry> entries;
  std::vector<IndexedObject> objects;
  std::vector<IndexedSource> sources;
  std::vector<std::string> tags, categories, names;
  std::vector<IndexedField> fields;
};
struct IndexState {
  std::string asset_id, rel_path, zip_size, health;
  std::int64_t zip_mtime_ns = 0;
  std::string health_detail;
  bool stream_damage = false;
  std::int64_t revision = 0;
  std::string manifest_sha256;
  bool in_trash = false;
  bool operator==(const IndexState&) const = default;
};
struct IndexStat {
  std::string zip_size;
  std::int64_t zip_mtime_ns = 0;
  std::string rel_path;
  bool in_trash = false;
};
struct IndexMark {
  std::string asset_id, health, health_detail;
  std::optional<IndexStat> stat;
  bool stream_damage = false;
};
struct TrashSummary {
  std::uint64_t assets = 0;
  std::optional<std::string> bytes;
};
Result<TrashSummary> summarize_trash(const std::vector<std::string>& zip_sizes);
class IndexStore;
class IndexStatements;
class IndexTransaction {
 public:
  IndexTransaction(IndexTransaction&&) noexcept;
  IndexTransaction& operator=(IndexTransaction&&) noexcept;
  ~IndexTransaction();
  IndexTransaction(const IndexTransaction&) = delete;
  IndexTransaction& operator=(const IndexTransaction&) = delete;
  Result<void> insert(const IndexRecord&);
  Result<bool> images(std::string_view asset, std::vector<IndexedImage>);
  Result<void> mark(const IndexMark&);
  Result<void> commit();
  Result<void> commit(std::string_view rebuilt_at);

 private:
  IndexStore* store_;
  std::optional<Transaction> transaction_;
  std::unique_ptr<IndexStatements> statements_;
  // dirty_: a row was written; an empty sync commit leaves index_generation unchanged.
  bool empty_rebuild_ = false, corrupt_ = false, dirty_ = false;
  std::optional<Error> failure_;
  void finish() noexcept;
  Result<void> observed(Result<void>);
  IndexTransaction(IndexStore&, Transaction&&, bool empty = false);
  friend class IndexStore;
};
using IndexRebuild = IndexTransaction;
// A long build in small transactions would checkpoint the WAL inside almost
// every commit: random page writes and two syncs while writers wait. This moves
// that work to a second connection, so it runs less often and without the
// index lock. Construct and destroy it while holding that lock.
class DeferredCheckpoints {
 public:
  explicit DeferredCheckpoints(sqlite3* index);
  ~DeferredCheckpoints();
  DeferredCheckpoints(const DeferredCheckpoints&) = delete;
  DeferredCheckpoints& operator=(const DeferredCheckpoints&) = delete;
  // Call without the index lock. A no-op until enough WAL frames accumulate.
  void run(bool force = false);
  void truncate() noexcept;

 private:
  static int committed(void* self, sqlite3*, const char* database, int pages);
  sqlite3* index_;
  sqlite3* side_ = nullptr;
  int done_ = 0;
  std::atomic<int> pages_ = 0;
};

// Borrows Library's index connection. The Library must outlive this store and
// any rebuild session. SQL and SQLite-specific policy stay at the storage level.
class IndexStore {
 public:
  explicit IndexStore(sqlite3* db) noexcept : raw_(db), db_(Connection::borrow(db)) {}
  IndexStore(const IndexStore&) = delete;
  IndexStore& operator=(const IndexStore&) = delete;
  Result<void> replace(IndexRecord, bool preserve_suggestions = false);
  Result<void> remove(std::string_view asset_id);
  Result<IndexTransaction> begin_rebuild();
  Result<IndexTransaction> begin_sync();
  // Build, swap and reclaim are separate operations. A failed swap leaves both sets intact.
  Result<void> create_shadow();
  Result<void> publish_shadow(std::string_view rebuilt_at, const std::function<void()>& before_commit = {});
  Result<void> discard_shadow(bool published, std::chrono::nanoseconds* peak = nullptr,
                              std::recursive_mutex* gate = nullptr);
  Result<void> shadow_batch(std::span<const IndexRecord>, std::span<const std::string> remove = {});
  // One transaction around many batches. It writes each touched page once, but
  // blocks every other index writer until the caller commits.
  Result<Transaction> begin_shadow_build();
  Result<std::uint64_t> shadow_space() const;
  // Refresh versioned summaries from cached manifests on a writable connection.
  Result<void> refresh_formats(const std::function<Result<std::string>(std::string_view)>& project);
  Result<std::vector<IndexState>> sync_state(std::string_view asset_id = {}) const;
  Result<void> mark(const IndexMark&);
  Result<std::vector<IndexSummary>> list(bool include_trash = false) const;
  Result<std::int64_t> count() const;
  Result<TrashSummary> trash_summary() const;
  Result<bool> rebuild_required() const;
  Result<void> mark_rebuild_required();
  Result<std::optional<std::string>> get_meta(std::string_view key) const;
  Result<void> set_meta(std::string_view key, std::string_view value);

 private:
  sqlite3* raw_;
  Connection db_;
  friend class IndexTransaction;
};
}  // namespace am::db
