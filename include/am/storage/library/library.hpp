#pragma once
#include "am/storage/repository/repository.hpp"

struct sqlite3;
namespace am::library {
using Mode = repository::LibraryMode;
// Library access checks supplement the existing filesystem classification.
// The base capabilities are passed unchanged to AssetRepository.
struct StorageCapabilities : repository::StorageCapabilities {
  bool readable = true;
  bool writable = true;
};
struct Config {
  std::string library_id, name, created_at;
  int schema_version = 1;
};
enum class DatabaseKind { index, userdata, state };
enum class DatabaseState { ok, missing, incompatible, newer, unavailable };
enum class DatabaseCheckLevel { quick, full };
struct DatabaseCheck {
  DatabaseKind database = DatabaseKind::index;
  DatabaseCheckLevel level = DatabaseCheckLevel::quick;
  std::string status, detail, message_id;
};
struct DatabaseInfo {
  DatabaseState state = DatabaseState::missing;
  std::optional<int> user_version;
  std::string reason, detail, read_mode;
  std::optional<bool> rebuild_required;
};
struct OwnerInfo { bool locked = false; std::string detail; };
inline constexpr int userdata_schema_version = 2;
// A test migration extends the built-in chain. All steps share one transaction.
struct Migration {
  DatabaseKind database = DatabaseKind::userdata;
  int from = 1;
  std::function<Result<void>(sqlite3*)> apply;
};
class Library;
struct OpenOptions {
  std::chrono::milliseconds sqlite_busy_wait = db::default_busy_wait;
  Mode mode = Mode::read_write;
  std::string application_version;
  std::optional<StorageCapabilities> capabilities;
  std::vector<Migration> migrations;
  // Request-local test boundary. The final notification follows the durable commit.
  std::function<Result<void>(std::string_view)> userdata_migration_point;
  std::function<void(const repository::IndexedEvent&)> on_indexed;
  int max_attempts = 3; // hypothesis; job recovery policy, refined by measurements
  // Per-instance observer for deterministic check-count tests.
  std::function<void(DatabaseKind, DatabaseCheckLevel)> on_database_check;
  // Request-local fault injection after moving a member of the stale index file set.
  std::function<Result<void>(const std::filesystem::path&)> after_index_rename;
  // Runs under the owner lock, with read-only database connections, before any
  // writer connections or lock diagnostics. The borrowed Library is valid only
  // during the callback; assets() is not available at this stage.
  std::function<Result<void>(Library&)> before_write;
  // Hypothesis: one deferred checkpoint interval at the default page size.
  std::uint64_t wal_limit_bytes = 64ULL * 1024 * 1024;
};
struct InitOptions {
  std::string name;
  std::function<Result<void>()> before_config;
  // Optional complete TOML for restore. Validated before creating any files;
  // preserves LibraryID and unknown keys byte-for-byte. Default init is unchanged.
  std::optional<std::string> config_toml;
  // Marks the empty index as cleanly closed and current. Leave unset when assets
  // are written before the first Catalog::open, which must then synchronize.
  bool empty_library = false;
};
class Library {
 public:
  static Result<Config> init(const std::filesystem::path&, const InitOptions& = {});
  static Result<Config> parse_config(std::string_view);
  static Result<Library> open(const std::filesystem::path&, const OpenOptions& = {});
  Library(Library&&) noexcept;
  Library& operator=(Library&&) noexcept;
  ~Library();
  Library(const Library&) = delete;
  Library& operator=(const Library&) = delete;
  const Config& config() const noexcept;
  const std::filesystem::path& root() const noexcept;
  const StorageCapabilities& capabilities() const noexcept;
  Mode mode() const noexcept;
  const OwnerInfo& owner() const noexcept;
  const DatabaseInfo& database_info(DatabaseKind) const noexcept;
  // Borrowed connection; valid only for this Library's lifetime. SQLite itself
  // rejects writes on read-only connections. Do not close this handle.
  sqlite3* database(DatabaseKind) const noexcept;
  Result<DatabaseCheck> check_database(DatabaseKind, DatabaseCheckLevel);
  // Discard a damaged disposable index before constructing its consumers.
  Result<void> reset_index();
  Result<bool> index_requires_rebuild() const;
  repository::AssetRepository& assets() noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit Library(std::unique_ptr<Impl>);
};
}  // namespace am::library
