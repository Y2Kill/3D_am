#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include <filesystem>
#include "am/foundation/uuid.hpp"
#include "am/storage/library/library.hpp"
#include "am/storage/db/sqlite.hpp"
#include "fault_vfs.hpp"

namespace {
namespace fs = std::filesystem;
template<class T> T take(am::Result<T> r) { if (!r) throw std::runtime_error(am::to_log_string(r.error())); return std::move(*r); }
void take(am::Result<void> r) { if (!r) throw std::runtime_error(am::to_log_string(r.error())); }
fs::path fresh() {
  auto root=fs::path(test_scratch::directory(AM_FAULT_TEST_ROOT))/am::Uuid::v4().to_string();
  fs::create_directories(root.parent_path());
  return root;
}
void space(const am::Error& e) {
  EXPECT_EQ(e.code,am::Errc::insufficient_space) << am::to_log_string(e);
  EXPECT_EQ(e.message_id,"am.db.insufficient_space");
  EXPECT_TRUE(e.allows(am::ErrorAction::free_space));
  EXPECT_TRUE(e.allows(am::ErrorAction::abort));
}
}

TEST(FaultSqlite, AllThreeDatabasesRollbackRealSqliteFull) {
  RecordProperty("req","K-117|K-122|ADR-0007|ADR-0033");
  for (const auto* name : {"index","userdata","state"}) {
    SCOPED_TRACE(name);
    fault_test::FullVfs vfs(std::string(name)+".sqlite");
    const auto root=fresh();
    take(am::library::Library::init(root));
    auto db=take(am::db::Connection::open(root/".am"/(std::string(name)+".sqlite")));
    take(db.exec("PRAGMA journal_mode=WAL; CREATE TABLE fault_probe(value TEXT); INSERT INTO fault_probe VALUES('confirmed')"));
    {
      auto tx=take(am::db::Transaction::begin(db));
      take(db.exec("INSERT INTO fault_probe VALUES('unconfirmed')"));
      vfs.arm();
      const auto committed=tx.commit();
      ASSERT_FALSE(committed);
      space(committed.error());
      EXPECT_GT(vfs.failures(),0);
      vfs.disarm();
    }
    auto query=take(db.prepare("SELECT value FROM fault_probe"));
    ASSERT_EQ(take(query.step()),am::db::Step::row);
    EXPECT_EQ(take(query.text(0)),"confirmed");
    EXPECT_EQ(take(query.step()),am::db::Step::done);
  }
}

TEST(FaultSqlite, InitFullNeverPublishesConfiguration) {
  RecordProperty("req","K-117|K-122|ADR-0007");
  for (const auto* name : {"index","userdata","state"}) {
    SCOPED_TRACE(name);
    fault_test::FullVfs vfs(std::string(name)+".sqlite");
    const auto root=fresh();
    vfs.arm();
    auto created=am::library::Library::init(root);
    ASSERT_FALSE(created);
    space(created.error());
    EXPECT_GT(vfs.failures(),0);
    EXPECT_FALSE(fs::exists(root/"am-library.toml"));
    vfs.disarm();
  }
}

TEST(FaultSqlite, SpaceClassifierDoesNotRelabelOtherFailures) {
  RecordProperty("req","K-117|ADR-0033");
  for (const auto code : {SQLITE_BUSY,SQLITE_LOCKED,SQLITE_CORRUPT,SQLITE_READONLY,SQLITE_NOMEM,SQLITE_IOERR_READ})
    EXPECT_FALSE(am::db::insufficient_space_error(nullptr,code));
  ASSERT_TRUE(am::db::insufficient_space_error(nullptr,SQLITE_FULL));
  space(*am::db::insufficient_space_error(nullptr,SQLITE_FULL));
}

TEST(FaultSqlite, LargeWalSurvivesReadOnlyAndCheckpointFull) {
  RecordProperty("req","K-61|K-117|ADR-0031");
  using Kind = am::library::DatabaseKind;
  using Library = am::library::Library;
  for (const auto& [kind, name] : {std::pair{Kind::index,"index"}, {Kind::userdata,"userdata"}, {Kind::state,"state"}}) {
    SCOPED_TRACE(name);
    const auto root = fresh();
    take(Library::init(root));
    const auto filename = std::string(name) + ".sqlite";
    const auto wal = root / ".am" / (filename + "-wal");
    fault_test::FullVfs vfs(filename);
    am::library::OpenOptions writer;
    writer.capabilities.emplace().mode = am::repository::StorageMode::full;
    auto reader = writer;
    reader.mode = am::library::Mode::read_only;
    reader.wal_limit_bytes = writer.wal_limit_bytes = 65536;
    // Only idle connections survive the writer. No transaction pins the WAL.
    auto idle = take(Library::open(root, reader));
    {
      auto seed = writer;
      seed.wal_limit_bytes *= 16;
      auto lib = take(Library::open(root, seed));
      auto db = am::db::Connection::borrow(lib.database(kind));
      take(db.exec("CREATE TABLE wal_probe(payload); INSERT INTO wal_probe VALUES(zeroblob(131072))"));
    }
    const auto size = fs::file_size(wal);
    ASSERT_GT(size, writer.wal_limit_bytes);
    auto check = [&](am::library::OpenOptions options) {
      auto lib = take(Library::open(root, options));
      auto db = am::db::Connection::borrow(lib.database(kind));
      auto row = take(db.prepare("SELECT length(payload) FROM wal_probe"));
      ASSERT_EQ(take(row.step()), am::db::Step::row);
      EXPECT_EQ(row.integer(0), 131072);
      EXPECT_EQ(take(lib.check_database(kind, am::library::DatabaseCheckLevel::quick)).status, "ok");
      if (options.mode == am::library::Mode::read_only || vfs.failures() == 0)
        EXPECT_EQ(fs::file_size(wal), size);
    };
    vfs.arm();
    check(reader);
    ASSERT_EQ(vfs.failures(), 0);
    check(writer);
    EXPECT_GT(vfs.failures(), 0);
    EXPECT_EQ(fs::file_size(wal), size);
    vfs.disarm();
    check(writer);
    EXPECT_LT(fs::file_size(wal), writer.wal_limit_bytes);
  }
}
