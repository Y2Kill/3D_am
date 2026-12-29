#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include "fault_vfs.hpp"
#include "am/application/catalog_session.hpp"
#include <iostream>

#include <algorithm>
#include <fstream>
#include <functional>
#include <future>
#include <latch>
#include <map>
#include <semaphore>
#include <set>
#include <utility>

#include "am/application/library_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/indexer.hpp"

namespace {
namespace fs = std::filesystem;
namespace cat = am::catalog;
namespace lib = am::library;
namespace repo = am::repository;
template <class T>
T value(am::Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(r).value();
}
void value(am::Result<void> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
}
std::string bytes(const fs::path& p) {
  std::ifstream f(am::paths::native(p), std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
void write(const fs::path& p, const std::string& s) {
  std::ofstream f(am::paths::native(p), std::ios::binary);
  f << s;
  if (!f) throw std::runtime_error("Test write failed");
}
std::string hash(const fs::path& p) {
  auto h = value(am::asset_zip::Sha256::create());
  auto s = bytes(p);
  value(h.update(std::as_bytes(std::span(s))));
  auto digest = value(h.finish());
  return std::string(reinterpret_cast<const char*>(digest.data()), digest.size());
}
lib::OpenOptions options(lib::Mode mode = lib::Mode::read_write) {
  lib::OpenOptions o;
  o.mode = mode;
  o.capabilities.emplace();
  o.capabilities->mode = repo::StorageMode::full;
  return o;
}
fs::path fresh() {
  auto parent = fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT));
  fs::create_directories(parent);
  auto root = parent / am::Uuid::v7().to_string();
  value(lib::Library::init(root));
  return root;
}
fs::path asset_path(const fs::path& root, std::string_view id) {
  return root / "assets" / std::string(id.substr(34)) / (std::string(id) + ".zip");
}
repo::CreateRequest request(const std::string& title) {
  repo::CreateRequest r;
  r.metadata = repo::Json{{"title", title}};
  return r;
}
std::string scalar(lib::Library& l, const std::string& sql) {
  auto c = am::db::Connection::borrow(l.database(lib::DatabaseKind::index));
  auto s = value(c.prepare(sql));
  value(s.step());
  return value(s.text(0));
}
std::string fixture(const std::string& name) {
  repo::ContainerContents contents;
  repo::ContainerVerifyOptions o;
  o.streams = false;
  value(repo::verify_container(fs::path(AM_GOLDEN_FIXTURES) / name / "asset.zip", o, &contents));
  return contents.manifest_text;
}
std::map<fs::path, std::string> snapshot(const fs::path& root, bool zips_only = false) {
  std::map<fs::path, std::string> out;
  for (const auto& e : fs::recursive_directory_iterator(root))
    if (e.is_regular_file()) {
      const auto name = e.path().filename().string();
      if (name.ends_with(".sqlite-wal") || name.ends_with(".sqlite-shm")) continue;
      if (!zips_only || e.path().extension() == ".zip") out.emplace(e.path().lexically_relative(root), hash(e.path()));
    }
  return out;
}
}  // namespace
TEST(OnlineRebuild, InterruptedWalReads) {
  RecordProperty("req", "K-61|K-112");
  using Clock = std::chrono::steady_clock;
  fault_test::FullVfs trace("index.sqlite");
  for (const std::string mode : {"alone", "idle", "snapshot"}) {
    const auto root = fresh();
    const auto wal = root / ".am/index.sqlite-wal";
    auto size = [&] { return fs::exists(wal) ? fs::file_size(wal) : 0; };
    std::optional<lib::Library> reader;
    auto writable = options();
    writable.wal_limit_bytes = 65536;
    {
      auto owner = value(cat::Catalog::open(root, writable));
      value(owner.create(request("needle")));
      if (mode != "alone") {
        reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
        if (mode == "snapshot") {
          value(am::db::Connection::borrow(reader->database(lib::DatabaseKind::index)).exec("BEGIN"));
          EXPECT_EQ(scalar(*reader, "SELECT title FROM assets"), "needle");
        }
      }
      std::stop_source stop;
      cat::OnlineRebuildOptions run;
      run.stop = stop.get_token();
      run.checkpoint = [&](std::string_view stage) {
        if (stage != "batch") return;
        // A few MiB of disposable pages instead of thousands of ZIPs.
        auto db = am::db::Connection::borrow(owner.library().database(lib::DatabaseKind::index));
        value(db.exec("INSERT INTO build_meta VALUES('probe',zeroblob(8388608))"));
        stop.request_stop();
      };
      auto result = owner.rebuild_online(run);
      ASSERT_FALSE(result);
      EXPECT_EQ(result.error().code, am::Errc::cancelled);
      if (mode == "snapshot") {
        EXPECT_GT(size(), writable.wal_limit_bytes);
        EXPECT_EQ(scalar(*reader, "SELECT title FROM assets"), "needle");
      } else EXPECT_EQ(size(), 0u);
      std::cout << mode << " after cancellation=" << size();
    }
    std::cout << " after writer close=" << size();
    reader.reset();
    std::cout << " after reader close=" << size() << '\n';
    const auto before = bytes(wal);
    auto measure = [&](const char* label, auto open) {
      trace.wal_bytes = 0;
      trace.wal_headers = 0;
      const auto start = Clock::now();
      open();
      const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
      std::cout << label << " us=" << us << " WAL headers=" << trace.wal_headers.load()
                << " bytes=" << trace.wal_bytes.load() << '\n';
    };
    // Same opening sequence as inspect(), readJobs(), AssetListModel::prepare.
    std::shared_ptr<lib::Library> inspected;
    measure("inspect", [&] { value(am::application::inspect_library(root, &inspected)); });
    if (mode == "snapshot") EXPECT_EQ(trace.wal_headers.load(), 1);
    measure("jobs", [&] {
      auto jobs = value(cat::Catalog::open(root, options(lib::Mode::read_only)));
      value(jobs.job_store().list());
    });
    EXPECT_EQ(trace.wal_headers.load(), 0);
    measure("page", [&] {
      auto session = value(am::application::CatalogSession::open(root));
      value(session.page({{"v",1},{"scope","library"},{"trash","exclude"},{"where",nullptr},
                          {"sort",{{"key","title"},{"dir","asc"}}}}));
    });
    EXPECT_EQ(trace.wal_headers.load(), 0);
    inspected.reset();
    EXPECT_TRUE(bytes(wal) == before);
    measure("writer", [&] {
      auto owner = value(cat::Catalog::open(root, writable));
      EXPECT_LT(size(), writable.wal_limit_bytes);
      if (mode == "snapshot") EXPECT_EQ(trace.wal_headers.load(), 1);
      EXPECT_EQ(scalar(owner.library(), "SELECT title FROM fts_assets WHERE fts_assets MATCH 'needle'"), "needle");
    });
  }
}

TEST(OnlineRebuild, TrimAfterFailureAndRetryAtClose) {
  RecordProperty("req", "K-61|K-112");
  const auto root = fresh();
  const auto wal = root / ".am/index.sqlite-wal";
  auto writable = options();
  writable.wal_limit_bytes = 65536;
  std::optional<lib::Library> idle;
  {
    auto owner = value(cat::Catalog::open(root, writable));
    value(owner.create(request("retained")));
    idle = value(lib::Library::open(root, options(lib::Mode::read_only)));
    cat::OnlineRebuildOptions run;
    run.checkpoint = [](std::string_view step) {
      if (step == "publishing") throw am::Error::make(am::Errc::io_error, "Injected failure");
    };
    EXPECT_FALSE(owner.rebuild_online(run));
    EXPECT_EQ(fs::file_size(wal), 0u);
    EXPECT_EQ(value(owner.indexer().rebuild()).indexed, 1u);
    EXPECT_EQ(fs::file_size(wal), 0u);
    auto db = am::db::Connection::borrow(idle->database(lib::DatabaseKind::index));
    value(db.exec("BEGIN"));
    EXPECT_EQ(scalar(*idle, "SELECT title FROM assets"), "retained");
    EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
    EXPECT_GT(fs::file_size(wal), writable.wal_limit_bytes);
    EXPECT_EQ(scalar(*idle, "SELECT title FROM assets"), "retained");
    value(db.exec("COMMIT"));
  }
  EXPECT_LT(fs::file_size(wal), writable.wal_limit_bytes);
  EXPECT_EQ(scalar(*idle, "PRAGMA quick_check"), "ok");
}

TEST(OnlineRebuild, RetryBlockedTruncationBelowTheOpeningThreshold) {
  RecordProperty("req", "K-61|K-112");
  const auto root = fresh();
  const auto wal = root / ".am/index.sqlite-wal";
  const auto writable = options();
  std::optional<lib::Library> reader;
  {
    auto owner = value(cat::Catalog::open(root, writable));
    value(owner.create(request("retained")));
    reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
    auto db = am::db::Connection::borrow(reader->database(lib::DatabaseKind::index));
    value(db.exec("BEGIN"));
    EXPECT_EQ(scalar(*reader, "SELECT title FROM assets"), "retained");
    EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
    EXPECT_GT(fs::file_size(wal), 0u);
    ASSERT_LT(fs::file_size(wal), writable.wal_limit_bytes);
    value(db.exec("COMMIT"));
  }
  // The idle read connection prevents SQLite's last-close cleanup.
  EXPECT_EQ(fs::file_size(wal), 0u);
  EXPECT_EQ(scalar(*reader, "SELECT title FROM assets"), "retained");
}

TEST(OnlineRebuild, SwapRollbackAndExactSchemaAfterReopen) {
  RecordProperty("req", "K-68|K-112");
  const auto root = fresh();
  const auto schema = "SELECT group_concat(line,';') FROM (SELECT quote(name)||quote(type)||quote(tbl_name)||"
                      "quote(sql) AS line FROM sqlite_schema ORDER BY name)";
  std::string baseline;
  {
    auto owner = value(cat::Catalog::open(root, options()));
    value(owner.create(request("previous")));
    auto& lib = owner.library();
    am::db::IndexStore store(lib.database(lib::DatabaseKind::index));
    baseline = scalar(lib, schema);
    value(store.create_shadow());
    const auto both = scalar(lib, schema);
    auto failed = store.publish_shadow("test", [] { throw std::runtime_error("rollback"); });
    ASSERT_FALSE(failed);
    EXPECT_EQ(scalar(lib, schema), both);
    EXPECT_EQ(scalar(lib, "PRAGMA writable_schema"), "0");
    EXPECT_EQ(scalar(lib, "SELECT title FROM fts_assets WHERE fts_assets MATCH 'previous'"), "previous");
    value(store.publish_shadow("test"));
    EXPECT_EQ(value(store.count()), 0);
    EXPECT_EQ(scalar(lib, "PRAGMA writable_schema"), "0");
    EXPECT_EQ(scalar(lib, "SELECT count(*) FROM old_assets"), "1");
  }
  {
    auto lib = value(am::library::Library::open(root, options()));
    EXPECT_EQ(scalar(lib, schema), baseline);
    EXPECT_EQ(scalar(lib, "PRAGMA integrity_check"), "ok");
    EXPECT_EQ(scalar(lib, "PRAGMA foreign_keys"), "1");
    EXPECT_EQ(scalar(lib, "SELECT count(*) FROM pragma_foreign_key_check"), "0");
    am::db::IndexStore store(lib.database(lib::DatabaseKind::index));
    value(store.create_shadow());
    auto db = am::db::Connection::borrow(lib.database(lib::DatabaseKind::index));
    value(db.exec("DROP INDEX build_asset_lsh_asset"));
    EXPECT_FALSE(store.publish_shadow("test"));
    EXPECT_EQ(scalar(lib, "PRAGMA writable_schema"), "0");
  }
  auto reopened = value(lib::Library::open(root, options()));
  EXPECT_EQ(scalar(reopened, schema), baseline);
}

TEST(OnlineRebuild, BatchRollbackAndReplacementKeepLiveSearch) {
  RecordProperty("req", "K-68|K-112");
  auto owner = value(cat::Catalog::open(fresh(), options()));
  value(owner.create(request("live")));
  auto& lib = owner.library();
  am::db::IndexStore store(lib.database(lib::DatabaseKind::index));
  EXPECT_GT(value(store.shadow_space()), 0u);
  value(store.create_shadow());
  const auto raw = fixture("pos-full");
  repo::VerificationReport verified;
  verified.v1 = verified.v2 = verified.v3 = repo::CheckStatus::passed;
  auto row = value(cat::Indexer::map(value(am::manifest::parse_manifest(raw)), raw, {"x.zip", "1", 0, false}, verified));
  EXPECT_FALSE(store.shadow_batch(std::array{row, row}));
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM build_assets"), "0");
  value(store.shadow_batch(std::span(&row, 1)));
  row.summary.title = "replacement";
  value(store.shadow_batch(std::span(&row, 1), std::array{row.summary.asset_id}));
  EXPECT_EQ(scalar(lib, "SELECT title FROM fts_assets WHERE fts_assets MATCH 'live'"), "live");
  value(store.publish_shadow("test"));
  value(store.discard_shadow(true));
  EXPECT_EQ(scalar(lib, "SELECT title FROM fts_assets WHERE fts_assets MATCH 'replacement'"), "replacement");
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM fts_names"), std::to_string(row.names.size()));
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM asset_lsh INDEXED BY asset_lsh_asset"), "32");
  EXPECT_EQ(scalar(lib, "PRAGMA integrity_check"), "ok");
}

TEST(OnlineRebuild, CheckpointsRunOutsideCommitsAndDefaultsReturn) {
  RecordProperty("req", "K-68|K-112");
  const auto root = fresh();
  auto opened = value(lib::Library::open(root, options()));
  auto db = am::db::Connection::borrow(opened.database(lib::DatabaseKind::index));
  const auto file = root / ".am/index.sqlite";
  value(db.exec("CREATE TABLE build_probe(x)"));
  const auto fill = "INSERT INTO build_probe VALUES(zeroblob(1048576))";
  {
    am::db::DeferredCheckpoints checkpoints(opened.database(lib::DatabaseKind::index));
    const auto before = std::filesystem::file_size(file);
    for (int i = 0; i < 8; ++i) value(db.exec(fill));  // Twice the automatic threshold.
    EXPECT_EQ(std::filesystem::file_size(file), before);
    checkpoints.run();
    EXPECT_EQ(std::filesystem::file_size(file), before);  // Below the deferred threshold.
    checkpoints.run(true);
    EXPECT_GT(std::filesystem::file_size(file), before + 8 * 1048576);
  }
  EXPECT_EQ(scalar(opened, "PRAGMA wal_autocheckpoint"), "1000");
  EXPECT_EQ(scalar(opened, "SELECT count(*) FROM build_probe"), "8");
  EXPECT_EQ(scalar(opened, "PRAGMA integrity_check"), "ok");
}

TEST(OnlineRebuild, WriterCommitsBetweenBatchesAndReplayMatchesRebuild) {
  RecordProperty("req", "K-68|K-112");
  const auto root = fresh();
  auto owner = value(cat::Catalog::open(root, options()));
  const auto first = value(owner.create(request("BeforeTitle"))).change.ref;
  const auto removed = value(owner.create(request("removed"))).change.ref;
  const auto moved = value(owner.create(request("moved"))).change.ref;
  const auto restored = value(owner.create(request("restored"))).change.ref;
  value(owner.trash(restored));
  auto& lib = owner.library();
  const auto instance = "SELECT value FROM meta WHERE key='index_instance'";
  const auto original = scalar(lib, instance);
  cat::OnlineRebuildOptions run;
  cat::RebuildTimings times;
  run.timings = &times;
  run.batch_size = 4;
  bool committed = false;
  run.checkpoint = [&](std::string_view point) {
    if (point != "batch") return;
    EXPECT_FALSE(owner.rebuild_online());
    auto writer = std::async(std::launch::async, [&] {
      repo::ChangeRequest change;
      change.ref = first;
      change.expected_rev = 1;
      repo::SetMetadata title;
      title.field = "title";
      title.value.emplace("AfterTitle");
      change.ops.emplace_back(title);
      auto result = value(owner.change(change));
      EXPECT_TRUE(result.warnings.empty());
      EXPECT_EQ(result.change.revision, 2u);
      EXPECT_TRUE(value(owner.create(request("new"))).warnings.empty());
      EXPECT_TRUE(value(owner.trash(removed)).warnings.empty());
      EXPECT_TRUE(value(owner.purge(removed)).warnings.empty());
      EXPECT_TRUE(value(owner.trash(moved)).warnings.empty());
      EXPECT_TRUE(value(owner.restore(restored)).warnings.empty());
    });
    writer.get();
    EXPECT_EQ(scalar(lib, instance), original);
    EXPECT_EQ(scalar(lib, "SELECT title FROM fts_assets WHERE fts_assets MATCH 'AfterTitle'"), "AfterTitle");
    EXPECT_EQ(scalar(lib, "SELECT title FROM build_fts_assets WHERE build_fts_assets MATCH 'BeforeTitle'"), "BeforeTitle");
    committed = true;
  };
  const auto result = value(owner.rebuild_online(run));
  EXPECT_TRUE(committed);
  EXPECT_EQ(value(lib.assets().snapshot(first)).revision(), 2u);
  EXPECT_EQ(result.indexed, 4u);
  EXPECT_TRUE(result.skipped.empty());
  EXPECT_NE(scalar(lib, instance), original);
  EXPECT_EQ(times.rechecked, 5u);
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM fts_assets WHERE fts_assets MATCH 'BeforeTitle'"), "0");
  EXPECT_EQ(scalar(lib, "SELECT title FROM fts_assets WHERE fts_assets MATCH 'AfterTitle'"), "AfterTitle");
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM assets WHERE in_trash=1 AND title='moved'"), "1");
  const auto actual = value(owner.indexer().list(true));
  value(owner.indexer().rebuild());
  EXPECT_EQ(value(owner.indexer().list(true)), actual);
}

TEST(OnlineRebuild, SpaceAndCancellationLeaveNoWorkingTables) {
  RecordProperty("req", "K-68|K-112");
  auto owner = value(cat::Catalog::open(fresh(), options()));
  value(owner.create(request("unchanged")));
  auto& lib = owner.library();
  const auto generation = "SELECT value FROM meta WHERE key='index_generation'";
  const auto before = scalar(lib, generation);
  cat::OnlineRebuildOptions run;
  bool started = false;
  run.checkpoint = [&](std::string_view) { started = true; };
  run.available_bytes = 0;
  auto denied = owner.rebuild_online(run);
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id, "am.storage.insufficient_space");
  EXPECT_FALSE(started);
  run.available_bytes.reset();
  std::stop_source cancel;
  run.stop = cancel.get_token();
  run.checkpoint = [&](std::string_view point) {
    if (point == "publishing") cancel.request_stop();
  };
  auto stopped = owner.rebuild_online(run);
  ASSERT_FALSE(stopped);
  EXPECT_EQ(stopped.error().code, am::Errc::cancelled);
  EXPECT_EQ(scalar(lib, generation), before);
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM sqlite_schema WHERE name GLOB 'build_*' OR name GLOB 'old_*'"), "0");
  EXPECT_EQ(scalar(lib, "PRAGMA foreign_keys"), "1");
  EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
  // Tables left by a failed reclamation must not block the next run.
  am::db::IndexStore store(lib.database(lib::DatabaseKind::index));
  value(store.create_shadow());
  value(store.publish_shadow("test"));
  value(store.create_shadow());
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM sqlite_schema WHERE name IN ('build_meta','old_meta')"), "2");
  EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM sqlite_schema WHERE name GLOB 'build_*' OR name GLOB 'old_*'"), "0");
}

TEST(OnlineRebuild, ExclusiveBuildMatchesBatchesAndRollsBackOnCancel) {
  RecordProperty("req", "K-68|K-112");
  auto owner = value(cat::Catalog::open(fresh(), options()));
  for (const auto* title : {"first", "second", "third"}) value(owner.create(request(title)));
  const auto damaged = value(owner.create(request("damaged"))).change.ref;
  auto& lib = owner.library();
  am::db::IndexStore store(lib.database(lib::DatabaseKind::index));
  value(store.mark({damaged.asset_id, "corrupt", "stream", {}, true}));
  const auto generation = "SELECT value FROM meta WHERE key='index_generation'";
  const auto before = scalar(lib, generation);
  const auto expected = value(owner.indexer().list(true));
  cat::OnlineRebuildOptions run;
  run.exclusive = true;
  run.batch_size = 1;
  std::stop_source cancel;
  run.stop = cancel.get_token();
  run.checkpoint = [&](std::string_view point) {
    if (point == "batch") cancel.request_stop();
  };
  auto stopped = owner.rebuild_online(run);
  ASSERT_FALSE(stopped);
  EXPECT_EQ(stopped.error().code, am::Errc::cancelled);
  EXPECT_EQ(scalar(lib, generation), before);
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM sqlite_schema WHERE name GLOB 'build_*' OR name GLOB 'old_*'"), "0");
  run.stop = {};
  run.checkpoint = {};
  EXPECT_EQ(value(owner.rebuild_online(run)).indexed, 4u);
  EXPECT_EQ(value(owner.indexer().list(true)), expected);
  EXPECT_EQ(scalar(lib, "SELECT health_detail FROM assets WHERE stream_damage=1"), "stream");
  EXPECT_EQ(scalar(lib, "PRAGMA integrity_check"), "ok");
  // The connection is usable for ordinary writes and small batches again.
  EXPECT_TRUE(value(owner.create(request("later"))).warnings.empty());
  EXPECT_EQ(value(owner.rebuild_online()).indexed, 5u);
}

TEST(OnlineRebuild, LateDamageAndImageProjectionFollowCurrentZip) {
  RecordProperty("req", "K-68|K-112");
  auto owner = value(cat::Catalog::open(fresh(), options()));
  auto& lib = owner.library();
  auto a = value(owner.create(request("damaged"))).change.ref;
  auto b = value(owner.create(request("stale"))).change.ref;
  auto image = value(owner.create(request("image"))).change.ref;
  am::db::IndexStore store(lib.database(lib::DatabaseKind::index));
  cat::OnlineRebuildOptions run;
  run.checkpoint = [&](std::string_view point) {
    if (point != "batch") return;
    value(store.mark({a.asset_id, "corrupt", "stream", {}, true}));
    value(store.mark({b.asset_id, "corrupt", "stale", am::db::IndexStat{"1", 1, "old", false}, true}));
    auto hash = value(lib.assets().snapshot(image)).base().manifest_sha256;
    value(owner.project_images(image.asset_id, hash, {{"file", "sha", 12, 23, 4, 5, 1}}));
  };
  value(owner.rebuild_online(run));
  EXPECT_EQ(scalar(lib, "SELECT health_detail FROM assets WHERE stream_damage=1 AND health='corrupt'"), "stream");
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM assets WHERE stream_damage=1"), "1");
  EXPECT_EQ(scalar(lib, "SELECT count(*) FROM image_hashes WHERE phash=12 AND dhash=23"), "1");
}

namespace {
void replace_title(cat::Catalog& owner, const repo::AssetRef& ref) {
  repo::ChangeRequest change;
  change.ref = ref;
  change.expected_rev = 1;
  repo::SetMetadata title;
  title.field = "title";
  title.value.emplace("replacement");
  change.ops.emplace_back(title);
  EXPECT_TRUE(value(owner.change(change)).warnings.empty());
}
void expect_checked(const cat::LibraryVerifyReport& report, std::size_t count) {
  EXPECT_EQ(report.total, count);
  EXPECT_EQ(report.checked, count);
  EXPECT_EQ(report.items.size(), count);
  EXPECT_EQ(report.ok + report.warn + report.corrupt + report.unsupported + report.unreadable, count);
  EXPECT_EQ(report.unreadable, 0u);
  EXPECT_EQ(report.corrupt, 0u);
  EXPECT_TRUE(report.index_updated);
}
}  // namespace

TEST(LibraryVerify, FollowsCurrentVersionAndLocationBeforeRead) {
  RecordProperty("req", "K-22|K-68");
  for (const std::string action : {"edit", "trash", "restore", "purge", "exclude"}) {
    SCOPED_TRACE(action);
    const auto root = fresh();
    auto owner = value(cat::Catalog::open(root, options()));
    const auto ref = value(owner.create(request("old"))).change.ref;
    if (action == "purge" || action == "restore") value(owner.trash(ref));
    cat::LibraryVerifyOptions verify;
    verify.include_trash = action != "exclude";
    bool changed = false;
    std::size_t last_done = 0, last_total = 0;
    verify.progress = [&](auto done, auto total) {
      last_done = done;
      last_total = total;
      if (changed) return;
      changed = true;
      EXPECT_EQ(done, 0u);
      EXPECT_EQ(total, 1u);
      if (action == "edit") replace_title(owner, ref);
      else if (action == "restore") value(owner.restore(ref));
      else if (action == "purge") value(owner.purge(ref));
      else value(owner.trash(ref));
    };
    const auto report = value(owner.verify(verify));
    const bool excluded = action == "purge" || action == "exclude";
    expect_checked(report, excluded ? 0u : 1u);
    EXPECT_EQ(last_done, report.checked);
    EXPECT_EQ(last_total, report.total);
    if (!excluded) {
      ASSERT_EQ(report.items.size(), 1u);
      EXPECT_EQ(report.items[0].in_trash, action == "trash");
      EXPECT_EQ(report.items[0].path.starts_with("trash/"), action == "trash");
    }
    if (action == "edit") EXPECT_EQ(scalar(owner.library(), "SELECT title FROM assets"), "replacement");
    EXPECT_FALSE(value(owner.indexer().rebuild_required()));
  }
}

TEST(LibraryVerify, StaleRepairsCannotOverwriteEditMovePurgeOrRebuild) {
  RecordProperty("req", "K-22|K-68|K-112");
  for (const std::string action : {"edit", "trash", "restore", "purge", "rebuild", "file", "row"}) {
    SCOPED_TRACE(action);
    const auto root = fresh();
    auto owner = value(cat::Catalog::open(root, options()));
    const auto ref = value(owner.create(request("old"))).change.ref;
    if (action == "purge" || action == "restore") value(owner.trash(ref));
    am::db::IndexStore store(owner.library().database(lib::DatabaseKind::index));
    const am::db::IndexMark mark{ref.asset_id, "corrupt", "before", {}, false};
    value(store.mark(mark));
    cat::LibraryVerifyOptions verify;
    verify.progress = [&](auto done, auto) {
      if (!done) return;
      if (action == "edit") replace_title(owner, ref);
      else if (action == "restore") value(owner.restore(ref));
      else if (action == "purge") value(owner.purge(ref));
      else if (action == "trash") value(owner.trash(ref));
      else if (action == "rebuild") {
        value(owner.rebuild_online());
        value(store.mark(mark));  // Identical row, different index instance.
      } else if (action == "row") {
        value(store.mark({ref.asset_id, "corrupt", "newer", {}, false}));
      } else {
        // Even matching size, timestamp and index row cannot identify a replaced file.
        const auto path = asset_path(root, ref.asset_id);
        const auto time = fs::last_write_time(path);
        fs::rename(path, root / "old.zip");
        write(path, bytes(root / "old.zip"));
        fs::last_write_time(path, time);
      }
    };
    expect_checked(value(owner.verify(verify)), 1);
    const auto rows = value(store.sync_state());
    EXPECT_FALSE(value(owner.indexer().rebuild_required()));
    if (action == "purge") {
      EXPECT_TRUE(rows.empty());
      continue;
    }
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].in_trash, action == "trash");
    if (action == "edit") {
      EXPECT_EQ(rows[0].revision, 2);
      EXPECT_EQ(scalar(owner.library(), "SELECT title FROM assets"), "replacement");
    } else if (action == "file" || action == "rebuild" || action == "row") {
      EXPECT_EQ(rows[0].health_detail, action == "row" ? "newer" : "before");
    } else EXPECT_EQ(rows[0].health, "ok");
  }
}

TEST(LibraryVerify, OpenZipAllowsBackupReplacementAndOnlineRebuild) {
  RecordProperty("req", "K-22|K-68|K-112|K-119");
  const auto root = fresh();
  std::binary_semaphore opened(0), resume(0);
  constexpr auto timeout = std::chrono::minutes(2);  // Deadlock guard only.
  std::thread::id reader;
  int reads = 0;
  cat::IndexerHooks hooks;
  hooks.after_read = [&](const fs::path&) {
    if (std::this_thread::get_id() == reader && ++reads == 1) {
      opened.release();
      EXPECT_TRUE(resume.try_acquire_for(timeout));
    }
  };
  auto owner = value(cat::Catalog::open(root, options(), hooks));
  const auto ref = value(owner.create(request("old"))).change.ref;
  auto pass = std::async(std::launch::async, [&] {
    reader = std::this_thread::get_id();
    return owner.verify();
  });
  ASSERT_TRUE(opened.try_acquire_for(timeout));
  auto writer = std::async(std::launch::async, [&] {
    auto& assets = owner.library().assets();
    auto epoch = value(assets.begin_backup_epoch());
    ASSERT_EQ(epoch.sources().size(), 1u);
    EXPECT_EQ(epoch.sources().front().ref, ref);
    if (!epoch.fallback()) EXPECT_EQ(value(assets.snapshot(epoch.sources().front())).revision(), 1u);
    epoch.release();
    replace_title(owner, ref);
    EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
  });
  const auto finished = writer.wait_for(timeout);
  resume.release();
  writer.get();
  EXPECT_EQ(finished, std::future_status::ready);
  expect_checked(value(pass.get()), 1);
  EXPECT_EQ(reads, 2);
  EXPECT_EQ(scalar(owner.library(), "SELECT title FROM assets"), "replacement");
}

TEST(LibraryVerify, PurgeWhileTrashHandleIsOpenDoesNotReportDamage) {
  RecordProperty("req", "K-22|K-68");
  const auto root = fresh();
  std::function<void()> purge;
  cat::IndexerHooks hooks;
  hooks.after_read = [&](const fs::path&) {
    if (purge) std::exchange(purge, {})();
  };
  auto owner = value(cat::Catalog::open(root, options(), hooks));
  const auto ref = value(owner.create(request("old"))).change.ref;
  value(owner.trash(ref));
  purge = [&] { value(owner.purge(ref)); };
  expect_checked(value(owner.verify()), 0);
  EXPECT_FALSE(purge);
  EXPECT_EQ(value(owner.indexer().count()), 0);
}

TEST(LibraryVerify, RebuildFlagSetDuringPassPreventsRepairs) {
  RecordProperty("req", "K-22|K-112");
  const auto root = fresh();
  auto owner = value(cat::Catalog::open(root, options()));
  const auto ref = value(owner.create(request("old"))).change.ref;
  am::db::IndexStore store(owner.library().database(lib::DatabaseKind::index));
  value(store.mark({ref.asset_id, "corrupt", "before", {}, false}));
  cat::LibraryVerifyOptions verify;
  verify.progress = [&](auto done, auto) { if (done) value(owner.indexer().mark_rebuild_required()); };
  const auto report = value(owner.verify(verify));
  EXPECT_FALSE(report.index_updated);
  EXPECT_TRUE(value(owner.indexer().rebuild_required()));
  EXPECT_EQ(scalar(owner.library(), "SELECT health_detail FROM assets"), "before");
}

TEST(LibraryVerify, PersistentDamageIsReportedAndIndexedAfterRetry) {
  RecordProperty("req", "K-22");
  const auto root = fresh();
  auto owner = value(cat::Catalog::open(root, options()));
  const auto ref = value(owner.create(request("broken"))).change.ref;
  write(asset_path(root, ref.asset_id), "broken");
  const auto report = value(owner.verify());
  EXPECT_EQ(report.total, 1u);
  EXPECT_EQ(report.checked, 1u);
  EXPECT_EQ(report.corrupt, 1u);
  EXPECT_TRUE(report.index_updated);
  EXPECT_EQ(scalar(owner.library(), "SELECT health FROM assets"), "corrupt");
}

TEST(OnlineRebuild, ConcurrentReplacementWhileBuilderStillHoldsOldZip) {
  RecordProperty("req", "K-68|K-112");
  const auto root = fresh();
  repo::AssetRef ref;
  {
    auto seed = value(cat::Catalog::open(root, options()));
    ref = value(seed.create(request("old"))).change.ref;
  }
  std::promise<void> opened, resume;
  auto release = resume.get_future();
  const auto builder = std::this_thread::get_id();
  bool held = false;
  cat::IndexerHooks hooks;
  hooks.after_read = [&](const fs::path&) {
    if (std::this_thread::get_id() != builder || held) return;
    held = true;
    opened.set_value();
    if (release.wait_for(std::chrono::seconds(60)) != std::future_status::ready)
      throw std::runtime_error("Concurrent writer did not finish");
  };
  auto owner = value(cat::Catalog::open(root, options(), hooks));
  auto writer = std::async(std::launch::async, [&] {
    // Hypothesis: guard a failed rebuild that never reaches the read barrier.
    if (opened.get_future().wait_for(std::chrono::seconds(60)) != std::future_status::ready)
      throw std::runtime_error("Builder did not open ZIP");
    repo::ChangeRequest change;
    change.ref = ref;
    change.expected_rev = 1;
    repo::SetMetadata title;
    title.field = "title";
    title.value.emplace("replacement");
    change.ops.emplace_back(title);
    auto changed = owner.change(change);
    resume.set_value();
    return changed;
  });
  const auto result = owner.rebuild_online();
  const auto changed = value(writer.get());
  EXPECT_TRUE(changed.warnings.empty());
  EXPECT_TRUE(held);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->indexed, 1u);
  EXPECT_EQ(value(owner.library().assets().snapshot(ref)).revision(), 2u);
  EXPECT_EQ(scalar(owner.library(), "SELECT title FROM fts_assets WHERE fts_assets MATCH 'replacement'"), "replacement");
}

TEST(Indexer, FormatsRespectStoredIdsAndOnlyInferForContent) {
  RecordProperty("req", "K-7|ADR-0039");
  auto doc = value(am::manifest::parse_manifest(fixture("pos-full")));
  auto& files = doc.known()["files"];
  files[0].erase("type");
  files[1]["type"] = {{"id", "jpeg"}, {"by", "user"}};
  repo::VerificationReport report;
  report.v1 = report.v2 = report.v3 = repo::CheckStatus::passed;
  const auto formats = [&] {
    return value(cat::Indexer::map(doc, value(am::manifest::write_manifest(doc)),
                                  {"assets/test.zip", "1", 0, false}, report));
  };
  auto mapped = formats();
  EXPECT_EQ(mapped.formats, R"(["stl","jpeg"])");
  EXPECT_FALSE(mapped.files[0].type_id);
  EXPECT_EQ(mapped.files[1].type_id, "jpeg");
  files[0]["storage_path"] = "extensions/example/data.pdf";
  EXPECT_EQ(formats().formats, R"(["jpeg"])");
  files[2]["type"] = {{"id", "jpg"}, {"by", "user"}};
  EXPECT_EQ(formats().formats, R"(["jpeg","jpg"])");
}

TEST(Indexer, FormatRefreshRollsBackAndRespectsNewerRegistry) {
  RecordProperty("req", "K-7|ADR-0039");
  auto catalog = value(cat::Catalog::open(fresh(), options()));
  value(catalog.create(request("first")));
  value(catalog.create(request("second")));
  auto& library = catalog.library();
  am::db::IndexStore store(library.database(lib::DatabaseKind::index));
  value(store.set_meta("file_types_version", "0"));
  const auto generation = value(store.get_meta("index_generation"));
  unsigned calls = 0;
  const auto project = [&](std::string_view) -> am::Result<std::string> {
    if (++calls == 2) return am::Error::make(am::Errc::io_error, "Injected projection failure");
    return std::string(R"(["stl"])");
  };
  EXPECT_FALSE(store.refresh_formats(project));
  ASSERT_EQ(calls, 2u);
  EXPECT_EQ(value(store.get_meta("file_types_version")), "0");
  EXPECT_EQ(value(store.get_meta("index_generation")), generation);
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM assets WHERE formats='[]'"), "2");
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_formats"), "0");
  value(store.set_meta("file_types_version", "10"));
  value(store.refresh_formats(project));
  EXPECT_EQ(calls, 2u);
  EXPECT_EQ(value(store.get_meta("file_types_version")), "10");
}

TEST(Indexer, WriterRefreshesOldFormatsOnceWithoutAssetAccess) {
  RecordProperty("req", "K-7|ADR-0039");
  const auto root = fresh();
  const auto raw = fixture("pos-full");
  const auto doc = value(am::manifest::parse_manifest(raw));
  const auto target = asset_path(root, doc.known()["asset"]["id"].get<std::string>());
  fs::create_directories(target.parent_path());
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-full/asset.zip", target);
  const std::string generation = "SELECT value FROM meta WHERE key='index_generation'";
  const std::string version = "SELECT value FROM meta WHERE key='file_types_version'";
  int before = 0;
  {
    auto writer = value(cat::Catalog::open(root, options()));
    value(writer.indexer().rebuild());
    auto& library = writer.library();
    EXPECT_EQ(scalar(library, version), "1");
    before = std::stoi(scalar(library, generation));
    auto db = am::db::Connection::borrow(library.database(lib::DatabaseKind::index));
    value(db.exec("DELETE FROM meta WHERE key='file_types_version'; DELETE FROM asset_formats;"
                  "UPDATE assets SET formats='[]'"));
  }
  fs::rename(target, root / "absent");
  {
    auto reader = value(cat::Catalog::open(root, options(lib::Mode::read_only)));
    EXPECT_EQ(scalar(reader.library(), "SELECT formats FROM assets"), "[]");
  }
  {
    auto writer = value(cat::Catalog::open(root, options()));
    auto& library = writer.library();
    EXPECT_EQ(scalar(library, version), "1");
    EXPECT_EQ(scalar(library, "SELECT formats FROM assets"), R"(["mesh.stl.binary"])");
    EXPECT_EQ(scalar(library, "SELECT type_id FROM asset_formats"), "mesh.stl.binary");
    EXPECT_EQ(scalar(library, "SELECT manifest_json FROM assets"), raw);
    EXPECT_EQ(std::stoi(scalar(library, generation)), before + 1);
  }
  // T-084: the writable open also pruned the empty asset directory.
  EXPECT_FALSE(fs::exists(target.parent_path()));
  fs::create_directories(target.parent_path());
  fs::rename(root / "absent", target);
  auto writer = value(cat::Catalog::open(root, options()));
  EXPECT_EQ(std::stoi(scalar(writer.library(), generation)), before + 1);
  cat::LibraryVerifyOptions full;
  full.level = cat::LibraryVerifyLevel::full;
  const auto report = value(writer.verify(full));
  EXPECT_EQ(report.ok, 1u);
  EXPECT_FALSE(report.database_failed);
}

TEST(Indexer, GoldenFullMapsEverySupportedTableAndNames) {
  RecordProperty("req", "K-3|K-7|ADR-0037");
  const auto root = fresh();
  const auto raw = fixture("pos-full");
  auto doc = value(am::manifest::parse_manifest(raw));
  const auto id = doc.known()["asset"]["id"].get<std::string>();
  const auto target = asset_path(root, id);
  fs::create_directories(target.parent_path());
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-full/asset.zip", target);
  auto library = value(lib::Library::open(root, options()));
  cat::Indexer index(root, library);
  auto rebuilt = value(index.rebuild());
  EXPECT_EQ(rebuilt.indexed, 1u);
  EXPECT_TRUE(rebuilt.skipped.empty());
  for (const auto& [table, count] : std::map<std::string, std::string>{{"assets", "1"},
                                                                       {"files", "3"},
                                                                       {"input_entries", "3"},
                                                                       {"input_objects", "1"},
                                                                       {"sources", "1"},
                                                                       {"asset_tags", "2"},
                                                                       {"asset_categories", "1"},
                                                                       {"asset_fields", "3"},
                                                                       {"fts_assets", "1"},
                                                                       {"fts_names", "5"}})
    EXPECT_EQ(scalar(library, "SELECT count(*) FROM " + table), count) << table;
  for (const auto* table : {"image_hashes", "mesh_features", "fts_docs", "suggestions"})
    EXPECT_EQ(scalar(library, "SELECT count(*) FROM " + std::string(table)), "0");
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_minhash"), "1");
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_lsh"), "32");
  EXPECT_EQ(scalar(library, "SELECT manifest_json FROM assets"), raw);
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_formats"), "1");
  EXPECT_EQ(scalar(library, "SELECT type_id FROM asset_formats"), "mesh.stl.binary");
  EXPECT_EQ(scalar(library, "SELECT title FROM assets"), "Forest Dragon + Base");
  EXPECT_EQ(scalar(library, "SELECT primary_preview FROM assets"), "4a5ad0ca-eb13-45b3-893b-907c1ba8377f");
  EXPECT_EQ(scalar(library, "SELECT path FROM asset_categories"), "[\"Figures\",\"Anime\"]");
  EXPECT_EQ(scalar(library, "SELECT tag FROM asset_tags WHERE tag_key='fox'"), "FOX");
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM fts_assets WHERE fts_assets MATCH 'ExampleLab'"), "1");
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM fts_names WHERE fts_names MATCH 'Hips'"), "2");
  EXPECT_FALSE(value(index.rebuild_required()));
}
TEST(Indexer, ExactPluginFragmentsAndNumericLexemesArePreserved) {
  RecordProperty("req", "K-3|K-7|ADR-0037");
  const auto raw = fixture("pos-exact-numbers");
  auto doc = value(am::manifest::parse_manifest(raw));
  repo::VerificationReport report;
  report.v1 = report.v2 = report.v3 = repo::CheckStatus::passed;
  auto mapped = value(cat::Indexer::map(doc, raw, {"assets/test.zip", "18446744073709551615", 0, false}, report));
  EXPECT_EQ(mapped.zip_size, "18446744073709551615");
  std::size_t plugins = 0;
  for (const auto& f : mapped.fields)
    if (f.type_id && f.type_id->starts_with("plugin:")) {
      ++plugins;
      ASSERT_TRUE(f.txt);
      EXPECT_FALSE(f.num);
      EXPECT_NE(f.txt->find("12345678901234567890.000000000000000001"), std::string::npos);
      EXPECT_NE(f.txt->find("1e400"), std::string::npos);
      EXPECT_NE(raw.find(*f.txt), std::string::npos);
    }
  EXPECT_EQ(plugins, 3u);
  auto json = doc.known();
  json.erase("extensions");
  json["groups"] = repo::Json::array();
  json["files"] = repo::Json::array();
  json["asset"]["metadata"]["custom_values"] =
      repo::Json::array({{{"field_id", "user:integer"}, {"value", "-9223372036854775808"}},
                         {{"field_id", "user:decimal"}, {"value", "12345678901234567890.000000000000000001"}}});
  json["field_definitions"] =
      repo::Json::array({{{"id", "user:integer"}, {"type", "integer"}}, {{"id", "user:decimal"}, {"type", "decimal"}}});
  const auto numeric = json.dump();
  auto numbers = value(am::manifest::parse_manifest(numeric));
  mapped = value(cat::Indexer::map(numbers, numeric, {"test.zip", "1", 0, false}, report));
  ASSERT_EQ(mapped.fields.size(), 2u);
  EXPECT_EQ(mapped.fields[0].txt, "-9223372036854775808");
  EXPECT_TRUE(mapped.fields[0].num);
  EXPECT_EQ(mapped.fields[1].txt, "12345678901234567890.000000000000000001");
  EXPECT_TRUE(mapped.fields[1].num);
  const auto root = fresh();
  auto library = value(lib::Library::open(root, options()));
  am::db::IndexStore store(library.database(lib::DatabaseKind::index));
  value(store.replace(mapped));
  EXPECT_EQ(scalar(library, "SELECT txt FROM asset_fields WHERE field_id='user:decimal'"), *mapped.fields[1].txt);
  mapped.summary.asset_id = am::Uuid::v4().to_string();
  mapped.fields.clear();
  mapped.rel_path = "plugin.zip";
  auto original = value(cat::Indexer::map(doc, raw, {"exact.zip", "1", 0, false}, report));
  value(store.replace(original));
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_fields WHERE type_id LIKE 'plugin:%' AND num IS NULL"), "3");
}
TEST(Indexer, Uint64OverflowAndUnrepresentableNumericFilter) {
  RecordProperty("req", "K-3|ADR-0037");
  auto json = repo::Json::parse(fixture("pos-full"));
  json["files"][0]["size_bytes"] = "18446744073709551615";
  json["files"][1]["size_bytes"] = "18446744073709551615";
  json["inputs"][0]["entries"][0]["size_bytes"] = "18446744073709551615";
  json["inputs"][0]["objects"][0]["size_bytes"] = "18446744073709551615";
  const auto raw = json.dump();
  auto doc = value(am::manifest::parse_manifest(raw));
  repo::VerificationReport report;
  report.v1 = report.v2 = report.v3 = repo::CheckStatus::passed;
  auto record = value(cat::Indexer::map(doc, raw, {"test.zip", "1", 0, false}, report));
  EXPECT_FALSE(record.summary.content_bytes);
  EXPECT_EQ(record.summary.health, "warn");
  ASSERT_TRUE(record.health_detail);
  EXPECT_NE(record.health_detail->find("content_bytes_overflow"), std::string::npos);
  EXPECT_EQ(record.files[0].size, "18446744073709551615");
  EXPECT_EQ(record.files[1].size, "18446744073709551615");
  const auto root = fresh();
  auto library = value(lib::Library::open(root, options()));
  am::db::IndexStore store(library.database(lib::DatabaseKind::index));
  record.zip_size = "18446744073709551615";
  value(store.replace(record));
  EXPECT_EQ(scalar(library, "SELECT typeof(zip_size)||':'||zip_size FROM assets"), "text:18446744073709551615");
  EXPECT_EQ(scalar(library, "SELECT size FROM files ORDER BY length(size) DESC,size DESC LIMIT 1"),
            "18446744073709551615");
  EXPECT_EQ(scalar(library, "SELECT size FROM input_entries ORDER BY length(size) DESC,size DESC LIMIT 1"),
            "18446744073709551615");
  EXPECT_EQ(scalar(library, "SELECT size FROM input_objects"), "18446744073709551615");
  EXPECT_EQ(scalar(library, "SELECT content_bytes IS NULL FROM assets"), "1");
  json["asset"]["metadata"]["custom_values"] =
      repo::Json::array({{{"field_id", "wide"}, {"value", std::string(400, '9')}}});
  json["field_definitions"] = repo::Json::array({{{"id", "wide"}, {"type", "decimal"}}});
  json["files"] = repo::Json::array();
  json["groups"] = repo::Json::array();
  const auto wide = json.dump();
  auto wide_doc = value(am::manifest::parse_manifest(wide));
  auto wide_record = value(cat::Indexer::map(wide_doc, wide, {"test.zip", "1", 0, false}, report));
  EXPECT_FALSE(wide_record.fields[0].num);
  EXPECT_EQ(wide_record.fields[0].txt, std::string(400, '9'));
}
TEST(Indexer, VolumesCategorySegmentsUnitsAndHealth) {
  RecordProperty("req", "K-3|K-7|ADR-0037");
  auto j = repo::Json::parse(fixture("pos-full"));
  j["inputs"][0]["completeness"] = "unknown";
  auto& object = j["inputs"][0]["objects"][0];
  object["kind"] = "multivolume_archive";
  object["volumes"] =
      repo::Json::array({{{"index", 0}, {"name", "folder/archive.part1.rar"}, {"size_bytes", "18446744073709551615"}},
                         {{"index", 1}, {"name", "archive.part2.rar"}, {"missing", true}}});
  j["asset"]["metadata"]["categories"] = repo::Json::array({{{"path", repo::Json::array({"A/B", "C"})}}});
  j["field_definitions"][0]["type"] = "decimal";
  j["asset"]["metadata"]["custom_values"][0]["value"] = "1.500";
  j["asset"]["metadata"]["custom_values"][0]["unit"] = "mm";
  const auto raw = j.dump();
  auto doc = value(am::manifest::parse_manifest(raw));
  repo::VerificationReport report;
  report.v1 = report.v2 = report.v3 = repo::CheckStatus::passed;
  auto record = value(cat::Indexer::map(doc, raw, {"x.zip", "1", 0, false}, report));
  EXPECT_TRUE(record.incomplete);
  ASSERT_EQ(record.objects.size(), 2u);
  EXPECT_EQ(record.objects[0].volume_index, 0);
  EXPECT_EQ(record.objects[0].name, "archive.part1.rar");
  EXPECT_EQ(record.objects[0].size, "18446744073709551615");
  EXPECT_EQ(record.objects[1].volume_index, 1);
  EXPECT_FALSE(record.objects[1].size);
  EXPECT_EQ(record.categories, (std::vector<std::string>{"[\"A/B\",\"C\"]"}));
  EXPECT_EQ(record.fields[0].txt, "1.500");
  EXPECT_EQ(record.fields[0].unit, "mm");
  EXPECT_EQ(record.fields[0].num, 1.5);
  report.v3_findings.push_back(
      {"sample", am::manifest::FindingSeverity::warning, "/asset", "am.catalog.error", "test warning"});
  record = value(cat::Indexer::map(doc, raw, {"x.zip", "1", 0, false}, report));
  EXPECT_EQ(record.summary.health, "warn");
  EXPECT_EQ(record.health_detail, "am.catalog.error");
  report.v3 = repo::CheckStatus::failed;
  record = value(cat::Indexer::map(doc, raw, {"x.zip", "1", 0, false}, report));
  EXPECT_EQ(record.summary.health, "corrupt");
  report.error = am::Error::make(am::Errc::unsupported, "test unsupported").id("am.catalog.error");
  record = value(cat::Indexer::map(doc, raw, {"x.zip", "1", 0, false}, report));
  EXPECT_EQ(record.summary.health, "corrupt");
  report.error.reset();
  report.v3 = repo::CheckStatus::not_performed;
  report.format_support = repo::FormatSupport::newer_minor;
  report.v2 = repo::CheckStatus::not_applicable_newer_minor;
  auto unverified = cat::Indexer::map(doc, raw, {"x.zip", "1", 0, false}, report);
  ASSERT_TRUE(unverified);
  EXPECT_EQ(unverified->summary.health, "warn");
  EXPECT_EQ(unverified->health_detail, "am.catalog.newer_minor");
  EXPECT_TRUE(unverified->files.empty());
  EXPECT_FALSE(unverified->primary_preview);
}
TEST(Indexer, V3CorruptKeepsSummaryAndAssetFtsWithoutChildRows) {
  RecordProperty("req", "K-3|K-6");
  const auto root = fresh();
  const auto raw = fixture("neg-v3-unique_ids");
  auto doc = value(am::manifest::parse_manifest(raw));
  const auto id = doc.known()["asset"]["id"].get<std::string>();
  const auto path = asset_path(root, id);
  fs::create_directories(path.parent_path());
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-full/asset.zip", path);
  auto library = value(lib::Library::open(root, options()));
  value(library.assets().create(request("Other healthy asset")));
  cat::Indexer index(root, library);
  EXPECT_EQ(value(index.rebuild()).indexed, 2u);
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM files WHERE asset_id='" + id + "'"), "3");
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "neg-v3-unique_ids/asset.zip", path,
                fs::copy_options::overwrite_existing);
  const auto before = hash(path);
  const auto rebuilt = value(index.rebuild());
  EXPECT_EQ(rebuilt.indexed, 2u);
  EXPECT_TRUE(rebuilt.skipped.empty());
  EXPECT_FALSE(value(index.rebuild_required()));
  const auto condition = " WHERE asset_id='" + id + "'";
  EXPECT_EQ(scalar(library, "SELECT health FROM assets" + condition), "corrupt");
  EXPECT_EQ(scalar(library, "SELECT health_detail FROM assets" + condition), "am.manifest.unique_ids");
  EXPECT_EQ(scalar(library, "SELECT primary_preview IS NULL FROM assets" + condition), "1");
  EXPECT_EQ(scalar(library, "SELECT file_count FROM assets" + condition), std::to_string(doc.known()["files"].size()));
  EXPECT_EQ(scalar(library, "SELECT manifest_json FROM assets" + condition), raw);
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_formats" + condition), "1");
  EXPECT_EQ(scalar(library, "SELECT type_id FROM asset_formats" + condition), "mesh.stl.binary");
  for (const auto* table : {"files", "input_entries", "input_objects", "sources", "asset_tags", "asset_categories",
                            "asset_fields", "fts_names"}) {
    EXPECT_EQ(scalar(library, "SELECT count(*) FROM " + std::string(table) + condition), "0") << table;
  }
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM fts_assets" + condition + " AND fts_assets MATCH 'Forest'"), "1");
  value(index.update({library.config().library_id, id}));
  EXPECT_EQ(scalar(library, "SELECT count(*) FROM files" + condition), "0");
  EXPECT_EQ(hash(path), before);
}
TEST(Indexer, EntireGoldenCorpusRebuildsUsingExpectedValidationLevels) {
  RecordProperty("req", "K-3|K-6");
  const auto corpus = fs::path(AM_GOLDEN_FIXTURES);
  std::vector<fs::path> cases;
  for (const auto& e : fs::directory_iterator(corpus)) {
    if (e.is_directory() && fs::exists(e.path() / "expected.json")) cases.push_back(e.path());
  }
  std::sort(cases.begin(), cases.end());
  ASSERT_EQ(cases.size(), 79u);
  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.filename().string());
    const auto expected = repo::Json::parse(bytes(test_case / "expected.json"));
    const auto check = std::find_if(expected["checks"].begin(), expected["checks"].end(),
                                    [](const auto& c) { return c["command"] == "validate"; });
    ASSERT_NE(check, expected["checks"].end());
    const auto& levels = (*check)["json"];
    const auto zip = test_case / "asset.zip";
    const auto original_hash = hash(zip);
    repo::ContainerContents contents;
    repo::ContainerVerifyOptions verify;
    verify.streams = false;
    auto validation = repo::verify_container(zip, verify, &contents);
    std::string id = am::Uuid::v4().to_string();
    if (contents.document) {
      const auto& known = contents.document->known();
      if (known.contains("asset") && known["asset"].is_object() && known["asset"].contains("id") &&
          known["asset"]["id"].is_string()) {
        const auto candidate = known["asset"]["id"].template get<std::string>();
        auto parsed = am::Uuid::parse_canonical(candidate);
        if (parsed && parsed->version() == 4 && (parsed->bytes()[8] & 0xc0) == 0x80) id = candidate;
      }
    }
    // The published cases deliberately reuse AssetIDs. Isolate every case so
    // duplicate-library-ID handling cannot hide a projection failure.
    const auto root = fresh();
    const auto target = asset_path(root, id);
    fs::create_directories(target.parent_path());
    fs::copy_file(zip, target);
    auto library = value(lib::Library::open(root, options()));
    cat::Indexer index(root, library);
    const auto rebuilt = value(index.rebuild());
    const auto rows = value(index.list(true));
    EXPECT_FALSE(value(index.rebuild_required()));
    const bool newer =
        levels.value("v2", "") == "not_applicable_newer_minor" && levels.value("format_support", "") == "newer_minor";
    if (levels.value("v1", "") == "passed" && (levels.value("v2", "") == "passed" || newer)) {
      ASSERT_TRUE(validation);
      ASSERT_TRUE(contents.document);
      ASSERT_EQ(rebuilt.indexed, 1u);
      EXPECT_TRUE(rebuilt.skipped.empty());
      ASSERT_EQ(rows.size(), 1u);
      if (levels.value("v3", "") == "failed" || newer) {
        EXPECT_EQ(rows[0].health, newer ? "warn" : "corrupt");
        if (newer) {
          EXPECT_EQ(scalar(library, "SELECT health_detail FROM assets"), "am.catalog.newer_minor");
          if (test_case.filename() == "pos-newer-minor") {
            EXPECT_EQ(scalar(library, "SELECT count(*) FROM asset_formats"), "0");
          }
        }
        for (const auto* table : {"files", "input_entries", "input_objects", "sources", "asset_tags",
                                  "asset_categories", "asset_fields", "fts_names"})
          EXPECT_EQ(scalar(library, "SELECT count(*) FROM " + std::string(table)), "0") << table;
        EXPECT_EQ(scalar(library, "SELECT primary_preview IS NULL FROM assets"), "1");
      } else {
        EXPECT_TRUE(rows[0].health == "ok" || rows[0].health == "warn");
      }
      EXPECT_EQ(scalar(library, "SELECT count(*) FROM fts_assets"), "1");
      EXPECT_EQ(scalar(library, "SELECT manifest_json FROM assets"), contents.manifest_text);
    } else {
      EXPECT_EQ(rebuilt.indexed, 0u);
      EXPECT_TRUE(rows.empty());
      ASSERT_EQ(rebuilt.skipped.size(), 1u);
      EXPECT_FALSE(rebuilt.skipped[0].message_id.empty());
    }
    EXPECT_EQ(hash(zip), original_hash);
    EXPECT_EQ(hash(target), original_hash);
  }
}
TEST(Indexer, RebuildReportsConflictsAndPreservesUserdataAndZips) {
  RecordProperty("req", "K-7|ADR-0007");
  const auto root = fresh();
  std::vector<repo::AssetRef> refs;
  {
    auto library = value(lib::Library::open(root, options()));
    for (int i = 0; i < 4; ++i)
      refs.push_back(value(library.assets().create(request("Asset " + std::to_string(i)))).ref);
    auto userdata = am::db::Connection::borrow(library.database(lib::DatabaseKind::userdata));
    value(userdata.exec("CREATE TABLE sentinel(n); INSERT INTO sentinel VALUES('preserved')"));
  }
  fs::copy_file(asset_path(root, refs[0].asset_id), root / "trash" / (refs[0].asset_id + ".zip"));
  fs::rename(asset_path(root, refs[3].asset_id), root / "trash" / (refs[3].asset_id + ".zip"));
  const auto bad = am::Uuid::v4().to_string();
  fs::create_directories(asset_path(root, bad).parent_path());
  write(asset_path(root, bad), "invalid ZIP");
  const auto mismatch = am::Uuid::v4().to_string();
  fs::create_directories(asset_path(root, mismatch).parent_path());
  fs::copy_file(asset_path(root, refs[0].asset_id), asset_path(root, mismatch));
  write(root / "assets/foreign.txt", "keep");
  write(root / "trash/ignored.txt", "keep");
  const auto userdata_before = hash(root / ".am/userdata.sqlite");
  const auto zip_before = snapshot(root, true);
  {
    auto library = value(lib::Library::open(root, options()));
    cat::Indexer index(root, library);
    const auto result = value(index.rebuild());
    EXPECT_EQ(result.indexed, 4u);
    ASSERT_EQ(result.skipped.size(), 3u);
    EXPECT_EQ(result.ignored.size(), 2u);
    std::set<std::string> reasons;
    for (const auto& s : result.skipped) reasons.insert(s.reason);
    EXPECT_EQ(reasons, (std::set<std::string>{"unreadable", "id_mismatch", "duplicate_id"}));
    EXPECT_EQ(value(index.list()).size(), 3u);
    EXPECT_EQ(value(index.list(true)).size(), 4u);
    EXPECT_FALSE(value(index.rebuild_required()));
    EXPECT_EQ(scalar(library, "SELECT count(*) FROM assets WHERE in_trash=1"), "1");
  }
  EXPECT_EQ(hash(root / ".am/userdata.sqlite"), userdata_before);
  EXPECT_EQ(snapshot(root, true), zip_before);
}
TEST(Indexer, DeletedIndexRebuildRestoresSameRows) {
  RecordProperty("req", "K-7|ADR-0007");
  const auto root = fresh();
  std::vector<am::db::IndexSummary> rows;
  {
    auto library = value(lib::Library::open(root, options()));
    for (int i = 0; i < 3; ++i) value(library.assets().create(request(std::to_string(i))));
    cat::Indexer index(root, library);
    value(index.rebuild());
    rows = value(index.list(true));
  }
  fs::remove(root / ".am/index.sqlite");
  {
    auto library = value(lib::Library::open(root, options()));
    cat::Indexer index(root, library);
    EXPECT_TRUE(value(index.rebuild_required()));
    value(index.rebuild());
    EXPECT_EQ(value(index.list(true)), rows);
  }
}
TEST(Indexer, CancelRebuildBeforeCommitLeavesRetryableIndex) {
  RecordProperty("req", "K-7|ADR-0007|ADR-0052");
  const auto root = fresh();
  auto library = value(lib::Library::open(root, options()));
  for (int i = 0; i < 3; ++i) value(library.assets().create(request(std::to_string(i))));
  cat::Indexer index(root, library);
  value(index.mark_rebuild_required());
  std::stop_source stop;
  std::vector<std::size_t> progress;
  auto result = index.rebuild({stop.get_token(), [&](std::size_t done, std::size_t total) {
    EXPECT_EQ(total, 3u);
    progress.push_back(done);
    if (done == 1) stop.request_stop();
  }});
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, am::Errc::cancelled);
  EXPECT_EQ(progress, (std::vector<std::size_t>{0, 1}));
  EXPECT_TRUE(value(index.rebuild_required()));
  EXPECT_EQ(value(index.count()), 0u);
  EXPECT_EQ(value(index.rebuild()).indexed, 3u);
  EXPECT_FALSE(value(index.rebuild_required()));
}

TEST(Indexer, RebuildRollbackPreservesRowsFlagAndReaderView) {
  RecordProperty("req", "ADR-0007");
  const auto root = fresh();
  auto library = value(lib::Library::open(root, options()));
  for (int i = 0; i < 2; ++i) value(library.assets().create(request(std::to_string(i))));
  cat::Indexer index(root, library);
  value(index.rebuild());
  const auto rows = value(index.list(true));
  value(library.assets().create(request("third")));
  auto reader = value(lib::Library::open(root, options(lib::Mode::read_only)));
  cat::Indexer read_index(root, reader);
  cat::IndexerHooks hooks;
  hooks.after_rebuild_insert = [&](std::size_t n) -> am::Result<void> {
    EXPECT_EQ(n, 1u);
    EXPECT_EQ(value(read_index.list(true)), rows);
    return am::Error::make(am::Errc::io_error, "Injected rebuild failure");
  };
  cat::Indexer failed(root, library, hooks);
  EXPECT_FALSE(failed.rebuild());
  EXPECT_EQ(value(index.list(true)), rows);
  EXPECT_FALSE(value(index.rebuild_required()));
  value(index.rebuild());
  EXPECT_EQ(value(read_index.list(true)).size(), 3u);
}
TEST(Indexer, ConcurrentCreatesRespectIdentityAndOwnWarnings) {
  RecordProperty("req", "ADR-0025|K-7");
  auto first = request("First"), second = request("Second");
  first.asset_id = am::Uuid::v4().to_string();
  second.asset_id = am::Uuid::v4().to_string();
  cat::IndexerHooks hooks;
  hooks.before_update = [&](std::string_view id) -> am::Result<void> {
    if (id == *first.asset_id) return am::Error::make(am::Errc::io_error, "Injected first index failure");
    return {};
  };
  auto catalog = value(cat::Catalog::open(fresh(), options(), hooks));
  std::latch start(3);
  auto launch = [&](const repo::CreateRequest& r) {
    return std::async(std::launch::async, [&, r] { start.arrive_and_wait(); return catalog.create(r); });
  };
  auto a = launch(first), b = launch(second), c = launch(second);
  auto warned = value(a.get());
  ASSERT_EQ(warned.warnings.size(), 1u);
  EXPECT_EQ(warned.warnings.front().message_id, "am.catalog.index_update_failed");
  auto left = b.get(), right = c.get();
  ASSERT_NE(static_cast<bool>(left), static_cast<bool>(right));
  EXPECT_TRUE((left ? left : right)->warnings.empty());
  EXPECT_EQ((left ? right : left).error().message_id, "am.repo.asset_id_exists");
  value(catalog.indexer().rebuild());
  EXPECT_EQ(value(catalog.indexer().count()), 2);
  cat::LibraryVerifyOptions full;
  full.level = cat::LibraryVerifyLevel::full;
  auto check = value(catalog.verify(full));
  EXPECT_EQ(check.ok, 2u);
  EXPECT_FALSE(check.database_failed);
}

TEST(Indexer, CommitObserverUpdatesFtsAndFailureKeepsCommittedZip) {
  RecordProperty("req", "ADR-0025|K-7");
  const auto root = fresh();
  bool fail = false;
  cat::IndexerHooks hooks;
  hooks.before_update = [&](std::string_view) -> am::Result<void> {
    if (fail) return am::Error::make(am::Errc::io_error, "Injected index failure");
    return {};
  };
  auto catalog = value(cat::Catalog::open(root, options(), hooks));
  auto created = value(catalog.create(request("BeforeTitle")));
  ASSERT_TRUE(created.warnings.empty());
  ASSERT_EQ(value(catalog.indexer().list()).size(), 1u);
  repo::ChangeRequest change;
  change.ref = created.change.ref;
  change.expected_rev = 1;
  repo::SetMetadata metadata;
  metadata.field = "title";
  metadata.value.emplace("AfterTitle");
  change.ops.push_back(std::move(metadata));
  auto moved = std::move(catalog);
  auto changed = value(moved.change(change));
  EXPECT_EQ(changed.change.revision, 2u);
  EXPECT_TRUE(changed.warnings.empty());
  EXPECT_EQ(scalar(moved.library(), "SELECT title FROM assets"), "AfterTitle");
  EXPECT_EQ(scalar(moved.library(), "SELECT count(*) FROM fts_assets WHERE fts_assets MATCH 'AfterTitle'"), "1");
  EXPECT_EQ(scalar(moved.library(), "SELECT count(*) FROM fts_assets WHERE fts_assets MATCH 'BeforeTitle'"), "0");
  value(moved.indexer().rebuild());
  fail = true;
  auto committed = value(moved.create(request("CommittedWithoutIndex")));
  ASSERT_EQ(committed.warnings.size(), 1u);
  EXPECT_EQ(committed.warnings[0].message_id, "am.catalog.index_update_failed");
  EXPECT_TRUE(value(moved.indexer().rebuild_required()));
  EXPECT_TRUE(fs::exists(asset_path(root, committed.change.ref.asset_id)));
  EXPECT_EQ(value(moved.library().assets().snapshot(committed.change.ref)).revision(), 1u);
  EXPECT_EQ(value(moved.indexer().list()).size(), 1u);
  value(moved.indexer().remove(created.change.ref.asset_id));
  EXPECT_TRUE(value(moved.indexer().list()).empty());
  EXPECT_EQ(scalar(moved.library(), "SELECT count(*) FROM fts_assets"), "0");
}
TEST(Indexer, ReadOnlyListWithWriterPreservesData) {
  RecordProperty("req", "ADR-0031");
  const auto root = fresh();
  auto writer = value(cat::Catalog::open(root, options()));
  value(writer.create(request("Visible")));
  value(writer.indexer().rebuild());
  const auto before = snapshot(root);
  {
    auto reader = value(cat::Catalog::open(root, options(lib::Mode::read_only)));
    EXPECT_TRUE(reader.library().owner().locked);
    EXPECT_EQ(value(reader.indexer().list()).size(), 1u);
    auto listed = value(am::application::list_library(root));
    EXPECT_EQ(listed.value["assets"].size(), 1u);
    EXPECT_FALSE(listed.value["rebuild_required"].get<bool>());
    auto failed = reader.indexer().rebuild();
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, am::Errc::read_only);
  }
  EXPECT_EQ(snapshot(root), before);
}
