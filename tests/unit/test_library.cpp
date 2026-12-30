#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include "am/storage/library/library.hpp"
#include "am/application/library_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include <sqlite3.h>
#include <chrono>
#include <fstream>
#include <map>
#include <regex>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace {
namespace lib = am::library;
namespace fs = std::filesystem;
using am::Result;
using lib::DatabaseKind;
using lib::DatabaseState;
template<class T> T value(Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(r).value();
}
std::string bytes(const fs::path& p) {
  std::ifstream f(am::paths::native(p), std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
void write(const fs::path& p, const std::string& text) {
  std::ofstream f(am::paths::native(p), std::ios::binary); f << text; f.close();
  if (!f) throw std::runtime_error("Test file write failed");
}
fs::path fresh() {
  auto parent = fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)); fs::create_directories(parent);
  auto result = parent / am::Uuid::v7().to_string(); return result;
}
fs::path initialized() { auto root = fresh(); (void)value(lib::Library::init(root)); return root; }
lib::OpenOptions options(lib::Mode mode = lib::Mode::read_write) {
  lib::OpenOptions o; o.mode = mode; o.application_version = "test-version";
  o.capabilities.emplace(); o.capabilities->mode = am::repository::StorageMode::full;
  o.capabilities->filesystem = "synthetic test capabilities"; return o;
}
class ProbeLock {
#ifdef _WIN32
  HANDLE file = INVALID_HANDLE_VALUE;
  OVERLAPPED range{};
#else
  int file = -1;
#endif
  bool locked = false;
 public:
  explicit ProbeLock(const fs::path& path) {
#ifdef _WIN32
    range.OffsetHigh = 0x40000000;
    file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    locked = LockFileEx(file, LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range) != 0;
#else
    file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    locked = ::flock(file, LOCK_SH | LOCK_NB) == 0;
#endif
  }
  ~ProbeLock() { release(); }
  bool held() const { return locked; }
  void release() {
    if (!std::exchange(locked, false)) return;
#ifdef _WIN32
    UnlockFileEx(file, 0, 1, 0, &range);
    CloseHandle(file);
#else
    ::close(file);
#endif
  }
};
struct Raw {
  sqlite3* db = nullptr;
  explicit Raw(const fs::path& path) {
    const auto u = path.u8string(); const std::string s(u.begin(), u.end());
    if (sqlite3_open(s.c_str(), &db) != SQLITE_OK) throw std::runtime_error("Test database open failed");
  }
  ~Raw() { sqlite3_close(db); }
  Raw(const Raw&) = delete;
  Raw& operator=(const Raw&) = delete;
  void exec(const char* s) { if (sqlite3_exec(db, s, nullptr, nullptr, nullptr) != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db)); }
};
std::string scalar(sqlite3* db, const char* sql) {
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
  std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> cleanup(stmt, sqlite3_finalize);
  const auto rc = sqlite3_step(stmt);
  if (rc != SQLITE_ROW) throw std::runtime_error(sqlite3_errmsg(db));
  const auto* s = sqlite3_column_text(stmt, 0); return s ? reinterpret_cast<const char*>(s) : "";
}
using Snapshot = std::map<fs::path, std::pair<std::uintmax_t, std::string>>;
Snapshot snapshot(const fs::path& root, bool allow_sidecars) {
  Snapshot result;
  for (const auto& entry : fs::recursive_directory_iterator(root)) if (entry.is_regular_file()) {
    const auto relative = entry.path().lexically_relative(root);
    bool sidecar = false;
    for (const auto* n : {"index", "userdata", "state"}) for (const auto* extension : {"-wal", "-shm"})
      if (relative == fs::path(".am") / (std::string(n) + ".sqlite" + extension) && fs::exists(root / ".am" / (std::string(n) + ".sqlite"))) sidecar = true;
    if (allow_sidecars && sidecar) continue;
    const auto content = bytes(entry.path());
    auto sha = value(am::asset_zip::Sha256::create());
    if (!sha.update(std::as_bytes(std::span(content)))) throw std::runtime_error("Hash update failed");
    const auto digest = value(sha.finish());
    std::string hash;
    constexpr char hex[] = "0123456789abcdef";
    for (auto b : digest) { const auto v = std::to_integer<unsigned>(b); hash += hex[v >> 4]; hash += hex[v & 15]; }
    result.emplace(relative, std::pair{entry.file_size(), hash});
  }
  return result;
}
void replace(std::string& text, const std::string& from, const std::string& to) {
  const auto offset = text.find(from);
  if (offset == std::string::npos) throw std::runtime_error("Test replacement not found");
  text.replace(offset, from.size(), to);
}
}  // namespace
TEST(Library, InitLayoutConfigAndDatabasePragmas) {
  RecordProperty("req", "K-7|ADR-0007");
  auto root = fresh(); lib::InitOptions init; init.name = "Test library";
  auto c = value(lib::Library::init(root, init));
  ASSERT_TRUE(am::Uuid::parse_canonical(c.library_id)); EXPECT_EQ(am::Uuid::parse(c.library_id)->version(), 7);
  EXPECT_EQ(c.name, init.name); EXPECT_TRUE(std::regex_match(c.created_at, std::regex(R"(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z)")));
  for (auto dir : {"assets", "trash", ".am", ".am/cache", ".am/sessions", ".am/.am-tmp", ".am/locks"}) EXPECT_TRUE(fs::is_directory(root / dir));
  EXPECT_TRUE(fs::is_empty(root / "assets")); EXPECT_FALSE(fs::exists(root / ".am/library.lock"));
  auto library = value(lib::Library::open(root, options()));
  EXPECT_EQ(library.config().library_id, c.library_id);
  for (auto kind : {DatabaseKind::index, DatabaseKind::userdata, DatabaseKind::state}) {
    EXPECT_EQ(library.database_info(kind).state, DatabaseState::ok);
    EXPECT_EQ(library.database_info(kind).user_version, kind == DatabaseKind::userdata ? 2 : kind == DatabaseKind::state ? 3 : 5);
    EXPECT_EQ(scalar(library.database(kind), "PRAGMA journal_mode"), "wal");
    EXPECT_EQ(scalar(library.database(kind), "PRAGMA foreign_keys"), "1");
    EXPECT_EQ(scalar(library.database(kind), "PRAGMA synchronous"), kind == DatabaseKind::index ? "1" : "2");
  }
  EXPECT_EQ(library.database_info(DatabaseKind::index).rebuild_required, false);
  auto repeat = lib::Library::init(root); ASSERT_FALSE(repeat); EXPECT_EQ(repeat.error().message_id, "am.library.not_empty");
  auto nonempty = fresh(); fs::create_directory(nonempty); write(nonempty / "existing.txt", "data");
  repeat = lib::Library::init(nonempty); ASSERT_FALSE(repeat); EXPECT_EQ(repeat.error().code, am::Errc::conflict);
  auto absent = lib::Library::open(nonempty, options()); ASSERT_FALSE(absent); EXPECT_EQ(absent.error().message_id, "am.library.not_found");
}
TEST(Library, ConfigValidationAndUnknownKeys) {
  RecordProperty("req", "K-7|ADR-0007");
  auto root = initialized(); auto original = bytes(root / "am-library.toml");
  auto check = [&](const std::string& text, const char* key, am::Errc code = am::Errc::corrupt_data) {
    write(root / "am-library.toml", text); auto result = lib::Library::open(root, options(lib::Mode::read_only));
    ASSERT_FALSE(result); EXPECT_EQ(result.error().code, code); EXPECT_EQ(result.error().ctx.detail.find(key), 0u);
    EXPECT_FALSE(result.error().allows(am::ErrorAction::open_read_only));
  };
  auto modified = original; replace(modified, "am-library", "other"); check(modified, "format");
  modified = original; replace(modified, "library_id", "unknown_id"); check(modified, "library_id");
}
TEST(Library, ConfigTypesVersionsDatesAndUnknownKeys) {
  RecordProperty("req", "K-7|ADR-0007");
  auto root = initialized(); auto original = bytes(root / "am-library.toml");
  auto original_lib = value(lib::Library::open(root, options(lib::Mode::read_only)));
  const auto id = original_lib.config().library_id, date = original_lib.config().created_at;
  auto invalid_variant = id; invalid_variant[19] = '0';
  for (const auto& [from, to, key] : {std::tuple{id, std::string("invalid-uuid"), "library_id"},
        std::tuple{id, am::Uuid::v4().to_string(), "library_id"},
        std::tuple{id, invalid_variant, "library_id"},
        std::tuple{date, std::string("2026-02-30T00:00:00.000Z"), "created_at"},
        std::tuple{std::string("schema_version = 1"), std::string("schema_version = '1'"), "schema_version"}}) {
    auto modified = original; replace(modified, from, to); write(root / "am-library.toml", modified);
    auto r = lib::Library::open(root, options(lib::Mode::read_only)); ASSERT_FALSE(r); EXPECT_EQ(r.error().message_id, "am.library.config_invalid"); EXPECT_EQ(r.error().ctx.detail, key);
  }
  auto modified = original; replace(modified, "schema_version = 1", "schema_version = 2"); write(root / "am-library.toml", modified);
  auto r = lib::Library::open(root, options()); ASSERT_FALSE(r); EXPECT_EQ(r.error().code, am::Errc::unsupported); EXPECT_FALSE(r.error().allows(am::ErrorAction::open_read_only));
  write(root / "am-library.toml", original + "\nfuture_key = 'preserved'\n");
  const auto before = bytes(root / "am-library.toml");
  ASSERT_TRUE(lib::Library::open(root, options())); EXPECT_EQ(bytes(root / "am-library.toml"), before);
}
TEST(Library, InterruptedInitHasNoConfiguration) {
  RecordProperty("req", "ADR-0007");
  const auto root = fresh(); lib::InitOptions o;
  o.before_config = []() -> Result<void> { return am::Error::make(am::Errc::io_error, "Injected failure"); };
  EXPECT_FALSE(lib::Library::init(root, o)); EXPECT_FALSE(fs::exists(root / "am-library.toml"));
  auto r = lib::Library::open(root, options()); ASSERT_FALSE(r); EXPECT_EQ(r.error().code, am::Errc::not_found);
  auto again = lib::Library::init(root); ASSERT_FALSE(again); EXPECT_EQ(again.error().message_id, "am.library.not_empty");
}
TEST(Library, OwnerLockLifetimeSameProcessAndStaleDiagnostics) {
  RecordProperty("req", "K-123|ADR-0031");
  const auto root = initialized();
  write(root / ".am/library.lock", "{\"pid\":99999999,\"host\":\"old\"}");
  std::optional<lib::Library> first; first.emplace(value(lib::Library::open(root, options())));
  auto second = lib::Library::open(root, options()); ASSERT_FALSE(second);
  EXPECT_EQ(second.error().code, am::Errc::locked); EXPECT_TRUE(second.error().allows(am::ErrorAction::open_read_only));
  EXPECT_NE(second.error().ctx.detail.find("test-version"), std::string::npos);
  auto reader = value(lib::Library::open(root, options(lib::Mode::read_only))); EXPECT_TRUE(reader.owner().locked);
  first.reset(); EXPECT_TRUE(lib::Library::open(root, options()));
  auto free = value(lib::Library::open(root, options(lib::Mode::read_only))); EXPECT_FALSE(free.owner().locked);
}
TEST(Library, BriefReaderProbeDoesNotDenyTheWriter) {
  RecordProperty("req", "K-123|ADR-0031");
  const auto root = initialized();
  { (void)value(lib::Library::open(root, options())); }
  // A slow reader probe: the same shared lock, held longer than usual.
  ProbeLock probe(root / ".am/library.lock");
  ASSERT_TRUE(probe.held());
  EXPECT_FALSE(value(lib::Library::open(root, options(lib::Mode::read_only))).owner().locked);
  std::jthread release([&] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); probe.release(); });
  auto writer = lib::Library::open(root, options());
  EXPECT_TRUE(writer) << writer.error().message_id;
}
TEST(Library, ReadOnlyPreservesDataAndRejectsMutation) {
  RecordProperty("req", "ADR-0031");
  const auto root = initialized(); const auto before = snapshot(root, true);
  {
    auto reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
    EXPECT_EQ(scalar(reader.database(DatabaseKind::state), "SELECT count(*) FROM pending_ops"), "0");
    auto create = reader.assets().create({}); ASSERT_FALSE(create); EXPECT_EQ(create.error().code, am::Errc::read_only);
    EXPECT_EQ(sqlite3_exec(reader.database(DatabaseKind::userdata), "CREATE TABLE forbidden(n)", nullptr, nullptr, nullptr), SQLITE_READONLY);
    auto info = value(am::application::inspect_library(root)); EXPECT_EQ(info.value["owner"], "free");
  }
  EXPECT_EQ(snapshot(root, true), before); EXPECT_FALSE(fs::exists(root / ".am/library.lock"));
  fs::remove(root / ".am/index.sqlite"); fs::remove(root / ".am/userdata.sqlite"); fs::remove(root / ".am/state.sqlite");
  const auto missing_before = snapshot(root, false);
  {
    auto reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
    for (auto k : {DatabaseKind::index, DatabaseKind::userdata, DatabaseKind::state}) EXPECT_EQ(reader.database_info(k).state, DatabaseState::missing);
  }
  EXPECT_EQ(snapshot(root, false), missing_before);
}
TEST(Library, ImmutableFallbackAndPendingWal) {
  RecordProperty("req", "ADR-0031|ADR-0007");
  auto root = fresh(); root = fs::path(root.native() + fs::path(u8" библиотека #%").native());
  (void)value(lib::Library::init(root));
  auto o = options(lib::Mode::read_only); o.capabilities->writable = false;
  const auto before = snapshot(root, false);
  {
    auto reader = value(lib::Library::open(root, o));
    for (auto k : {DatabaseKind::index, DatabaseKind::userdata, DatabaseKind::state}) {
      EXPECT_EQ(reader.database_info(k).state, DatabaseState::ok); EXPECT_EQ(reader.database_info(k).read_mode, "immutable");
      EXPECT_EQ(scalar(reader.database(k), "PRAGMA user_version"), k == DatabaseKind::userdata ? "2" : k == DatabaseKind::state ? "3" : "5");
    }
  }
  EXPECT_EQ(snapshot(root, false), before);
  Raw db(root / ".am/userdata.sqlite"); db.exec("CREATE TABLE probe(n); INSERT INTO probe VALUES(7)");
  ASSERT_GT(fs::file_size(root / ".am/userdata.sqlite-wal"), 0u);
  const auto pending_before = snapshot(root, false);
  auto reader = value(lib::Library::open(root, o));
  EXPECT_EQ(reader.database_info(DatabaseKind::userdata).state, DatabaseState::unavailable);
  EXPECT_EQ(reader.database_info(DatabaseKind::userdata).reason, "wal_pending");
  EXPECT_EQ(reader.database(DatabaseKind::userdata), nullptr); EXPECT_EQ(snapshot(root, false), pending_before);
}
TEST(Library, NewUserdataRequiresEveryMarkColumn) {
  RecordProperty("req", "ADR-0066");
  const auto root = initialized();
  { Raw db(root / ".am/userdata.sqlite"); db.exec("ALTER TABLE attention_marks DROP COLUMN note"); }
  auto writer = lib::Library::open(root, options());
  ASSERT_FALSE(writer);
  EXPECT_EQ(writer.error().message_id, "am.library.db_error");
  auto reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
  EXPECT_EQ(reader.database_info(DatabaseKind::userdata).state, DatabaseState::incompatible);
}
TEST(Library, WritablePolicyRefusesWithoutDowngrade) {
  RecordProperty("req", "ADR-0031");
  const auto root = initialized(); auto o = options(); o.capabilities->mode = am::repository::StorageMode::read_only_default;
  auto r = lib::Library::open(root, o); ASSERT_FALSE(r); EXPECT_EQ(r.error().message_id, "am.library.storage_read_only");
  EXPECT_TRUE(r.error().allows(am::ErrorAction::open_read_only)); EXPECT_FALSE(fs::exists(root / ".am/library.lock"));
  o = options(); o.capabilities->writable = false; r = lib::Library::open(root, o); ASSERT_FALSE(r);
  EXPECT_EQ(r.error().message_id, "am.library.not_writable"); EXPECT_FALSE(fs::exists(root / ".am/library.lock"));
}
TEST(Library, DatabaseVersionsAndIndexRecreation) {
  RecordProperty("req", "ADR-0007|ADR-0030");
  for (const auto* name : {"userdata", "state"}) {
    const auto root = initialized();
    { Raw db(root / ".am" / (std::string(name) + ".sqlite")); db.exec(std::string(name) == "state" ? "PRAGMA user_version=4" : "PRAGMA user_version=3"); }
    auto r = lib::Library::open(root, options()); ASSERT_FALSE(r); EXPECT_EQ(r.error().message_id, "am.library.db_version"); EXPECT_TRUE(r.error().allows(am::ErrorAction::open_read_only));
    auto reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
    EXPECT_EQ(reader.database_info(std::string(name) == "state" ? DatabaseKind::state : DatabaseKind::userdata).state, DatabaseState::newer);
  }
  for (const auto* variant : {"newer", "corrupt", "missing"}) {
    const auto root = initialized(); const auto index = root / ".am/index.sqlite";
    write(root / "assets/preserved", "asset data"); const auto data = bytes(root / ".am/userdata.sqlite");
    if (std::string(variant) == "newer") { Raw db(index); db.exec("PRAGMA user_version=6"); }
    else if (std::string(variant) == "corrupt") write(index, "corrupt database");
    else fs::remove(index);
    { auto ro = value(lib::Library::open(root, options(lib::Mode::read_only)));
      EXPECT_EQ(ro.database_info(DatabaseKind::index).state, std::string(variant) == "missing" ? DatabaseState::missing : DatabaseState::incompatible); }
    { auto rw = value(lib::Library::open(root, options()));
      EXPECT_EQ(rw.database_info(DatabaseKind::index).user_version, 5); EXPECT_EQ(rw.database_info(DatabaseKind::index).rebuild_required, true); }
    std::size_t stale = 0;
    for (const auto& e : fs::directory_iterator(root / ".am")) if (e.path().filename().string().starts_with("index.sqlite.stale-")) ++stale;
    EXPECT_EQ(stale > 0, std::string(variant) != "missing");
    EXPECT_EQ(bytes(root / "assets/preserved"), "asset data"); EXPECT_EQ(bytes(root / ".am/userdata.sqlite"), data);
  }
}
// A2-004 / A2-010: partial schemas and absent metadata require a rebuild.
TEST(Library, IncompleteIndexCannotAdvertiseReady) {
  RecordProperty("req","K-7|ADR-0007");
  for (const auto* sql : {"DROP TABLE asset_lsh","ALTER TABLE asset_minhash RENAME COLUMN asset_id TO bad",
                          "DELETE FROM meta WHERE key='rebuild_required'","UPDATE meta SET value='old' WHERE key='minhash_algo'",
                          "DELETE FROM meta WHERE key='index_instance'","UPDATE meta SET value='bad' WHERE key='index_generation'",
                          "UPDATE meta SET value='2' WHERE key='rebuild_required'"}) {
    SCOPED_TRACE(sql);
    const auto root = initialized();
    { Raw db(root/".am/index.sqlite"); db.exec(sql); }
    auto info = value(am::application::inspect_library(root));
    EXPECT_EQ(info.value["databases"]["index"].value("rebuild_required",false),true);
    auto list = value(am::application::list_library(root));
    EXPECT_EQ(list.value.value("rebuild_required",false),true);
    auto writer = value(lib::Library::open(root,options()));
    EXPECT_EQ(scalar(writer.database(DatabaseKind::index),"SELECT count(asset_id) FROM asset_minhash"),"0");
    EXPECT_EQ(scalar(writer.database(DatabaseKind::index),"SELECT count(*) FROM asset_lsh"),"0");
  }
}

// A2-009: a later version can rename an authoritative table.
TEST(Library, FutureStateWithRenamedTablesIsNewer) {
  RecordProperty("req","ADR-0007");
  const auto root = initialized();
  { Raw db(root/".am/state.sqlite"); db.exec("ALTER TABLE jobs RENAME TO future_jobs; PRAGMA user_version=4"); }
  { auto ro = value(lib::Library::open(root,options(lib::Mode::read_only)));
    EXPECT_EQ(ro.database_info(DatabaseKind::state).state,DatabaseState::newer); }
  auto denied = lib::Library::open(root,options());
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id,"am.library.db_version");
  EXPECT_TRUE(denied.error().allows(am::ErrorAction::open_read_only));
}

// A2-008: lock contention while reading the schema retains its structured error.
TEST(Library, BusyIndexOffersReadOnly) {
  RecordProperty("req","K-123|ADR-0031");
  const auto root = initialized();
  Raw db(root/".am/index.sqlite");
  db.exec("PRAGMA journal_mode=DELETE; BEGIN EXCLUSIVE");
  auto o = options();
  o.sqlite_busy_wait = std::chrono::milliseconds(50);
  auto denied = lib::Library::open(root,o);
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id,"am.library.locked");
  EXPECT_TRUE(denied.error().allows(am::ErrorAction::open_read_only));
}

// A2-013: page integrity alone does not validate a collection membership.
TEST(Library, FullCheckFindsOrphanAndMigrationRollsBack) {
  RecordProperty("req","ADR-0007|K-22");
  const auto root = initialized();
  { Raw db(root/".am/userdata.sqlite"); db.exec("PRAGMA foreign_keys=OFF; INSERT INTO collection_items VALUES('missing','asset','now',0)"); }
  {
    auto l = value(lib::Library::open(root,options()));
    EXPECT_EQ(value(l.check_database(DatabaseKind::userdata,lib::DatabaseCheckLevel::quick)).status,"ok");
    const auto full = value(l.check_database(DatabaseKind::userdata,lib::DatabaseCheckLevel::full));
    EXPECT_EQ(full.status,"corrupt");
    EXPECT_NE(full.detail.find("collection_items"),std::string::npos);
  }
  auto o = options();
  lib::Migration step; step.from = 2;
  step.apply = [](sqlite3*) -> Result<void> { return {}; };
  o.migrations.push_back(step);
  EXPECT_FALSE(lib::Library::open(root,o));
  Raw db(root/".am/userdata.sqlite");
  EXPECT_EQ(scalar(db.db,"PRAGMA user_version"),"2");
}

TEST(Library, MigrationBackupSuccessAndRollback) {
  RecordProperty("req", "ADR-0007");
  for (const bool fail : {false, true}) {
    const auto root = initialized();
    { Raw db(root / ".am/userdata.sqlite"); db.exec("CREATE TABLE probe(n); INSERT INTO probe VALUES(7)"); }
    auto o = options(); lib::Migration step; step.from = 2;
    step.apply = [fail](sqlite3* db) -> Result<void> {
      if (sqlite3_exec(db, "UPDATE probe SET n=8; CREATE TABLE added(n)", nullptr, nullptr, nullptr) != SQLITE_OK) return am::Error::make(am::Errc::io_error, "Test SQL failed");
      if (fail) return am::Error::make(am::Errc::io_error, "Injected migration failure");
      return {};
    };
    o.migrations.push_back(step);
    { auto r = lib::Library::open(root, o); ASSERT_EQ(static_cast<bool>(r), !fail); }
    Raw db(root / ".am/userdata.sqlite");
    EXPECT_EQ(scalar(db.db, "PRAGMA user_version"), fail ? "2" : "3"); EXPECT_EQ(scalar(db.db, "SELECT n FROM probe"), fail ? "7" : "8");
    EXPECT_EQ(scalar(db.db, "SELECT count(*) FROM sqlite_schema WHERE name='added'"), fail ? "0" : "1");
    std::size_t count = 0;
    for (const auto& backup : fs::directory_iterator(root / ".am/backup")) {
      ++count; Raw saved(backup.path()); EXPECT_EQ(scalar(saved.db, "PRAGMA user_version"), "2"); EXPECT_EQ(scalar(saved.db, "SELECT n FROM probe"), "7");
    }
    EXPECT_EQ(count, 1u);
  }
}
TEST(Library, EmptyUserdataInitializesButInvalidStateAndVersionZeroAreRejected) {
  RecordProperty("req", "ADR-0007|K-117|K-122");
  for (auto kind : {DatabaseKind::userdata, DatabaseKind::state}) {
    const auto root = initialized();
    const auto file = root / ".am" / (kind == DatabaseKind::userdata ? "userdata.sqlite" : "state.sqlite");
    { Raw db(file); db.exec("PRAGMA user_version=0"); }
    const auto before = bytes(file);
    auto rejected = lib::Library::open(root, options()); ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().message_id, kind == DatabaseKind::state ? "am.library.db_error" : "am.library.db_unversioned");
    EXPECT_FALSE(rejected.error().allows(am::ErrorAction::open_read_only)); EXPECT_EQ(bytes(file), before);
    fs::remove(file);
    { Raw empty(file); }
    if (kind == DatabaseKind::state) {
      // T-036 section 3: an existing invalid state file is not a missing journal.
      const auto empty = bytes(file);
      auto invalid = lib::Library::open(root, options()); ASSERT_FALSE(invalid);
      EXPECT_EQ(invalid.error().code, am::Errc::corrupt_data);
      EXPECT_EQ(invalid.error().message_id, "am.library.db_error");
      EXPECT_EQ(bytes(file), empty);
      continue;
    }
    auto opened = value(lib::Library::open(root, options()));
    EXPECT_EQ(opened.database_info(kind).state, DatabaseState::ok); EXPECT_EQ(opened.database_info(kind).user_version, kind == DatabaseKind::userdata ? 2 : kind == DatabaseKind::state ? 3 : 5);
  }
}
// A2-014: failure after the first rename preserves a usable old index.
TEST(Library, InterruptedIndexRotationRestoresOldFileSet) {
  RecordProperty("req","K-7|ADR-0007");
  const auto root = initialized();
  const auto main = root/".am/index.sqlite";
  { Raw db(main); db.exec("PRAGMA user_version=2"); }
  auto o = options();
  bool seen = false;
  o.after_index_rename = [&](const fs::path& path) -> Result<void> {
    seen = true;
    EXPECT_EQ(path.filename(),main.filename());
    EXPECT_FALSE(fs::exists(main));
    return am::Error::make(am::Errc::locked,"Injected sharing violation");
  };
  auto denied = lib::Library::open(root,o);
  ASSERT_TRUE(seen);
  ASSERT_FALSE(denied);
  EXPECT_TRUE(denied.error().allows(am::ErrorAction::open_read_only));
  { Raw db(main); EXPECT_EQ(scalar(db.db,"PRAGMA user_version"),"2"); }
  EXPECT_EQ(value(lib::Library::open(root,options())).database_info(DatabaseKind::index).user_version,5);
}

// A2-014: a live reader can finish its old snapshot, including across a POSIX rename.
TEST(Library, ReaderSeesOldVersionThroughoutIndexRotation) {
  RecordProperty("req","K-7|ADR-0007");
  const auto root = initialized();
  const auto main = root/".am/index.sqlite";
  {
    Raw reader(main);
    reader.exec("PRAGMA user_version=2; BEGIN");
    EXPECT_EQ(scalar(reader.db,"PRAGMA user_version"),"2");
    auto writer = lib::Library::open(root,options());
    if (!writer) {
      EXPECT_EQ(writer.error().message_id,"am.library.locked");
      EXPECT_TRUE(writer.error().allows(am::ErrorAction::open_read_only));
    }
    EXPECT_EQ(scalar(reader.db,"PRAGMA user_version"),"2");
    reader.exec("COMMIT");
  }
  EXPECT_EQ(value(lib::Library::open(root,options())).database_info(DatabaseKind::index).user_version,5);
}

// A2-014: simulate a crash after moving main but before moving its old sidecars.
TEST(Library, OrphanedIndexSidecarsArePreservedBeforeCreation) {
  RecordProperty("req","K-7|ADR-0007");
  const auto root = initialized(), main = root/".am/index.sqlite";
  fs::rename(main,root/".am/index.sqlite.stale-interrupted");
  write(root/".am/index.sqlite-wal","old WAL");
  write(root/".am/index.sqlite-shm","old SHM");
  auto writer = value(lib::Library::open(root,options()));
  EXPECT_EQ(writer.database_info(DatabaseKind::index).reason,"recreated");
  bool preserved = false;
  for (const auto& e : fs::directory_iterator(root/".am")) {
    const auto name = e.path().filename().string();
    if (name.starts_with("index.sqlite.stale-") && name.ends_with("-wal")) {
      preserved = true;
      EXPECT_EQ(bytes(e.path()),"old WAL");
      EXPECT_EQ(bytes(root/".am"/(name.substr(0,name.size()-4)+"-shm")),"old SHM");
    }
  }
  EXPECT_TRUE(preserved);
}

TEST(Library, IndexRecreationPreservesWalFileSet) {
  RecordProperty("req", "ADR-0007|ADR-0030");
  const auto root = initialized(); const auto path = root / ".am/index.sqlite";
  {
    Raw db(path); int persist = 1;
    ASSERT_EQ(sqlite3_file_control(db.db, "main", SQLITE_FCNTL_PERSIST_WAL, &persist), SQLITE_OK);
    db.exec("PRAGMA user_version=1");
  }
  ASSERT_TRUE(fs::exists(root / ".am/index.sqlite-wal"));
  const bool shm = fs::exists(root / ".am/index.sqlite-shm");
  auto opened = value(lib::Library::open(root, options()));
  std::vector<fs::path> mains;
  for (const auto& entry : fs::directory_iterator(root / ".am")) {
    const auto filename = entry.path().filename().string();
    if (filename.starts_with("index.sqlite.stale-") && !filename.ends_with("-wal") && !filename.ends_with("-shm")) mains.push_back(entry.path());
  }
  ASSERT_EQ(mains.size(), 1u);
  EXPECT_TRUE(fs::exists(fs::path(mains[0].native() + fs::path("-wal").native())));
  if (shm) {
    EXPECT_TRUE(fs::exists(fs::path(mains[0].native() + fs::path("-shm").native())));
  }
  EXPECT_EQ(opened.database_info(DatabaseKind::index).user_version, 5);
}
TEST(Library, JournalAndAssetRepositoryShareLibraryState) {
  RecordProperty("req", "ADR-0006|ADR-0007|ADR-0025|ADR-0031");
  const auto root = initialized(); auto writer = value(lib::Library::open(root, options()));
  auto journal = value(am::db::StateJournal::open(root)); EXPECT_TRUE(value(journal->list()).empty());
  EXPECT_EQ(scalar(writer.database(DatabaseKind::state), "SELECT count(*) FROM pending_ops_new"), "0");
  am::repository::CreateRequest request;
  request.metadata = am::repository::Json{{"title", "From Library"}};
  auto created = value(writer.assets().create(request)); EXPECT_EQ(created.ref.library_id, writer.config().library_id);
  EXPECT_TRUE(fs::exists(root / "assets" / created.ref.asset_id.substr(34) / (created.ref.asset_id + ".zip")));
  auto reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
  auto asset = value(reader.assets().snapshot(created.ref)); EXPECT_EQ(asset.ref(), created.ref); EXPECT_EQ(asset.revision(), 1u);
  EXPECT_TRUE(value(journal->list()).empty());
}

TEST(Library, StateV3MigrationMatchesFreshSchemaAndPreservesLegacyPendingRows) {
  RecordProperty("req", "K-119|K-120|ADR-0030|ADR-0006");
  auto schema = [](sqlite3* db) {
    std::map<std::string, std::string> out;
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT type||':'||name,sql FROM sqlite_schema WHERE sql IS NOT NULL ORDER BY type,name", -1, &raw, nullptr) != SQLITE_OK)
      throw std::runtime_error(sqlite3_errmsg(db));
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt(raw, sqlite3_finalize);
    while (sqlite3_step(raw) == SQLITE_ROW) {
      const std::string key(reinterpret_cast<const char*>(sqlite3_column_text(raw, 0)));
      auto sql = std::string(reinterpret_cast<const char*>(sqlite3_column_text(raw, 1)));
      sql = std::regex_replace(sql, std::regex("--[^\\n]*"), "");
      // Ignore DDL formatting and the ALTER TABLE separator space, never row data.
      sql = std::regex_replace(sql, std::regex("[ \\t\\r\\n]+"), "");
      out.emplace(key, std::move(sql));
    }
    return out;
  };
  const auto fresh_root = initialized(); std::map<std::string, std::string> expected;
  { Raw db(fresh_root / ".am/state.sqlite"); expected = schema(db.db); }
  for (const int old_version : {1, 2}) {
    SCOPED_TRACE(old_version); const auto root = initialized(); const auto path = root / ".am/state.sqlite";
    {
      Raw db(path); db.exec("ALTER TABLE pending_ops DROP COLUMN base_file_sha256");
      if (old_version == 1) db.exec("DROP TABLE backup_schedule");
      db.exec(old_version == 1 ? "PRAGMA user_version=1" : "PRAGMA user_version=2");
      db.exec("INSERT INTO pending_ops(op_id,asset_id,kind,target_path,temp_path,base_size,base_mtime_ns,base_manifest_sha256,state,started_at,updated_at) VALUES('old-op','old-asset','update','target','temp',12,34,'old-manifest','prepared','before','before')");
    }
    const auto before = bytes(path);
    { auto ro = value(lib::Library::open(root, options(lib::Mode::read_only)));
      EXPECT_EQ(scalar(ro.database(DatabaseKind::state), "PRAGMA user_version"), std::to_string(old_version)); }
    EXPECT_EQ(bytes(path), before);
    { auto rw = value(lib::Library::open(root, options())); auto* db = rw.database(DatabaseKind::state);
      EXPECT_EQ(scalar(db, "PRAGMA user_version"), "3"); EXPECT_EQ(schema(db), expected);
      EXPECT_EQ(scalar(db, "SELECT base_file_sha256 IS NULL FROM pending_ops WHERE op_id='old-op'"), "1");
      auto journal = value(am::db::StateJournal::open(root)); auto pending = value(journal->find("old-op"));
      ASSERT_TRUE(pending); ASSERT_TRUE(pending->base); EXPECT_FALSE(pending->base->file_sha256);
      EXPECT_EQ(pending->base->manifest_sha256, "old-manifest"); }
    std::size_t count = 0;
    for (const auto& saved : fs::directory_iterator(root / ".am/backup")) {
      Raw db(saved.path()); EXPECT_EQ(scalar(db.db, "PRAGMA user_version"), std::to_string(old_version));
      EXPECT_EQ(scalar(db.db, "SELECT count(*) FROM pending_ops WHERE op_id='old-op'"), "1"); ++count;
    }
    EXPECT_EQ(count, 1u);
  }
}

TEST(Library, StateV3MigrationFailureRollsBackBothSteps) {
  RecordProperty("req", "K-119|K-120|ADR-0030|ADR-0006");
  const auto root = initialized(); const auto path = root / ".am/state.sqlite";
  // A deliberately inconsistent v1 has the v3 column: v2 succeeds, v3 fails.
  { Raw db(path); db.exec("DROP TABLE backup_schedule; PRAGMA user_version=1; INSERT INTO op_log(at,level,message) VALUES('before','info','preserved')"); }
  auto opened = lib::Library::open(root, options()); ASSERT_FALSE(opened);
  Raw db(path); EXPECT_EQ(scalar(db.db, "PRAGMA user_version"), "1");
  EXPECT_EQ(scalar(db.db, "SELECT count(*) FROM sqlite_schema WHERE name='backup_schedule'"), "0");
  EXPECT_EQ(scalar(db.db, "SELECT message FROM op_log"), "preserved");
  EXPECT_EQ(scalar(db.db, "PRAGMA integrity_check"), "ok");
  EXPECT_FALSE(fs::is_empty(root / ".am/backup"));
}

TEST(Library, MigratedLegacyVerifiedJournalStillUsesManifestBaseRecovery) {
  RecordProperty("req", "K-119|K-120|ADR-0030|ADR-0006");
  const auto root=initialized();const auto asset=am::Uuid::v4().to_string(),op=am::Uuid::v4().to_string();
  const auto target=root/"assets"/asset.substr(34)/(asset+".zip"),temporary=root/".am/.am-tmp"/(asset+"."+op+".zip");
  fs::create_directories(target.parent_path());
  auto zip=[](const fs::path& path,const char* title){
    auto writer=value(am::asset_zip::ZipWriter::create(value(am::asset_zip::file_sink(path))));
    const auto text=std::string(R"({"format":{"id":"urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128","version":{"major":1,"minor":0}},"title":")")+title+"\"}";
    am::asset_zip::EntryOptions o;o.method=am::asset_zip::CompressionMethod::stored;o.uncompressed_size=text.size();
    auto entry=value(writer.begin_entry("manifest.json",o));if(!entry.write(std::as_bytes(std::span(text)))||!entry.finish()||!writer.finish())throw std::runtime_error("Test ZIP write failed");
  };
  zip(target,"old");zip(temporary,"new");am::asset_zip::ReadBudget budget(1000000);
  {
    auto journal=value(am::db::StateJournal::open(root));am::db::PendingOperation row;
    row.asset_id=asset;row.op_id=op;row.kind="update";row.target_path=target;row.temp_path=temporary;row.base=value(am::commit::inspect_zip(target,budget));
    ASSERT_TRUE(journal->insert(row));const auto incoming=value(am::commit::inspect_copy_source(temporary,true));
    const auto manifest=value(am::commit::inspect_zip(temporary,budget));
    ASSERT_TRUE(journal->advance(op,am::db::CommitState::prepared,am::db::CommitState::verified,am::db::NewFileEvidence{incoming.size,*incoming.file_sha256,manifest.manifest_sha256}));
  }
  const auto incoming=bytes(temporary);
  {Raw db(root/".am/state.sqlite");db.exec("ALTER TABLE pending_ops DROP COLUMN base_file_sha256; PRAGMA user_version=2");}
  auto library=value(lib::Library::open(root,options()));auto journal=value(am::db::StateJournal::open(root));
  EXPECT_EQ(library.database_info(DatabaseKind::state).user_version,am::db::state_schema_version);
  auto pending=value(journal->find(op));ASSERT_TRUE(pending);EXPECT_FALSE(pending->base->file_sha256);
  const auto report=value(am::commit::recover(root));ASSERT_EQ(report.size(),1u);EXPECT_EQ(report[0].outcome,am::commit::RecoveryOutcome::completed);
  EXPECT_EQ(bytes(target),incoming);EXPECT_TRUE(value(journal->list()).empty());
}
