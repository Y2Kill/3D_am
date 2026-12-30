#include "am/storage/library/library.hpp"
#include "am/storage/library/backup.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/storage/db/index_algorithms.hpp"
#include "am/storage/db/index_store.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/domain/file_types.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "state_schema.hpp"
#include "index_schema.hpp"
#include "userdata_schema.hpp"
#include <sqlite3.h>
#include <toml++/toml.hpp>
#include <array>
#include <algorithm>
#include <climits>
#include <chrono>
#include <thread>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <charconv>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace am::commit {
// Internal storage maintenance shared with lifecycle commits.
void cleanup_asset_directories(const std::filesystem::path&, std::string_view asset_id) noexcept;
}
namespace am::library {
namespace {
namespace fs = std::filesystem;
using Path = fs::path;
constexpr int index_schema_version = 5;
std::string u8(const Path& p) { auto s = p.u8string(); return {s.begin(), s.end()}; }
std::string read(const Path& p) {
  std::ifstream in(paths::native(p), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
Error error(Errc c, std::string id, std::string detail = {}) {
  return Error::make(c, "Library operation failed", std::move(detail)).in("storage.library").id(std::move(id));
}
[[noreturn]] void fail(Errc c, const char* id, std::string detail = {}) { throw error(c, id, std::move(detail)); }
template<class T> T take(Result<T> r) { if (!r) throw r.error(); return std::move(r).value(); }
void take(Result<void> r) { if (!r) throw r.error(); }
template<class T, class F> Result<T> guard(F&& f) {
  try { return f(); }
  catch (const Error& e) { return e; }
  catch (const std::bad_alloc&) { return error(Errc::resource_exhausted, "am.library.out_of_memory"); }
  catch (const std::exception& e) { return error(Errc::io_error, "am.library.io_error", e.what()); }
  catch (...) { return error(Errc::internal, "am.library.internal"); }
}
std::string utc() {
  const auto now = std::chrono::system_clock::now();
  const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - seconds).count();
  const auto time = std::chrono::system_clock::to_time_t(seconds);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &time);
#else
  gmtime_r(&time, &tm);
#endif
  std::ostringstream out;
  out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S") << '.' << std::setw(3) << std::setfill('0') << ms << 'Z';
  return out.str();
}
std::string suffix() {
  auto text = utc();
  for (auto& c : text) if (c == ':') c = '-';
  return text + "-" + Uuid::v7().to_string();
}
bool valid_time(const std::string& s) {
  if (!std::regex_match(s, std::regex(R"(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z)"))) return false;
  using namespace std::chrono;
  const year_month_day date{year{std::stoi(s.substr(0, 4))}, month{static_cast<unsigned>(std::stoi(s.substr(5, 2)))},
                            day{static_cast<unsigned>(std::stoi(s.substr(8, 2)))}};
  return date.ok() && std::stoi(s.substr(11, 2)) < 24 && std::stoi(s.substr(14, 2)) < 60 && std::stoi(s.substr(17, 2)) < 60;
}
Config parse_config_text(std::string_view text) {
  toml::table table;
  try { table = toml::parse(text); }
  catch (const toml::parse_error& e) { fail(Errc::corrupt_data, "am.library.config_invalid", std::string(e.description())); }
  auto string = [&](const char* key) {
    auto v = table[key].value<std::string>();
    if (!v) fail(Errc::corrupt_data, "am.library.config_invalid", key);
    return *v;
  };
  if (string("format") != "am-library") fail(Errc::corrupt_data, "am.library.config_invalid", "format");
  auto version = table["schema_version"].value<std::int64_t>();
  if (!table["schema_version"].is_integer() || !version || *version < 1) fail(Errc::corrupt_data, "am.library.config_invalid", "schema_version");
  if (*version > 1) fail(Errc::unsupported, "am.library.config_newer", "schema_version=" + std::to_string(*version));
  Config c;
  c.library_id = string("library_id"); c.name = string("name"); c.created_at = string("created_at");
  const auto id = Uuid::parse_canonical(c.library_id);
  if (!id || id->version() != 7 || (id->bytes()[8] & 0xc0) != 0x80)
    fail(Errc::corrupt_data, "am.library.config_invalid", "library_id");
  if (!valid_time(c.created_at)) fail(Errc::corrupt_data, "am.library.config_invalid", "created_at");
  return c;
}
Config load_config(const Path& root) {
  const auto path = root / "am-library.toml";
  if (!fs::exists(paths::native(path))) fail(Errc::not_found, "am.library.not_found", u8(path));
  return parse_config_text(read(path));
}
bool directory_access(const Path& p, bool write) {
#ifdef _WIN32
  const auto access = write ? (FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY) : FILE_LIST_DIRECTORY;
  HANDLE handle = CreateFileW(paths::native(p).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  CloseHandle(handle); return true;
#else
  return ::access(p.c_str(), (write ? W_OK : R_OK) | X_OK) == 0;
#endif
}
StorageCapabilities detect_capabilities(const Path& root, const OpenOptions& options) {
  if (options.capabilities) return *options.capabilities;
  StorageCapabilities c;
  static_cast<repository::StorageCapabilities&>(c) = take(repository::detect_storage_capabilities(root));
  c.readable = directory_access(root / ".am", false);
  c.writable = directory_access(root / ".am", true);
  return c;
}
class OwnerLock {
 public:
#ifdef _WIN32
  HANDLE handle = INVALID_HANDLE_VALUE;
  OVERLAPPED overlap{};
  OwnerLock() { overlap.OffsetHigh = 0x40000000; }
  ~OwnerLock() {
    if (handle != INVALID_HANDLE_VALUE) { if (held) UnlockFileEx(handle, 0, 1, 0, &overlap); CloseHandle(handle); }
  }
#else
  int handle = -1;
  ~OwnerLock() { if (handle >= 0) { if (held) flock(handle, LOCK_UN); ::close(handle); } }
#endif
  bool held = false;
  bool open(const Path& p, bool writer) {
#ifdef _WIN32
    handle = CreateFileW(paths::native(p).c_str(), writer ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, writer ? OPEN_ALWAYS : OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    return handle != INVALID_HANDLE_VALUE;
#else
    handle = ::open(p.c_str(), writer ? O_RDWR | O_CREAT | O_CLOEXEC : O_RDONLY | O_CLOEXEC, 0600);
    return handle >= 0;
#endif
  }
  bool acquire() {
    // A reader checks for an owner by holding a shared lock for a moment. Wait
    // it out instead of reporting a busy library.
    constexpr int attempts = 20;                 // Hypothesis: about 100 ms in all.
    constexpr std::chrono::milliseconds pause{5};
    for (int i = 0; !lock(true); ++i) {
      if (i == attempts) return false;
      std::this_thread::sleep_for(pause);
    }
    return true;
  }
  // Readers share the probe, so they never mistake each other for a writer.
  bool probe() { return lock(false); }
  bool lock(bool exclusive) {
#ifdef _WIN32
    held = LockFileEx(handle, (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0) | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlap) != 0;
#else
    held = flock(handle, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0;
#endif
    return held;
  }
  void write(const std::string& text) {
#ifdef _WIN32
    LARGE_INTEGER zero{};
    DWORD written = 0;
    if (!SetFilePointerEx(handle, zero, nullptr, FILE_BEGIN) || !SetEndOfFile(handle) ||
        !WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) || written != text.size() ||
        !FlushFileBuffers(handle)) fail(Errc::io_error, "am.library.io_error", "library.lock diagnostic write");
#else
    if (ftruncate(handle, 0) != 0 || lseek(handle, 0, SEEK_SET) < 0)
      fail(Errc::io_error, "am.library.io_error", "library.lock diagnostic truncate");
    std::size_t offset = 0;
    while (offset < text.size()) {
      const auto n = ::write(handle, text.data() + offset, text.size() - offset);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) fail(Errc::io_error, "am.library.io_error", "library.lock diagnostic write");
      offset += static_cast<std::size_t>(n);
    }
    if (fsync(handle) != 0) fail(Errc::io_error, "am.library.io_error", "library.lock diagnostic flush");
#endif
  }
};
std::string diagnostic(const std::string& version) {
  std::array<char, 256> host{};
#ifdef _WIN32
  std::array<wchar_t, MAX_COMPUTERNAME_LENGTH + 1> name{};
  DWORD length = static_cast<DWORD>(name.size());
  if (GetComputerNameW(name.data(), &length))
    WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(length), host.data(), static_cast<int>(host.size()) - 1, nullptr, nullptr);
  const auto pid = GetCurrentProcessId();
#else
  (void)gethostname(host.data(), host.size() - 1);
  const auto pid = getpid();
#endif
  return repository::Json{{"pid", pid}, {"host", host.data()}, {"application_version", version}, {"acquired_at", utc()}}.dump() + '\n';
}
struct Close { void operator()(sqlite3* p) const noexcept { if (p) sqlite3_close_v2(p); } };
using Connection = std::unique_ptr<sqlite3, Close>;
struct Database { Connection handle; DatabaseInfo info; };
const char* name(DatabaseKind k) {
  switch (k) { case DatabaseKind::index: return "index"; case DatabaseKind::userdata: return "userdata"; default: return "state"; }
}
const char* schema(DatabaseKind k) {
  switch (k) { case DatabaseKind::index: return index_schema_sql; case DatabaseKind::userdata: return userdata_schema_sql; default: return state_schema_sql; }
}
[[noreturn]] void database_failure(sqlite3* db, int rc) {
  if (auto space = am::db::insufficient_space_error(db, rc)) throw *space;
  const auto primary = rc & 0xff;
  const auto kind = primary == SQLITE_CORRUPT || primary == SQLITE_NOTADB ? Errc::corrupt_data :
                    primary == SQLITE_BUSY || primary == SQLITE_LOCKED ? Errc::locked :
                    primary == SQLITE_READONLY ? Errc::read_only : Errc::io_error;
  fail(kind,"am.library.db_error",db ? sqlite3_errmsg(db) : "SQLite connection unavailable");
}
void exec(sqlite3* db, const std::string& sql) {
  const auto rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
  if (rc != SQLITE_OK) database_failure(db,rc);
}
std::string scalar(sqlite3* db, const std::string& sql) {
  sqlite3_stmt* raw = nullptr;
  const auto prepared = sqlite3_prepare_v2(db, sql.c_str(), -1, &raw, nullptr);
  if (prepared != SQLITE_OK) database_failure(db,prepared);
  std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, sqlite3_finalize);
  const auto rc = sqlite3_step(raw);
  if (rc == SQLITE_DONE) return {};
  if (rc != SQLITE_ROW) database_failure(db,rc);
  const auto* text = sqlite3_column_text(raw, 0);
  return text ? reinterpret_cast<const char*>(text) : "";
}
Connection connect(const Path& path, int flags, bool immutable = false,
                   std::chrono::milliseconds wait = db::default_busy_wait) {
  auto filename = u8(paths::native(path));
  if (immutable) {
    // Percent-encode UTF-8 bytes so path characters cannot become URI options.
    filename = "file:";
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char c : u8(path.generic_u8string())) {
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == ':') filename += static_cast<char>(c);
      else { filename += '%'; filename += hex[c >> 4]; filename += hex[c & 15]; }
    }
    filename += "?mode=ro&immutable=1";
    flags |= SQLITE_OPEN_URI;
  }
  sqlite3* raw = nullptr;
  const auto rc = sqlite3_open_v2(filename.c_str(), &raw, flags | SQLITE_OPEN_FULLMUTEX, nullptr);
  Connection connection(raw);
  if (rc != SQLITE_OK) database_failure(raw,rc);
  if (!immutable) take(db::install_busy_handler(raw, wait));
  return connection;
}
std::string quote(const std::string& value) {
  std::string out = "'";
  for (auto c : value) { out += c; if (c == '\'') out += c; }
  return out + "'";
}
using Columns = std::set<std::pair<std::string,std::string>>;
Columns columns(sqlite3* db) {
  auto c = db::Connection::borrow(db);
  auto q = take(c.prepare("SELECT t.name,c.name FROM pragma_table_list AS t "
                          "JOIN pragma_table_xinfo(t.name) AS c WHERE t.schema='main' "
                          "AND t.type IN ('table','virtual') AND t.name NOT LIKE 'sqlite_%'"));
  Columns result;
  while (take(q.step()) == db::Step::row) result.emplace(take(q.text(0)),take(q.text(1)));
  return result;
}
Columns reference_columns(DatabaseKind kind) {
  sqlite3* raw = nullptr;
  const int rc = sqlite3_open(":memory:", &raw);
  Connection reference(raw);
  if (rc != SQLITE_OK) database_failure(raw,rc);
  exec(raw,schema(kind));
  return columns(raw);
}
bool schema_present(sqlite3* db, DatabaseKind kind, std::string* missing_journal_column = nullptr) {
  static const std::array references{reference_columns(DatabaseKind::index),reference_columns(DatabaseKind::userdata),
                                     reference_columns(DatabaseKind::state)};
  const auto& required = references[static_cast<std::size_t>(kind)];
  const auto present = columns(db);
  const int version = std::stoi(scalar(db,"PRAGMA user_version"));
  for (const auto& column : required) {
    if (kind == DatabaseKind::userdata && version == 1 && column.first == "attention_marks") continue;
    if (kind == DatabaseKind::state && ((version == 1 && column.first == "backup_schedule") ||
        (version < 3 && column.first == "pending_ops" && column.second == "base_file_sha256"))) continue;
    if (!present.contains(column)) {
      if (missing_journal_column && column.first == "pending_ops") {
        const auto first = present.lower_bound({column.first,{}});
        if (first != present.end() && first->first == column.first) *missing_journal_column = column.second;
      }
      return false;
    }
  }
  return true;
}
bool index_metadata_valid(sqlite3* db) {
  const auto instance = Uuid::parse_canonical(scalar(db,"SELECT value FROM meta WHERE key='index_instance'"));
  const auto text = scalar(db,"SELECT value FROM meta WHERE key='index_generation'");
  std::int64_t generation = 0;
  const auto parsed = std::from_chars(text.data(),text.data()+text.size(),generation);
  return instance && instance->version() == 7 && parsed.ec == std::errc{} &&
         parsed.ptr == text.data()+text.size() && generation >= 0 &&
         scalar(db,"SELECT count(*) FROM meta WHERE key='rebuild_required' AND value NOT IN ('0','1')") == "0" &&
         scalar(db,"SELECT value FROM meta WHERE key='minhash_algo'") == am::db::minhash_algorithm &&
         scalar(db,"SELECT value FROM meta WHERE key='name_key_algo'") == am::db::name_key_algorithm;
}
void create_schema(sqlite3* db, DatabaseKind kind, bool needs_rebuild) {
  const std::string ddl = schema(kind);
  const auto version = ddl.find("PRAGMA user_version");
  if (version == std::string::npos) fail(Errc::internal,"am.library.db_error","Schema lacks a version");
  exec(db,ddl.substr(0,version));
  exec(db,"BEGIN IMMEDIATE");
  try {
    exec(db,ddl.substr(version));
    if (kind == DatabaseKind::index)
      exec(db,"INSERT INTO meta(key,value) VALUES('index_instance','" + Uuid::v7().to_string() +
              "'),('index_generation','0'),('rebuild_required','" + (needs_rebuild ? "1" : "0") + "')");
    exec(db,"COMMIT");
  } catch (...) { sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr); throw; }
}
std::string foreign_key_failure(sqlite3* raw) {
  auto c = db::Connection::borrow(raw);
  auto q = take(c.prepare("PRAGMA foreign_key_check"));
  if (take(q.step()) == db::Step::done) return {};
  return "Foreign key violation in " + take(q.text(0)) + ", rowid=" +
         (q.is_null(1) ? std::string("NULL") : std::to_string(q.integer(1))) +
         ", parent=" + take(q.text(2)) + ", constraint=" + std::to_string(q.integer(3));
}
int supported(DatabaseKind kind, const OpenOptions& options) {
  int target = kind == DatabaseKind::userdata ? userdata_schema_version : kind == DatabaseKind::state ? db::state_schema_version : index_schema_version;
  std::map<int, const Migration*> chain;
  for (const auto& step : options.migrations) if (step.database == kind) {
    if (kind == DatabaseKind::index || (kind == DatabaseKind::userdata && step.from < userdata_schema_version) || step.from < 1 || step.from == INT_MAX || !step.apply || !chain.emplace(step.from, &step).second)
      fail(Errc::invalid_argument, "am.library.migration_invalid", name(kind));
    target = std::max(target, step.from + 1);
  }
  for (int v = 1; kind != DatabaseKind::index && v < target; ++v) if (!chain.contains(v) &&
      !(kind == DatabaseKind::userdata && v == 1) && !(kind == DatabaseKind::state && (v == 1 || v == 2)))
    fail(Errc::invalid_argument, "am.library.migration_invalid", name(kind));
  return target;
}
void migrate(sqlite3* db, DatabaseKind kind, int version, int target, const Path* root, const OpenOptions& options) {
  const auto point = [&](std::string_view stage) {
    if (kind == DatabaseKind::userdata && options.userdata_migration_point)
      take(options.userdata_migration_point(stage));
  };
  // A private restore input has an untouched original in the backup.
  if (root) {
    point("before_backup");
    fs::create_directories(paths::native(*root / ".am/backup"));
    const auto backup = *root / ".am/backup" / (std::string(name(kind)) + "-v" + std::to_string(version) + "-" + suffix() + ".sqlite");
    exec(db, "VACUUM INTO " + quote(u8(paths::native(backup))));
    point("after_backup");
  }
  exec(db, "BEGIN IMMEDIATE");
  try {
    point("after_begin");
    for (int v = version; v < target; ++v) {
      const Migration* step = nullptr;
      for (const auto& s : options.migrations) if (s.database == kind && s.from == v) step = &s;
      if (kind == DatabaseKind::userdata && v == 1) {
        // Frozen v1 -> v2 step, independent of later versions of userdata.sql.
        exec(db, R"sql(CREATE TABLE attention_marks (
  asset_id   TEXT PRIMARY KEY NOT NULL,
  note       TEXT,
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
))sql");
        point("after_table");
      } else if (kind == DatabaseKind::state && v == 1) {
        // A migration is immutable: later additions to the fresh schema must not enter this step.
        constexpr const char* schedule_v2 = R"sql(CREATE TABLE backup_schedule (
  singleton INTEGER PRIMARY KEY CHECK(singleton = 1),
  target_path TEXT NOT NULL,
  interval_seconds INTEGER NOT NULL CHECK(interval_seconds >= 3600),
  include_trash INTEGER NOT NULL CHECK(include_trash IN (0,1)),
  verify_source INTEGER NOT NULL CHECK(verify_source IN (0,1)),
  last_run INTEGER,
  last_success INTEGER,
  last_failure INTEGER,
  last_error TEXT,
  last_job_id TEXT,
  last_finished_attempt INTEGER
))sql";
        exec(db, schedule_v2);
      } else if (kind == DatabaseKind::state && v == 2) {
        exec(db, "ALTER TABLE pending_ops ADD COLUMN base_file_sha256 TEXT");
      } else {
        if (!step) fail(Errc::unsupported, "am.library.db_version", name(kind));
        take(step->apply(db));
      }
      exec(db, "PRAGMA user_version=" + std::to_string(v + 1));
      point("after_version");
      if (scalar(db, "PRAGMA integrity_check") != "ok" || std::stoi(scalar(db, "PRAGMA user_version")) != v + 1 ||
          !schema_present(db,kind))
        fail(Errc::corrupt_data, "am.library.migration_failed", name(kind));
    }
    point("after_integrity");
    const auto violation = foreign_key_failure(db);
    if (!violation.empty()) fail(Errc::corrupt_data,"am.library.migration_failed",violation);
    point("before_commit");
    exec(db, "COMMIT");
  } catch (...) { (void)sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr); throw; }
  point("after_commit");
}
void stale(const Path& path, const OpenOptions& options) {
  const auto target = Path(path.native() + Path(".stale-" + suffix()).native());
  std::vector<std::pair<Path,Path>> moves;
  for (const auto* extension : {"","-wal","-shm"}) {
    const auto ext = Path(extension).native();
    auto source = paths::native(Path(path.native()+ext));
    if (fs::exists(source)) moves.emplace_back(std::move(source),paths::native(Path(target.native()+ext)));
  }
  std::size_t moved = 0;
  try {
    for (const auto& [source,destination] : moves) {
      std::error_code ec;
      fs::rename(source,destination,ec);
      if (ec) {
#ifdef _WIN32
        if (ec.value() == ERROR_SHARING_VIOLATION || ec.value() == ERROR_LOCK_VIOLATION || ec.value() == ERROR_ACCESS_DENIED)
          throw error(Errc::locked,"am.library.locked",ec.message()).allow(ErrorAction::open_read_only);
#endif
        throw fs::filesystem_error("Cannot preserve stale index",source,destination,ec);
      }
      ++moved;
      if (options.after_index_rename) {
        auto hook = options.after_index_rename(source);
        if (!hook && hook.error().code == Errc::locked)
          throw error(Errc::locked,"am.library.locked").caused_by(hook.error()).allow(ErrorAction::open_read_only);
        take(std::move(hook));
      }
    }
  } catch (...) {
    // Restore sidecars before making the old main file visible again.
    while (moved) {
      const auto& [source,destination] = moves[--moved];
      fs::rename(destination,source);
    }
    throw;
  }
}
void trim_wal_if_needed(sqlite3* db, const Path& path, std::uint64_t limit) {
  std::error_code ec;
  const auto bytes = fs::file_size(paths::native(Path(path.native() + Path("-wal").native())), ec);
  if ((!ec && bytes > limit) || db::wal_truncation_pending(db)) db::try_truncate_wal(db);
}
Database open_database(const Path& root, DatabaseKind kind, const OpenOptions& options, const StorageCapabilities& caps,
                       Connection previous = {}) {
  Database out;
  const auto path = root / ".am" / (std::string(name(kind)) + ".sqlite");
  const bool exists = fs::exists(paths::native(path));
  const bool rw = options.mode == Mode::read_write;
  if (kind == DatabaseKind::index) out.info.rebuild_required = true;
  if (!exists && !rw) return out;
  if (!exists) previous.reset();
  if (!exists && kind == DatabaseKind::index &&
      (fs::exists(paths::native(root/".am/index.sqlite-wal")) || fs::exists(paths::native(root/".am/index.sqlite-shm")))) {
    stale(path,options);
    out.info.reason = "recreated";
  }
  const int target = supported(kind, options);
  bool immutable = !rw && !caps.writable;
  if (immutable) {
    const auto wal = Path(path.native() + Path("-wal").native());
    if (fs::exists(paths::native(wal)) && fs::file_size(paths::native(wal)) != 0) {
      out.info.state = DatabaseState::unavailable; out.info.reason = "wal_pending"; return out;
    }
  }
  try {
    // Inspect the index read-only before deciding whether it is disposable.
    out.handle = connect(path, rw && (kind != DatabaseKind::index || !exists) ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY, immutable, options.sqlite_busy_wait);
  } catch (const Error& e) {
    if (rw && (kind != DatabaseKind::index || e.code == Errc::locked)) throw;
    out.info.state = DatabaseState::unavailable; out.info.reason = "open_failed"; out.info.detail = e.ctx.detail;
  }
  bool compatible = false;
  if (out.handle) {
    try {
      const int version = std::stoi(scalar(out.handle.get(), "PRAGMA user_version"));
      out.info.user_version = version;
      // Read the schema B-tree only; data pages are checked explicitly by verify/recovery.
      const bool intact = version == 0 || (version > target && kind != DatabaseKind::index) ||
                          (version <= target && schema_present(out.handle.get(), kind));
      compatible = intact && (version == target ||
          (!rw && kind == DatabaseKind::userdata && version >= 1 && version <= userdata_schema_version));
      if (compatible && kind == DatabaseKind::index)
        compatible = index_metadata_valid(out.handle.get());

      if (compatible && kind == DatabaseKind::index && rw &&
          scalar(out.handle.get(), "SELECT value FROM meta WHERE key='database_check_failed'") == "1") compatible = false;
      if (rw && kind != DatabaseKind::index) {
        if (!intact) fail(Errc::corrupt_data, "am.library.db_error", std::string(name(kind)) + ": required schema missing");
        if (version == 0 && scalar(out.handle.get(), "SELECT count(*) FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'") == "0") {
          create_schema(out.handle.get(),kind,false); compatible = true;
          const int initial = std::stoi(scalar(out.handle.get(), "PRAGMA user_version"));
          if (target > initial) migrate(out.handle.get(), kind, initial, target, &root, options);
        } else if (version >= 1 && version < target) {
          migrate(out.handle.get(), kind, version, target, &root, options); compatible = true;
        } else if (version != target) {
          if (version < 1) fail(Errc::corrupt_data, "am.library.db_unversioned", name(kind));
          auto e = error(Errc::unsupported, "am.library.db_version", std::string(name(kind)) + ": found=" + std::to_string(version) + ", supported=" + std::to_string(target));
          if (version > target) e.actions.push_back(ErrorAction::open_read_only);
          throw e;
        }
      }
      out.info.state = compatible ? DatabaseState::ok : intact && version > target && kind != DatabaseKind::index ? DatabaseState::newer : DatabaseState::incompatible;
      if (kind == DatabaseKind::index && version > target) out.info.reason = "newer";
    } catch (const Error& e) {
      if (rw && (kind != DatabaseKind::index || e.code == Errc::locked)) throw;
      compatible = false;
      const auto code = sqlite3_errcode(out.handle.get());
      const bool damaged = code == SQLITE_CORRUPT || code == SQLITE_NOTADB || code == SQLITE_ERROR;
      out.info.state = damaged ? DatabaseState::incompatible : DatabaseState::unavailable;
      if (!damaged) out.info.reason = "open_failed";
      out.info.detail = e.ctx.detail;
    }
  }
  if (rw && kind == DatabaseKind::index) {
    if (out.info.state == DatabaseState::unavailable)
      fail(Errc::io_error, "am.library.db_error", out.info.detail);
    // The last close would make SQLite reconstruct the WAL index again.
    // Keep the inspecting connection until the writer has joined, except
    // when all handles must close before preserving an incompatible file.
    previous = std::move(out.handle);
    if (!compatible) {
      previous.reset();
      if (exists) { stale(path,options); out.info.reason = "recreated"; }
      out.handle = connect(path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, false, options.sqlite_busy_wait);
      create_schema(out.handle.get(),kind,true);
    } else out.handle = connect(path, SQLITE_OPEN_READWRITE, false, options.sqlite_busy_wait);
    out.info.state = DatabaseState::ok;
  }
  if (rw && out.handle) {
    if (kind == DatabaseKind::state) {
      if (sqlite3_db_readonly(out.handle.get(),"main") != 0)
        fail(Errc::read_only,"am.library.db_error","state: database is read-only");
      // Wait for another SQLite writer before any recovery side effects.
      exec(out.handle.get(),"BEGIN IMMEDIATE; ROLLBACK");
    }
    exec(out.handle.get(), "PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;");
    exec(out.handle.get(), kind == DatabaseKind::index ? "PRAGMA synchronous=NORMAL" : "PRAGMA synchronous=FULL");
    previous.reset();
    // Only after the authoritative preflight and the normal durability setup.
    // Limit retained space on reuse too, when an earlier reader prevented TRUNCATE.
    exec(out.handle.get(), "PRAGMA journal_size_limit=" + std::to_string(options.wal_limit_bytes));
    trim_wal_if_needed(out.handle.get(), path, options.wal_limit_bytes);
    if (kind == DatabaseKind::index && compatible &&
        scalar(out.handle.get(), "SELECT 1 FROM sqlite_schema WHERE name IN ('build_meta','old_meta') LIMIT 1") == "1") {
      // Reclamation drops meta last so the marker survives a second interruption.
      db::IndexStore store(out.handle.get());
      auto cleanup = store.discard_shadow(false);
      if (cleanup) cleanup = store.discard_shadow(true);
      db::try_truncate_wal(out.handle.get());
      take(std::move(cleanup));
    }
    out.info.user_version = std::stoi(scalar(out.handle.get(), "PRAGMA user_version"));
    if (kind == DatabaseKind::state && !exists) out.info.reason = "recreated";
  }
  if (out.handle) {
    exec(out.handle.get(), "PRAGMA foreign_keys=ON");
    if (kind == DatabaseKind::userdata) take(db::Connection::borrow(out.handle.get()).register_unicode_fold());
    out.info.read_mode = immutable ? "immutable" : "wal";
    if (kind == DatabaseKind::index && out.info.state == DatabaseState::ok)
      out.info.rebuild_required = scalar(out.handle.get(), "SELECT value FROM meta WHERE key='rebuild_required'") != "0";
  }
  return out;
}
}  // namespace

struct Library::Impl {
  std::chrono::milliseconds sqlite_busy_wait = db::default_busy_wait;
  std::uint64_t wal_limit_bytes = 0;
  ~Impl() {
    if (mode != Mode::read_write || !assets) return;
    // An idle reader can keep the WAL file alive past the last writer.
    try {
      for (const auto kind : {DatabaseKind::userdata, DatabaseKind::state, DatabaseKind::index})
        if (auto* db = databases[static_cast<std::size_t>(kind)].handle.get())
          trim_wal_if_needed(db, root / ".am" / (std::string(name(kind)) + ".sqlite"), wal_limit_bytes);
    } catch (...) {}  // A later writable open retries maintenance.
  }
  // Destruction order keeps the owner lock until all connections are closed.
  std::shared_ptr<OwnerLock> lock;
  Config config;
  Path root;
  StorageCapabilities caps;
  Mode mode = Mode::read_only;
  OwnerInfo owner;
  std::array<Database, 3> databases;
  std::optional<repository::AssetRepository> assets;
  std::function<void(DatabaseKind, DatabaseCheckLevel)> on_database_check;
};
Library::Library(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
Library::Library(Library&&) noexcept = default;
Library& Library::operator=(Library&&) noexcept = default;
Library::~Library() = default;
const Config& Library::config() const noexcept { return impl_->config; }
const std::filesystem::path& Library::root() const noexcept { return impl_->root; }
const StorageCapabilities& Library::capabilities() const noexcept { return impl_->caps; }
Mode Library::mode() const noexcept { return impl_->mode; }
const OwnerInfo& Library::owner() const noexcept { return impl_->owner; }
const DatabaseInfo& Library::database_info(DatabaseKind k) const noexcept { return impl_->databases[static_cast<std::size_t>(k)].info; }
sqlite3* Library::database(DatabaseKind k) const noexcept { return impl_->databases[static_cast<std::size_t>(k)].handle.get(); }
repository::AssetRepository& Library::assets() noexcept { return *impl_->assets; }
Result<DatabaseCheck> Library::check_database(DatabaseKind kind, DatabaseCheckLevel level) {
  return guard<DatabaseCheck>([&]() -> Result<DatabaseCheck> {
    DatabaseCheck out; out.database = kind; out.level = level;
    auto* db = database(kind);
    if (!db) {
      out.status = "unavailable"; out.detail = database_info(kind).detail;
      out.message_id = "am.library.db_error"; return out;
    }
    if (impl_->on_database_check) impl_->on_database_check(kind, level);
    sqlite3_stmt* raw = nullptr;
    const char* sql = level == DatabaseCheckLevel::full ? "PRAGMA integrity_check" : "PRAGMA quick_check";
    int rc = sqlite3_prepare_v2(db, sql, -1, &raw, nullptr);
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(raw, sqlite3_finalize);
    bool ok = true, saw_row = false;
    if (rc == SQLITE_OK) {
      while ((rc = sqlite3_step(raw)) == SQLITE_ROW) {
        saw_row = true;
        const auto* text = sqlite3_column_text(raw, 0);
        const std::string finding = text ? reinterpret_cast<const char*>(text) : "";
        if (finding != "ok") { ok = false; if (!out.detail.empty()) out.detail += "\n"; out.detail += finding; }
      }
    }
    if ((rc & 0xff) == SQLITE_BUSY || (rc & 0xff) == SQLITE_LOCKED) database_failure(db,rc);
    if (rc != SQLITE_DONE) { ok = false; out.detail = sqlite3_errmsg(db); }
    if (ok && saw_row && level == DatabaseCheckLevel::full && kind != DatabaseKind::index) {
      out.detail = foreign_key_failure(db);
      ok = out.detail.empty();
    }
    out.status = ok && saw_row ? "ok" : "corrupt";
    if (out.status != "ok") {
      out.message_id = "am.library.db_error";
      if (kind == DatabaseKind::index && mode() == Mode::read_write) {
        // Preserve the finding even if damage prevents persisting the disposable-index flag.
        impl_->databases[static_cast<std::size_t>(kind)].info.rebuild_required = true;
        (void)sqlite3_exec(db, "INSERT INTO meta(key,value) VALUES('rebuild_required','1') "
                             "ON CONFLICT(key) DO UPDATE SET value='1'; "
                             "INSERT INTO meta(key,value) VALUES('database_check_failed','1') "
                             "ON CONFLICT(key) DO UPDATE SET value='1'", nullptr, nullptr, nullptr);
      }
    }
    return out;
  });
}
Result<bool> Library::index_requires_rebuild() const {
  return guard<bool>([&] {
    auto* db = database(DatabaseKind::index);
    if (!db || scalar(db,"PRAGMA user_version") != std::to_string(index_schema_version) || !schema_present(db,DatabaseKind::index) ||
        !index_metadata_valid(db)) return true;
    return scalar(db,"SELECT value FROM meta WHERE key='rebuild_required'") != "0" ||
           scalar(db,"SELECT value FROM meta WHERE key='database_check_failed'") == "1" ||
           (mode() == Mode::read_only && !owner().locked &&
            scalar(db,"SELECT value FROM meta WHERE key='writer_session'") == "open");
  });
}
Result<void> Library::reset_index() {
  return guard<void>([&]() -> Result<void> {
    if (mode() != Mode::read_write) return error(Errc::read_only, "am.library.storage_read_only");
    auto& index = impl_->databases[static_cast<std::size_t>(DatabaseKind::index)];
    index.handle.reset();
    OpenOptions options; options.mode = Mode::read_write; options.sqlite_busy_wait = impl_->sqlite_busy_wait;
    options.wal_limit_bytes = impl_->wal_limit_bytes;
    stale(impl_->root / ".am/index.sqlite",options);
    index = open_database(impl_->root, DatabaseKind::index, options, impl_->caps);
    index.info.reason = "recreated";
    return {};
  });
}
Result<Config> Library::init(const Path& path, const InitOptions& options) {
  return guard<Config>([&] {
    std::optional<Config> restored_config;
    if (options.config_toml) restored_config = parse_config_text(*options.config_toml);
    const auto root = fs::absolute(path).lexically_normal();
    if (fs::exists(paths::native(root))) {
      if (!fs::is_directory(paths::native(root)) || !fs::is_empty(paths::native(root))) fail(Errc::conflict, "am.library.not_empty", u8(root));
    } else {
      if (!fs::is_directory(paths::native(root.parent_path()))) fail(Errc::not_found, "am.library.parent_missing", u8(root.parent_path()));
      fs::create_directory(paths::native(root));
    }
    for (const auto* dir : {"assets", "trash", ".am/cache", ".am/sessions", ".am/.am-tmp", ".am/locks"})
      fs::create_directories(paths::native(root / dir));
    for (const auto kind : {DatabaseKind::index, DatabaseKind::userdata, DatabaseKind::state}) {
      auto db = connect(root / ".am" / (std::string(name(kind)) + ".sqlite"), SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
      create_schema(db.get(),kind,false);
      if (kind == DatabaseKind::index) {
        exec(db.get(),"PRAGMA synchronous=NORMAL");
        if (options.empty_library) {
          exec(db.get(),"INSERT OR REPLACE INTO meta VALUES('writer_session','closed'),('file_types_version','" +
                             std::to_string(file_types::version) + "')");
        }
      }
    }
    Config c;
    if (restored_config) c = *restored_config;
    else { c.library_id = Uuid::v7().to_string(); c.name = options.name; c.created_at = utc(); }
    if (options.before_config) take(options.before_config());
    const auto temporary = root / ".am/.am-tmp" / (Uuid::v7().to_string() + ".toml");
    {
      std::ostringstream text;
      text << toml::table{{"format", "am-library"}, {"schema_version", 1}, {"library_id", c.library_id}, {"name", c.name}, {"created_at", c.created_at}};
      const auto data = options.config_toml ? *options.config_toml : text.str();
      auto file = take(asset_zip::file_sink(temporary));
      auto written = file->write_at(0,std::as_bytes(std::span(data)));
      if (written) written = file->flush();
      if (written) written = file->close();
      if (!written) {
        const auto cause = written.error();
        (void)file->discard();
        auto failure = error(cause.code,cause.code == Errc::insufficient_space ? "am.library.insufficient_space" : "am.library.io_error",u8(temporary));
        failure.actions = cause.actions;
        throw std::move(failure).caused_by(cause);
      }
    }
    fs::rename(paths::native(temporary), paths::native(root / "am-library.toml"));
    return c;
  });
}
Result<Config> Library::parse_config(std::string_view text) {
  return guard<Config>([&] { return parse_config_text(text); });
}
Result<UserdataInfo> inspect_userdata(sqlite3* db, std::optional<int> expected_version) {
  return guard<UserdataInfo>([&] {
    if (!db) fail(Errc::invalid_argument, "am.backup.database_invalid");
    if (scalar(db, "PRAGMA integrity_check") != "ok" || !schema_present(db, DatabaseKind::userdata))
      fail(Errc::corrupt_data, "am.backup.database_invalid");
    UserdataInfo result;
    result.schema_version = std::stoi(scalar(db, "PRAGMA user_version"));
    if (result.schema_version < 1 || (expected_version && result.schema_version != *expected_version))
      fail(Errc::corrupt_data, "am.backup.database_invalid", "user_version");
    if (result.schema_version > userdata_schema_version)
      fail(Errc::unsupported, "am.backup.schema_mismatch", "userdata");
    result.page_count = std::stoull(scalar(db, "PRAGMA page_count"));
    result.page_size = std::stoull(scalar(db, "PRAGMA page_size"));
    return result;
  });
}
Result<UserdataInfo> inspect_userdata(const Path& path, std::optional<int> expected_version) {
  return guard<UserdataInfo>([&] {
    auto db = connect(path, SQLITE_OPEN_READONLY, true);
    return take(inspect_userdata(db.get(), expected_version));
  });
}
Result<void> upgrade_staged_userdata(const Path& path) {
  return guard<void>([&]() -> Result<void> {
    auto db = connect(path, SQLITE_OPEN_READWRITE);
    // merge_userdata opens the main file immutable, ignoring WAL sidecars.
    if (scalar(db.get(), "PRAGMA journal_mode=DELETE") != "delete")
      fail(Errc::io_error, "am.backup.database_error");
    exec(db.get(), "PRAGMA foreign_keys=ON");
    migrate(db.get(), DatabaseKind::userdata, 1, userdata_schema_version, nullptr, {});
    return {};
  });
}
Result<Library> Library::open(const Path& path, const OpenOptions& options) {
  return guard<Library>([&] {
    if (options.sqlite_busy_wait.count() <= 0)
      fail(Errc::invalid_argument, "am.db.busy_wait_invalid", "SQLite busy wait must be positive");
    try {
      const auto root = fs::weakly_canonical(fs::absolute(path));
      auto p = std::make_unique<Impl>(); p->config = load_config(root); p->mode = options.mode;
      p->sqlite_busy_wait = options.sqlite_busy_wait;
      p->wal_limit_bytes = options.wal_limit_bytes;
      p->caps = detect_capabilities(root, options);
      const auto lock_path = root / ".am/library.lock";
      if (options.mode == Mode::read_write) {
        if (p->caps.mode == repository::StorageMode::read_only_default)
          throw error(Errc::read_only, "am.library.storage_read_only", p->caps.filesystem).allow(ErrorAction::open_read_only);
        if (!p->caps.writable) throw error(Errc::read_only, "am.library.not_writable").allow(ErrorAction::open_read_only);
        // A damaged authoritative state database must fail before lock diagnostics,
        // PRAGMA writes, disposable-index repair, or creation of another database.
        const auto state_path = root / ".am/state.sqlite";
        if (fs::exists(paths::native(state_path))) {
          const auto wal = root / ".am/state.sqlite-wal";
          const bool pending_wal = fs::exists(paths::native(wal)) && fs::file_size(paths::native(wal)) != 0;
          auto state = connect(state_path,SQLITE_OPEN_READONLY,!pending_wal,options.sqlite_busy_wait);
          const auto version = std::stoi(scalar(state.get(),"PRAGMA user_version"));
          if (version > supported(DatabaseKind::state,options))
            throw error(Errc::unsupported,"am.library.db_version","state: newer schema version").allow(ErrorAction::open_read_only);
          std::string journal_column;
          if (version < 1 || !schema_present(state.get(),DatabaseKind::state,&journal_column)) {
            if (!journal_column.empty())
              throw error(Errc::corrupt_data,"am.library.db_error","Missing pending_ops." + journal_column)
                  .op("library.check_journal_schema");
            fail(Errc::corrupt_data,"am.library.db_error","state: required schema missing");
          }
          if (pending_wal)
            p->databases[static_cast<std::size_t>(DatabaseKind::state)].handle = std::move(state);
        }
        p->lock = std::make_shared<OwnerLock>();
        if (!p->lock->open(lock_path, true)) throw error(Errc::read_only, "am.library.not_writable", u8(lock_path)).allow(ErrorAction::open_read_only);
        if (!p->lock->acquire()) throw error(Errc::locked, "am.library.locked", read(lock_path)).allow(ErrorAction::open_read_only);
        p->owner.locked = true;
        if (options.before_write) {
          auto read_options = options;
          read_options.mode = Mode::read_only;
          read_options.before_write = {};
          p->mode = Mode::read_only;
          p->root = root;
          p->on_database_check = options.on_database_check;
          for (const auto kind : {DatabaseKind::userdata, DatabaseKind::state, DatabaseKind::index})
            p->databases[static_cast<std::size_t>(kind)] = open_database(root, kind, read_options, p->caps);
          Library before(std::move(p));
          take(options.before_write(before));
          p = std::move(before.impl_);
          p->mode = Mode::read_write;
        }
      } else if (fs::exists(paths::native(lock_path))) {
        OwnerLock probe;
        if (!probe.open(lock_path, false) || !probe.probe()) { p->owner.locked = true; p->owner.detail = read(lock_path); }
      }
      for (const auto kind : {DatabaseKind::userdata, DatabaseKind::state, DatabaseKind::index}) {
        auto& database = p->databases[static_cast<std::size_t>(kind)];
        database = open_database(root, kind, options, p->caps, std::move(database.handle));
      }
      if (options.mode == Mode::read_write && p->databases[static_cast<std::size_t>(DatabaseKind::state)].info.reason == "recreated")
        exec(p->databases[static_cast<std::size_t>(DatabaseKind::state)].handle.get(),
             "INSERT INTO op_log(at,level,code,message,detail) VALUES("+quote(utc())+
             ",'warn','am.library.state_recreated','State database recreated','{}')");
      repository::RepositoryOptions repo;
      repo.sqlite_busy_wait = options.sqlite_busy_wait;
      repo.library_id = p->config.library_id; repo.mode = p->mode; repo.application_version = options.application_version;
      repo.capabilities = static_cast<const repository::StorageCapabilities&>(p->caps);
      repo.on_indexed = options.on_indexed;
      p->assets.emplace(take(repository::AssetRepository::open(root, std::move(repo), p->lock)));
      p->root = root;
      p->on_database_check = options.on_database_check;
      if (p->lock) p->lock->write(diagnostic(options.application_version));
      if (p->mode == Mode::read_write) commit::cleanup_asset_directories(root, {});
      return Library(std::move(p));
    } catch (const Error& cause) {
      // A contender can meet SQLite's WAL locks during the read-only preflight
      // as well as during writer setup. Both deny write access; keep SQLite's
      // original diagnosis without misreporting a generic database failure.
      if (options.mode == Mode::read_write && cause.code == Errc::locked &&
          (cause.message_id == "am.library.db_error" || cause.component == "storage.db"))
        throw error(Errc::locked,"am.library.locked",cause.ctx.detail).caused_by(cause).allow(ErrorAction::open_read_only);
      throw;
    }
  });
}
}  // namespace am::library
