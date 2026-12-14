#include <gtest/gtest.h>
#include <sqlite3.h>
#include <future>
#include <thread>
#include "fault_world.hpp"
#include "am/storage/library/backup.hpp"
#include "am/storage/db/commit_journal.hpp"

namespace {
using namespace fault_test;
using namespace std::chrono_literals;
using am::library::DatabaseKind;

am::library::OpenOptions opening(std::chrono::milliseconds wait = 2s) {
  auto options = writable(); options.sqlite_busy_wait = wait; return options;
}
am::repository::ChangeRequest change(World& world) {
  am::repository::ChangeRequest result;
  result.ref = world.asset.ref; result.expected_rev = 1;
  result.ops.push_back(am::repository::SetMetadata{"asset", "title", std::optional<Json>{std::in_place, "After contention"}});
  return result;
}
std::string scalar(am::db::Connection& db, std::string_view sql) {
  auto q = take(db.prepare(sql));
  if (take(q.step()) != am::db::Step::row) throw std::runtime_error("Missing scalar");
  return take(q.text(0));
}

TEST(SqliteBusy, ExtendedPrimaryCodesRemainLockedInBothMappers) {
  RecordProperty("req", "K-123");
  World world;
  auto library = take(am::library::Library::open(world.root, opening()));
  auto* raw = library.database(DatabaseKind::state);
  for (const int code : {SQLITE_BUSY, SQLITE_LOCKED, SQLITE_BUSY_RECOVERY, SQLITE_BUSY_SNAPSHOT,
                         SQLITE_BUSY_TIMEOUT, SQLITE_LOCKED_SHAREDCACHE, SQLITE_BUSY | 0x7f00}) {
    EXPECT_EQ(am::db::sqlite_error(raw, "am.db.step", code).code, am::Errc::locked) << code;
    const auto journal = am::db::state_journal_error(raw, code);
    EXPECT_EQ(journal.code, am::Errc::locked) << code;
    EXPECT_EQ(journal.message_id, "am.commit.journal_locked");
  }
  EXPECT_EQ(am::db::sqlite_error(raw, "am.db.step", SQLITE_IOERR).code, am::Errc::io_error);
  EXPECT_EQ(am::db::state_journal_error(raw, SQLITE_IOERR).message_id, "am.commit.journal_error");
}

TEST(SqliteBusy, OpeningRejectsNonpositiveBudgetsBeforeCreatingFiles) {
  RecordProperty("req", "K-123");
  World world;
  for (const auto wait : {0ms, -1ms}) {
    const auto absent = world.work / "absent";
    auto connection = am::db::Connection::open(absent, false, wait);
    ASSERT_FALSE(connection); EXPECT_EQ(connection.error().code, am::Errc::invalid_argument);
    EXPECT_FALSE(fs::exists(absent));
    auto journal = am::db::StateJournal::open(absent, wait);
    ASSERT_FALSE(journal); EXPECT_EQ(journal.error().code, am::Errc::invalid_argument);
    EXPECT_FALSE(fs::exists(absent));
    auto library = am::library::Library::open(world.root, opening(wait));
    ASSERT_FALSE(library); EXPECT_EQ(library.error().code, am::Errc::invalid_argument);
    am::repository::RepositoryOptions options;
    options.library_id = world.asset.ref.library_id;
    options.sqlite_busy_wait = wait;
    auto repo = am::repository::AssetRepository::open_isolated(absent, options);
    ASSERT_FALSE(repo); EXPECT_EQ(repo.error().code, am::Errc::invalid_argument);
  }
}

TEST(SqliteBusy, StateWriterReleaseLetsCreateAndMetadataChangeCommit) {
  RecordProperty("req", "K-123");
  for (const bool creating : {true, false}) {
    World world;
    auto catalog = take(am::catalog::Catalog::open(world.root, opening()));
    auto holder = take(am::db::Connection::open(world.root / ".am/state.sqlite"));
    take(holder.exec("BEGIN IMMEDIATE"));
    auto writer = std::async(std::launch::async, [&] {
      return creating ? catalog.create(request(world.source)) : catalog.change(change(world));
    });
    EXPECT_EQ(writer.wait_for(200ms), std::future_status::timeout);
    take(holder.exec("COMMIT"));
    const auto result = take(writer.get());
    EXPECT_EQ(result.change.revision, creating ? 1u : 2u);
    EXPECT_TRUE(result.warnings.empty());
    am::catalog::LibraryVerifyOptions full; full.level = am::catalog::LibraryVerifyLevel::full;
    const auto verified = take(catalog.verify(full));
    EXPECT_EQ(verified.corrupt, 0u); EXPECT_EQ(verified.unreadable, 0u); EXPECT_EQ(verified.database_failed, 0u);
    EXPECT_TRUE(fs::is_empty(world.root / ".am/.am-tmp"));
  }
}

TEST(SqliteBusy, LargePositiveBudgetDoesNotOverflowTheClockComparison) {
  RecordProperty("req", "K-123");
  World world;
  auto holder = take(am::db::Connection::open(world.root / ".am/state.sqlite"));
  auto connection = take(am::db::Connection::open(world.root / ".am/state.sqlite", false,
                                                 std::chrono::milliseconds::max()));
  take(holder.exec("BEGIN IMMEDIATE"));
  bool committed = false;
  std::jthread release([held = std::move(holder), &committed]() mutable {
    std::this_thread::sleep_for(200ms);
    committed = static_cast<bool>(held.exec("COMMIT"));
  }); // Closing held also releases the reservation if COMMIT fails.
  const auto result = connection.exec("DELETE FROM op_log WHERE code='never'");
  release.join();
  ASSERT_TRUE(result) << am::to_log_string(result.error());
  EXPECT_TRUE(committed);
}

TEST(SqliteBusy, DefaultWritableCatalogOpeningWaitsForAStateWriter) {
  RecordProperty("req", "K-123");
  World world;
  auto holder = take(am::db::Connection::open(world.root / ".am/state.sqlite"));
  take(holder.exec("BEGIN IMMEDIATE"));
  bool committed = false;
  std::jthread release([held = std::move(holder), &committed]() mutable {
    std::this_thread::sleep_for(200ms);
    committed = static_cast<bool>(held.exec("COMMIT"));
  });
  // Only capabilities are overridden; SQLite uses the default opening budget.
  auto catalog = am::catalog::Catalog::open(world.root, writable());
  release.join();
  ASSERT_TRUE(catalog) << am::to_log_string(catalog.error());
  EXPECT_TRUE(committed);
  EXPECT_EQ(take(catalog->library().assets().snapshot(world.asset.ref)).revision(), 1u);
  EXPECT_TRUE(fs::is_empty(world.root / ".am/.am-tmp"));
}

TEST(SqliteBusy, ExpiredJournalBudgetLeavesZipUntouchedAndRetryRecovers) {
  RecordProperty("req", "K-123");
  for (const bool creating : {true, false}) {
    World world;
    auto catalog = take(am::catalog::Catalog::open(world.root, opening(150ms)));
    auto holder = take(am::db::Connection::open(world.root / ".am/state.sqlite"));
    const auto original = bytes(world.zip());
    take(holder.exec("BEGIN IMMEDIATE"));
    const auto start = std::chrono::steady_clock::now();
    auto failed = creating ? catalog.create(request(world.source)) : catalog.change(change(world));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, am::Errc::locked);
    EXPECT_EQ(failed.error().message_id, "am.repo.locked");
    EXPECT_EQ(failed.error().root_cause().message_id, "am.commit.journal_locked");
    EXPECT_GE(elapsed, 150ms);
    EXPECT_EQ(bytes(world.zip()), original);
    EXPECT_TRUE(fs::is_empty(world.root / ".am/.am-tmp"));
    take(holder.exec("ROLLBACK"));
    const auto recovered = take(catalog.library().assets().recover());
    EXPECT_TRUE(recovered.empty());
    auto journal = take(am::db::StateJournal::open(world.root, 150ms));
    EXPECT_TRUE(take(journal->list()).empty());
    const auto retried = take(creating ? catalog.create(request(world.source)) : catalog.change(change(world)));
    EXPECT_EQ(retried.change.revision, creating ? 1u : 2u);
    am::catalog::LibraryVerifyOptions full; full.level = am::catalog::LibraryVerifyLevel::full;
    const auto verified = take(catalog.verify(full));
    EXPECT_EQ(verified.corrupt, 0u); EXPECT_EQ(verified.unreadable, 0u); EXPECT_EQ(verified.database_failed, 0u);
  }
}

TEST(SqliteBusy, EachLibraryDatabaseAndReopenedIndexUsesTheInstanceBudget) {
  RecordProperty("req", "K-123");
  World world;
  auto library = take(am::library::Library::open(world.root, opening(150ms)));
  take(library.reset_index());
  for (const auto& [kind, name] : {std::pair{DatabaseKind::state, "state"},
                                  std::pair{DatabaseKind::userdata, "userdata"},
                                  std::pair{DatabaseKind::index, "index"}}) {
    auto holder = take(am::db::Connection::open(world.root / ".am" / (std::string(name) + ".sqlite")));
    take(holder.exec("BEGIN IMMEDIATE"));
    auto borrowed = am::db::Connection::borrow(library.database(kind));
    const auto start = std::chrono::steady_clock::now();
    const auto blocked = borrowed.exec("BEGIN IMMEDIATE");
    const auto elapsed = std::chrono::steady_clock::now() - start;
    ASSERT_FALSE(blocked) << name; EXPECT_EQ(blocked.error().code, am::Errc::locked);
    EXPECT_GE(elapsed, 150ms);
    // A diagnostic guard, not a latency norm: catches accidentally using the 10 s default.
    EXPECT_LT(elapsed, 5s);
    take(holder.exec("COMMIT"));
    take(borrowed.exec("BEGIN IMMEDIATE; ROLLBACK"));
  }
}

TEST(SqliteBusy, StandaloneConnectionKeepsItsBudgetThroughMoveAndDeferredClose) {
  RecordProperty("req", "K-123");
  World world;
  auto holder = take(am::db::Connection::open(world.root / ".am/state.sqlite"));
  auto connection = take(am::db::Connection::open(world.root / ".am/state.sqlite", false, 150ms));
  auto moved = std::move(connection);
  auto statement = take(moved.prepare("DELETE FROM op_log WHERE code='never'"));
  take(holder.exec("BEGIN IMMEDIATE"));
  const auto start = std::chrono::steady_clock::now();
  auto result = statement.step();
  ASSERT_FALSE(result); EXPECT_EQ(result.error().code, am::Errc::locked);
  EXPECT_GE(std::chrono::steady_clock::now() - start, 150ms);
  take(holder.exec("COMMIT"));
  EXPECT_EQ(take(statement.step()), am::db::Step::done);
  auto retained = [&] {
    auto temporary = take(am::db::Connection::open(world.root / ".am/state.sqlite", false, 150ms));
    return take(temporary.prepare("SELECT 1"));
  }(); // A deferred close must also keep callback storage safe until finalize.
  EXPECT_EQ(take(retained.step()), am::db::Step::row);
  EXPECT_EQ(retained.integer(0), 1);
}

TEST(SqliteBusy, IndexWriterReleaseLetsCatalogCreateIndexItsCommittedZip) {
  RecordProperty("req", "K-123");
  World world;
  auto catalog = take(am::catalog::Catalog::open(world.root, opening()));
  auto holder = take(am::db::Connection::open(world.root / ".am/index.sqlite"));
  take(holder.exec("BEGIN IMMEDIATE"));
  auto writer = std::async(std::launch::async, [&] { return catalog.create(request(world.source)); });
  EXPECT_EQ(writer.wait_for(200ms), std::future_status::timeout);
  take(holder.exec("COMMIT"));
  const auto result = take(writer.get()); EXPECT_TRUE(result.warnings.empty());
  EXPECT_EQ(take(catalog.indexer().count()), 2);
  auto index = am::db::Connection::borrow(catalog.library().database(DatabaseKind::index));
  EXPECT_EQ(scalar(index, "SELECT count(*) FROM assets WHERE asset_id='" + result.change.ref.asset_id + "'"), "1");
}

TEST(SqliteBusy, UserdataWriterReleaseLetsMergeUserdataApplyItsPlan) {
  RecordProperty("req", "K-119|K-120|K-123|ADR-0030");
  World world;
  auto library = take(am::library::Library::open(world.root, opening()));
  auto* target = library.database(DatabaseKind::userdata);
  const auto source = world.work / "userdata.snapshot";
  take(am::library::backup_database(target, source));
  auto holder = take(am::db::Connection::open(world.root / ".am/userdata.sqlite"));
  take(holder.exec("UPDATE collections SET name='Target'; BEGIN IMMEDIATE"));
  std::promise<void> started; auto reached = started.get_future();
  am::library::UserdataMergeOptions restoring;
  restoring.on_conflict = "backup"; restoring.yes = true;
  restoring.before_apply = [&]() -> am::Result<void> { started.set_value(); return {}; };
  auto writer = std::async(std::launch::async, [&] { return am::library::merge_userdata(target, source, restoring); });
  EXPECT_EQ(reached.wait_for(5s), std::future_status::ready);
  EXPECT_EQ(writer.wait_for(200ms), std::future_status::timeout);
  take(holder.exec("COMMIT"));
  const auto merged = take(writer.get());
  EXPECT_TRUE(merged.committed);
  EXPECT_EQ(merged.updated, 1u);
  EXPECT_EQ(scalar(holder, "SELECT name FROM collections"), "Favorite");
}
}  // namespace
