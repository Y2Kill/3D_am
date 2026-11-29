#include <gtest/gtest.h>
#include <stop_token>
#include "fault_world.hpp"
#include "am/storage/library/backup.hpp"

namespace {
using namespace fault_test;
std::int64_t count(sqlite3* raw) {
  auto statement = take(am::db::Connection::borrow(raw).prepare("SELECT count(*) FROM collections"));
  if (take(statement.step()) != am::db::Step::row) throw std::runtime_error("Missing count row");
  return statement.integer(0);
}
TEST(BackupDatabase, OnlineCopyReadsCommittedWalWithoutChangingTheSource) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  World world;
  auto library = take(am::library::Library::open(world.root, writable()));
  auto* raw = library.database(am::library::DatabaseKind::userdata);
  auto db = am::db::Connection::borrow(raw);
  take(db.exec("PRAGMA wal_autocheckpoint=0; INSERT INTO collections(coll_id,name,kind,created_at) "
               "VALUES('wal-only',hex(zeroblob(262144)),'favorites','2026-11-29T00:00:00Z')"));
  const auto source = world.root / ".am/userdata.sqlite";
  const auto wal = world.root / ".am/userdata.sqlite-wal";
  ASSERT_GT(fs::file_size(wal), 0);
  const auto original = hash(source), original_wal = hash(wal);
  const auto expected = count(raw);
  int calls = 0;
  am::library::DatabaseCopyOptions options;
  options.after_step = [&](int, int) -> am::Result<void> { ++calls; return {}; };
  const auto output = world.work / "copy.sqlite";
  ASSERT_TRUE(am::library::backup_database(raw, output, options));
  EXPECT_GT(calls, 1);
  const auto info = take(am::library::inspect_userdata(output, 1));
  EXPECT_EQ(info.schema_version, 1);
  auto copy = take(am::db::Connection::open(output, true));
  auto query = take(copy.prepare("SELECT count(*) FROM collections"));
  ASSERT_EQ(take(query.step()), am::db::Step::row);
  EXPECT_EQ(query.integer(0), expected);
  EXPECT_EQ(hash(source), original);
  EXPECT_EQ(hash(wal), original_wal);
}
TEST(BackupDatabase, RestoreUsesSqliteAndNeverOverwritesAnUnrelatedBackup) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  World world;
  auto library = take(am::library::Library::open(world.root, writable()));
  auto* raw = library.database(am::library::DatabaseKind::userdata);
  const auto output = world.work / "copy.sqlite";
  take(am::library::backup_database(raw, output));
  const auto original = hash(output);
  auto duplicate = am::library::backup_database(raw, output);
  ASSERT_FALSE(duplicate);
  EXPECT_EQ(duplicate.error().message_id, "am.backup.target_exists");
  EXPECT_EQ(hash(output), original);
  const auto destination = world.work / "new-library";
  take(am::library::Library::init(destination));
  take(am::library::restore_database(output, destination / ".am/userdata.sqlite"));
  EXPECT_EQ(take(am::library::inspect_userdata(destination / ".am/userdata.sqlite")).schema_version, 1);
  auto copy = take(am::db::Connection::open(destination / ".am/userdata.sqlite", true));
  auto query = take(copy.prepare("SELECT name FROM collections WHERE coll_id='confirmed'"));
  ASSERT_EQ(take(query.step()), am::db::Step::row);
  EXPECT_EQ(take(query.text(0)), "Favorite");
  EXPECT_FALSE(am::library::restore_database(output, output));
  EXPECT_EQ(hash(output), original);
}
TEST(BackupDatabase, CancellationBetweenPagesRollsBackAndLeavesSourceUnchanged) {
  RecordProperty("req", "K-118|K-120|ADR-0030");
  World world;
  auto library = take(am::library::Library::open(world.root, writable()));
  auto* raw = library.database(am::library::DatabaseKind::userdata);
  take(am::db::Connection::borrow(raw).exec("INSERT INTO collections(coll_id,name,kind,created_at) "
       "VALUES('large',hex(zeroblob(262144)),'favorites','2026-11-29T00:00:00Z')"));
  std::stop_source stop;
  am::library::DatabaseCopyOptions options;
  options.stop = stop.get_token();
  options.after_step = [&](int remaining, int) -> am::Result<void> {
    EXPECT_GT(remaining, 0);
    stop.request_stop(); return {};
  };
  const auto before = count(raw);
  auto copied = am::library::backup_database(raw, world.work / "cancelled.sqlite", options);
  ASSERT_FALSE(copied);
  EXPECT_EQ(copied.error().code, am::Errc::cancelled);
  EXPECT_EQ(count(raw), before);
  EXPECT_TRUE(am::library::inspect_userdata(raw, 1));
}
TEST(BackupDatabase, ClosedSnapshotNeverRestoresUnlistedWalPages) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  World world;
  auto library = take(am::library::Library::open(world.root, writable()));
  auto* raw = library.database(am::library::DatabaseKind::userdata);
  const auto expected = count(raw);
  const auto snapshot = world.work / "snapshot.sqlite";
  take(am::library::backup_database(raw, snapshot));
  auto extra = take(am::db::Connection::open(snapshot));
  take(extra.exec("PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=0"));
  const auto recorded_main = hash(snapshot);
  take(extra.exec("INSERT INTO collections(coll_id,name,kind,created_at) "
                   "VALUES('unlisted-wal','Unrecorded data','favorites','2026-11-29T00:00:00Z')"));
  ASSERT_GT(fs::file_size(fs::path(snapshot.string() + "-wal")), 0);
  EXPECT_EQ(hash(snapshot), recorded_main);
  const auto target = world.work / "restored-main-only";
  take(am::library::Library::init(target));
  take(am::library::restore_database(snapshot, target / ".am/userdata.sqlite"));
  auto restored = take(am::db::Connection::open(target / ".am/userdata.sqlite", true));
  auto query = take(restored.prepare("SELECT count(*) FROM collections"));
  ASSERT_EQ(take(query.step()), am::db::Step::row);
  EXPECT_EQ(query.integer(0), expected);
  EXPECT_EQ(hash(snapshot), recorded_main);
}
TEST(BackupDatabase, ActiveTemporaryDirectoryCannotBeCollectedAndLeaseLeavesNoFile) {
  RecordProperty("req", "K-118|K-120|ADR-0030");
  World world;
  const auto temporary = world.work / "temporary";
  fs::create_directory(temporary);
  {
    auto lease = take(am::library::lease_backup_directory(temporary));
    auto collector = am::library::lease_backup_directory(temporary, true);
    ASSERT_FALSE(collector);
    EXPECT_EQ(collector.error().code, am::Errc::locked);
    EXPECT_TRUE(fs::is_empty(temporary));
  }
  auto collector = am::library::lease_backup_directory(temporary, true);
  EXPECT_TRUE(collector);
  EXPECT_TRUE(fs::is_empty(temporary));
}
TEST(BackupDatabase, InitFromConfigPreservesIdentityUnknownKeysAndOriginalBytes) {
  RecordProperty("req", "K-119|ADR-0030");
  World world;
  const auto config = bytes(world.root / "am-library.toml") + "\n[future]\nkey = 'preserve exactly'\n";
  const auto expected = take(am::library::Library::parse_config(config));
  am::library::InitOptions options; options.config_toml = config;
  const auto root = world.work / "restored";
  const auto restored = take(am::library::Library::init(root, options));
  EXPECT_EQ(restored.library_id, expected.library_id);
  EXPECT_EQ(restored.created_at, expected.created_at);
  EXPECT_EQ(bytes(root / "am-library.toml"), config);
  options.config_toml = "format = 'invalid'";
  const auto invalid = world.work / "invalid";
  EXPECT_FALSE(am::library::Library::init(invalid, options));
  EXPECT_FALSE(fs::exists(invalid));
}
TEST(BackupDatabase, SnapshotOpeningAloneDoesNotValidatePayloadIntegrity) {
  RecordProperty("req", "K-118|ADR-0030");
  World world;
  auto library = take(am::library::Library::open(world.root, writable()));
  std::uint64_t offset = 0;
  {
    auto snapshot = take(library.assets().snapshot(world.asset.ref));
    for (const auto& entry : snapshot.archive().entries()) if (entry.raw_name.starts_with("content/")) {
      ASSERT_GT(entry.compressed_size, 1);
      offset = entry.data_offset + entry.compressed_size / 2; break;
    }
  }
  ASSERT_GT(offset, 0);
  {
    std::fstream file(am::paths::native(world.zip()), std::ios::in | std::ios::out | std::ios::binary);
    ASSERT_TRUE(file);
    file.seekg(static_cast<std::streamoff>(offset));
    char byte = 0; file.read(&byte, 1); byte ^= 0x40;
    file.seekp(static_cast<std::streamoff>(offset)); file.write(&byte, 1); file.flush();
    ASSERT_TRUE(file);
  }
  auto snapshot = library.assets().snapshot(world.asset.ref);
  ASSERT_TRUE(snapshot) << am::to_log_string(snapshot.error());
  auto full = am::repository::verify_snapshot(*snapshot);
  ASSERT_TRUE(full);
  bool damaged = full->error.has_value();
  for (const auto& entry : full->v4) damaged |= entry.status == am::repository::StreamStatus::failed;
  EXPECT_TRUE(damaged);
  const auto destination = world.work / "restoring";
  take(am::library::Library::init(destination));
  auto restored = take(am::library::Library::open(destination, writable()));
  auto ordinary = restored.assets().import_ready({world.zip(), {}, {}});
  ASSERT_FALSE(ordinary);
  EXPECT_EQ(ordinary.error().message_id, "am.repo.import_invalid");
  EXPECT_FALSE(fs::exists(asset_path(destination, world.asset.ref.asset_id)));
  am::repository::RestoreBackupRequest request;
  request.source = world.zip(); request.asset_id = world.asset.ref.asset_id;
  request.revision = snapshot->revision(); request.size = fs::file_size(world.zip());
  request.manifest_sha256 = snapshot->base().manifest_sha256;
  constexpr char hex[] = "0123456789abcdef";
  for (const auto byte : hash(world.zip())) {
    const auto value = std::to_integer<unsigned>(byte);
    request.sha256 += hex[value >> 4]; request.sha256 += hex[value & 15];
  }
  for (const auto* mismatch : {"sha256", "manifest_sha256", "revision", "size"}) {
    SCOPED_TRACE(mismatch);
    auto invalid = request;
    if (std::string_view(mismatch) == "sha256") invalid.sha256 = std::string(64,'0');
    else if (std::string_view(mismatch) == "manifest_sha256") invalid.manifest_sha256 = std::string(64,'0');
    else if (std::string_view(mismatch) == "revision") ++invalid.revision;
    else ++invalid.size;
    const auto rejected = restored.assets().restore_backup(invalid);
    ASSERT_FALSE(rejected);
    if (std::string_view(mismatch) == "size") {
      EXPECT_EQ(rejected.error().message_id,"am.repo.restore_backup_invalid");
    } else {
      EXPECT_EQ(rejected.error().message_id,"am.commit.verification_failed");
      ASSERT_TRUE(rejected.error().cause);
      EXPECT_EQ(rejected.error().cause->message_id,"am.repo.restore_backup_invalid");
    }
    EXPECT_FALSE(fs::exists(asset_path(destination,request.asset_id)));
    auto pending = take(am::db::Connection::borrow(restored.database(am::library::DatabaseKind::state)).prepare("SELECT count(*) FROM pending_ops"));
    ASSERT_EQ(take(pending.step()),am::db::Step::row); EXPECT_EQ(pending.integer(0),0);
    EXPECT_TRUE(fs::is_empty(destination/".am/.am-tmp"));
  }
  const auto created = take(restored.assets().restore_backup(request));
  EXPECT_EQ(created.revision, request.revision);
  EXPECT_EQ(hash(asset_path(destination, request.asset_id)), hash(world.zip()));
  auto occupied = restored.assets().restore_backup(request);
  ASSERT_FALSE(occupied);
  EXPECT_EQ(occupied.error().message_id, "am.repo.asset_id_exists");
  take(restored.assets().trash(created.ref));
  occupied = restored.assets().restore_backup(request);
  ASSERT_FALSE(occupied);
  EXPECT_EQ(occupied.error().message_id, "am.repo.asset_id_exists");
  EXPECT_EQ(hash(destination / "trash" / (request.asset_id + ".zip")), hash(world.zip()));
}
} // namespace
