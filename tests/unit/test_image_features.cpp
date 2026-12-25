#include <gtest/gtest.h>
#include <sqlite3.h>

#include <bit>

#include "../support/scratch.hpp"
#include "am/application/lookup_service.hpp"
#include "am/application/match_service.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/match/image_features.hpp"
#include "lookup_fixture.hpp"

namespace {
using namespace lookup_test;
std::string bytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
class ImageFeatures : public testing::Test {
 protected:
  std::unique_ptr<Fixture> world;
  void SetUp() override {
    RecordProperty("req", "K-40|K-41|K-70|K-84");
    world =
        std::make_unique<Fixture>(fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v4().to_string());
  }
  fs::path fixture(std::string name) { return fs::path(AM_IMAGE_FIXTURES) / name; }
  std::string asset(std::string name, std::string file) {
    return world->import(zip(world->source / name, {{"preview/image.bin", bytes(fixture(file))}}))
        .at("asset_id")
        .get<std::string>();
  }
  std::string scalar(std::string sql) {
    auto db = am::db::Connection::borrow(world->catalog->library().database(am::library::DatabaseKind::index));
    auto q = take(db.prepare(sql));
    take(q.step());
    return take(q.text(0));
  }
  void sql(std::string command) {
    auto db = am::db::Connection::borrow(world->catalog->library().database(am::library::DatabaseKind::index));
    take(db.exec(command));
  }
  std::vector<J> lookup(fs::path source) {
    am::match::LookupRequest r;
    r.scan.roots = {source};
    r.scan.profile = take(am::application::load_import_profile());
    r.work = world->workspace;
    r.mode = "deep";
    std::vector<J> rows;
    take(am::application::lookup_library(world->library, r, [&](const auto& row) -> am::Result<void> {
      rows.push_back(row);
      return {};
    }));
    EXPECT_TRUE(fs::is_empty(world->workspace));
    return rows;
  }
};
// A5-005: a pixel budget cannot revoke a verified SHA set.
TEST_F(ImageFeatures, AuditPixelLimitKeepsExactSet) {
  asset("image.zip", "reference-0.png");
  am::match::LookupRequest r;
  r.scan.roots = {fixture("reference-0.png")};
  r.scan.profile = take(am::application::load_import_profile());
  r.mode = "deep";
  r.work = world->workspace;
  r.image_limits.max_pixels = 1;
  std::set<std::string> methods, reasons;
  take(am::application::lookup_library(world->library, r, [&](const J& row) -> am::Result<void> {
    if (row["type"] == "match")
      for (const auto& e : row["evidence"]) methods.insert(e.at("method").get<std::string>());
    if (row["type"] == "object_summary") reasons = row["reasons"].get<std::set<std::string>>();
    return {};
  }));
  EXPECT_TRUE(reasons.contains("image_limit_exceeded"));
  EXPECT_TRUE(methods.contains("sha256_file"));
  EXPECT_TRUE(methods.contains("set_equal"));
}
TEST_F(ImageFeatures, OfflineEstimateUsesStoredShortImageId) {
  asset("image.zip", "reference-0.png");
  EXPECT_EQ(scalar("SELECT type_id FROM files"), "png");
  const auto path = world->library / scalar("SELECT rel_path FROM assets");
  fs::rename(path, world->source / "offline.zip");
  const auto report = take(am::match::feature_status(world->catalog->library()));
  EXPECT_EQ(report["images"], 1);
  EXPECT_EQ(report["without_features"], 1);
  sql("UPDATE files SET type_id='unrecognized'");
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library()))["images"], 0);
}
// A5-004: opaque numeric lexemes are not part of the image inventory.
TEST_F(ImageFeatures, ExactNumbersAllowInventoryDeepSearchAndFastResume) {
  take(world->catalog->import_ready({fs::path(AM_GOLDEN_FIXTURES) / "pos-exact-numbers/asset.zip", {}}));
  auto& library = world->catalog->library();
  am::match::ReviewOptions review;
  review.action = "save";
  review.name = "fast";
  take(am::match::Relations(library).review(review, {}));
  am::application::DedupOptions options;
  options.review_name = review.name;
  auto sink = [](const auto&) -> am::Result<void> { return {}; };
  EXPECT_TRUE(am::application::dedup_library(world->library, options, sink));
  const auto original = scalar("SELECT manifest_sha256 FROM assets");
  sql("UPDATE assets SET manifest_sha256='different'");
  options.matching.deep = true;
  // Saved fast mode must win, even if an inventory would report a conflict.
  EXPECT_TRUE(am::application::dedup_library(world->library, options, sink));
  sql("UPDATE assets SET manifest_sha256='" + original + "'");
  options.review_name.clear();
  EXPECT_TRUE(am::application::dedup_library(world->library, options, sink));
  EXPECT_TRUE(am::match::feature_status(library));
  EXPECT_TRUE(am::match::build_features(*world->catalog));
  write(world->source / "query.bin", "ordinary file");
  EXPECT_EQ(lookup(world->source / "query.bin").back()["completeness"]["images_without_features"], 0);
}

// A5-008: types 3 and 11 carry the same intensity/alpha pixels, raw and RLE.
TEST_F(ImageFeatures, GrayAlphaTgaIsRecognizedByInventoryAndExternalStream) {
  std::string plain(18, '\0');
  plain[2] = 3;
  plain[12] = plain[14] = plain[16] = 16;
  plain[17] = 0x28;
  auto rle = plain;
  rle[2] = 11;
  std::vector<std::byte> rgba;
  for (unsigned y = 0; y < 16; ++y) {
    rle.push_back(15);  // A raw packet of 16 pixels.
    for (unsigned x = 0; x < 16; ++x) {
      const auto gray = static_cast<unsigned char>(x * 13 + y * 19);
      const auto alpha = static_cast<unsigned char>(x * 7 + y * 11);
      for (auto* data : {&plain, &rle}) {
        data->push_back(static_cast<char>(gray));
        data->push_back(static_cast<char>(alpha));
      }
      rgba.insert(rgba.end(), {std::byte{gray}, std::byte{gray}, std::byte{gray}, std::byte{alpha}});
    }
  }
  const auto expected = take(am::image::hash_rgba(rgba, 16, 16));
  for (const auto* data : {&plain, &rle}) {
    const auto decoded = take(am::image::decode(std::as_bytes(std::span(*data))));
    EXPECT_TRUE(decoded.recognized);
    EXPECT_EQ(decoded.phash, expected.phash);
    EXPECT_EQ(decoded.dhash, expected.dhash);
  }
  world->import(zip(world->source / "gray.zip", {{"gray.bin", plain}}));
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library()))["without_features"], 1);
  EXPECT_EQ(take(am::match::build_features(*world->catalog))["decoded"], 1);
  write(world->source / "query.tga", rle);
  const auto rows = lookup(world->source / "query.tga");
  EXPECT_EQ(rows.front()["kind"], "image");
  EXPECT_EQ(rows[rows.size() - 2]["result"], "found_heuristic_only");
}

// A5-014: a warm pass has no dependency on access to the ZIP, even for untyped files.
TEST_F(ImageFeatures, CompleteInventoryUsesNoZipForStatusOrBuild) {
  const auto id = world->import(zip(world->source / "mixed.zip",
      {{"model.bin", "ordinary data"}, {"untyped.bin", bytes(fixture("reference-0.png"))},
       {"again.bin", "ordinary data"}, {"bad.bin", bytes(fixture("truncated.png"))}}))["asset_id"].get<std::string>();
  am::match::FeatureOptions options;
  options.assets = {id, id};
  auto built = take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(built["assets"], 1);
  EXPECT_EQ(built["images"], 2);
  EXPECT_EQ(built["cache_hits"], 0);
  const auto before = take(am::match::feature_status(world->catalog->library()));
  EXPECT_EQ(before["cache_hits"], 2);
  EXPECT_EQ(before["corrupt"], 1);
  fs::rename(world->asset_path(id), world->work / "offline.zip");
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library())), before);
  EXPECT_EQ(lookup(fixture("half.jpg")).back()["completeness"]["images_without_features"], 1);
  EXPECT_EQ(take(am::match::build_features(*world->catalog, options)), before);
}

// A5-015: unchanged projection leaves a saved review current, missing rows still need repair.
TEST_F(ImageFeatures, WarmBuildPreservesReviewAndRepairsMissingProjection) {
  const auto id = asset("one.zip", "reference-0.png");
  take(am::match::build_features(*world->catalog));
  const auto generation = scalar("SELECT value FROM meta WHERE key='index_generation'");
  am::match::Relations relations(world->catalog->library());
  am::match::ReviewOptions review;
  review.action = "save";
  review.name = "deep";
  review.matching.deep = true;
  take(relations.review(review, {}));
  EXPECT_EQ(take(am::match::build_features(*world->catalog))["decoded"], 0);
  EXPECT_EQ(scalar("SELECT value FROM meta WHERE key='index_generation'"), generation);
  review.action = "list";
  bool listed = false;
  take(relations.review(review, [&](const auto& row) -> am::Result<void> {
    listed = true;
    EXPECT_EQ(row.at("index_changed"), false);
    return {};
  }));
  EXPECT_TRUE(listed);
  sql("DELETE FROM image_hashes");
  fs::rename(world->asset_path(id), world->work / "offline.zip");
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library()))["without_features"], 1);
  EXPECT_EQ(take(am::match::build_features(*world->catalog))["decoded"], 0);
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "1");
  EXPECT_EQ(scalar("SELECT value FROM meta WHERE key='index_generation'"), std::to_string(std::stoll(generation) + 1));
}

TEST_F(ImageFeatures, VersionOneIsReadableAndUpgradedWithoutLosingPairs) {
  const auto image = fixture("reference-0.png");
  asset("one.zip", "reference-0.png");
  world->import(zip(world->source / "text.zip", {{"text.bin", "ordinary bytes"}}));
  const auto path = world->library / ".am/cache/features.sqlite";
  fs::create_directories(path.parent_path());
  auto db = take(am::db::Connection::open(path));
  take(db.exec("CREATE TABLE features(sha256 TEXT NOT NULL,algo TEXT NOT NULL,algo_ver INTEGER NOT NULL,value "
               "BLOB,w INTEGER,h INTEGER,status TEXT NOT NULL,PRIMARY KEY(sha256,algo,algo_ver)); PRAGMA user_version=1"));
  const auto digest = sha(image);
  take(db.exec("INSERT INTO features VALUES('" + digest + "','phash',1,X'fedcba9876543210',128,96,'ok'),('" +
               digest + "','dhash',1,X'0011223344556677',128,96,'ok')"));
  auto version = [&] {
    auto q = take(db.prepare("PRAGMA user_version"));
    take(q.step());
    return q.integer(0);
  };
  take(world->catalog->sync());
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library()))["with_features"], 1);
  EXPECT_EQ(version(), 1);
  const auto result = take(am::match::build_features(*world->catalog));
  EXPECT_EQ(result["decoded"], 0);
  EXPECT_EQ(result["cache_hits"], 1);
  EXPECT_EQ(version(), 2);
  auto cache = take(am::db::FeatureCache::open(path));
  const auto pair = take(cache.get(digest));
  ASSERT_TRUE(pair);
  EXPECT_EQ(pair->phash, UINT64_C(0xfedcba9876543210));
  EXPECT_EQ(pair->dhash, UINT64_C(0x0011223344556677));
  const auto negative = take(cache.get(scalar("SELECT sha256 FROM files WHERE name='text.bin'")));
  ASSERT_TRUE(negative);
  EXPECT_EQ(negative->status, "not_image");
  EXPECT_EQ(take(cache.ok_rows()).size(), 1u);
}

TEST_F(ImageFeatures, RebuildRequiredPrecedesCacheAndZipReads) {
  const auto id = asset("one.zip", "reference-0.png");
  fs::rename(world->asset_path(id), world->work / "offline.zip");
  take(world->catalog->indexer().mark_rebuild_required());
  for (const auto& result : {am::match::build_features(*world->catalog),
                             am::match::feature_status(world->catalog->library())}) {
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, am::Errc::incomplete);
    EXPECT_EQ(result.error().message_id, "am.catalog.rebuild_required");
  }
  EXPECT_FALSE(fs::exists(world->library / ".am/cache/features.sqlite"));
}

TEST_F(ImageFeatures, MismatchedSnapshotOrConcurrentReplacementCannotPublishStaleRows) {
  const auto id = asset("image.zip", "reference-0.png");
  const auto original = scalar("SELECT manifest_sha256 FROM assets");
  auto replace = [&] { sql("UPDATE assets SET manifest_sha256='changed'"); };
  replace();
  auto check = [&](const am::Result<am::match::Json>& result) {
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, am::Errc::conflict);
    EXPECT_EQ(result.error().message_id, "am.conflict");
    EXPECT_EQ(result.error().ctx.asset_id, id);
    EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "0");
  };
  check(am::match::feature_status(world->catalog->library()));
  check(am::match::build_features(*world->catalog));
  auto cache = take(am::db::FeatureCache::open(world->library / ".am/cache/features.sqlite"));
  EXPECT_FALSE(take(cache.get(sha(fixture("reference-0.png")))));
  sql("UPDATE assets SET manifest_sha256='" + original + "'");
  am::match::FeatureOptions options;
  options.on_decode = replace;
  check(am::match::build_features(*world->catalog, options));
}

// T-084 D-4: a ready asset already has UTF-8 manifest paths, even without ZIP bit 11.
TEST_F(ImageFeatures, ReadyAssetNamesWithoutLanguageFlag) {
  am::repository::ContainerContents source;
  take(am::repository::verify_container(fs::path(AM_GOLDEN_FIXTURES) / "pos-minimal/asset.zip", {}, &source));
  ASSERT_TRUE(source.document);
  auto manifest = source.document->known();
  const auto prototype = manifest.at("files").at(0);
  manifest.at("files").clear();
  std::vector<Entry> entries;
  for (const auto& name : {"generated/ascii.png", "generated/модель.png"}) {
    const auto image = fixture(entries.empty() ? "reference-0.png" : "reference-1.png");
    auto file = prototype;
    file["storage_path"] = name;
    file["id"] = am::Uuid::v4().to_string();
    file["size_bytes"] = std::to_string(fs::file_size(image));
    file["sha256"] = sha(image);
    manifest["files"].push_back(file);
    entries.emplace_back(name, bytes(image));
  }
  entries.insert(entries.begin(), Entry{"manifest.json", manifest.dump()});
  for (auto& entry : entries) entry.flags = 0;
  const auto input = zip(world->source / "ready.zip", entries);
  take(world->catalog->import_ready({input, {}}));
  EXPECT_EQ(take(am::match::build_features(*world->catalog))["with_features"], 2);
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "2");
}

TEST_F(ImageFeatures, NewerMinorUsesKnownSnapshotFilesWithoutInventingIndexRows) {
  am::repository::ContainerContents source;
  take(am::repository::verify_container(fs::path(AM_GOLDEN_FIXTURES) / "pos-newer-minor/asset.zip", {}, &source));
  ASSERT_TRUE(source.document);
  auto manifest = source.document->known();
  const auto image = fixture("reference-0.png");
  auto& file = manifest.at("files").at(0);
  file["size_bytes"] = std::to_string(fs::file_size(image));
  file["sha256"] = sha(image);
  const auto input = zip(world->source / "newer.zip", {{"manifest.json", manifest.dump()},
                         {file.at("storage_path").get<std::string>(), bytes(image)}});
  take(world->catalog->import_ready({input, {}}));
  EXPECT_EQ(scalar("SELECT count(*) FROM files"), "0");
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library()))["images"], 1);
  EXPECT_EQ(take(am::match::build_features(*world->catalog))["with_features"], 1);
  EXPECT_EQ(take(am::match::build_features(*world->catalog))["cache_hits"], 1);
  auto cache = take(am::db::FeatureCache::open(world->library / ".am/cache/features.sqlite"));
  const auto pair = take(cache.get(sha(image)));
  ASSERT_TRUE(pair);
  EXPECT_EQ(pair->status, "ok");
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "0");
}

TEST_F(ImageFeatures, NonImageTailMustBeVerifiedBeforeNegativeCaching) {
  std::string data(80000, 'q');
  const auto id = world->import(zip(world->source / "nonimage.zip", {{"data.png", data}}))["asset_id"].get<std::string>();
  const auto digest = scalar("SELECT sha256 FROM files");
  auto& library = world->catalog->library();
  std::uint64_t offset = 0;
  {
    auto snapshot = take(library.assets().snapshot({library.config().library_id, id}));
    for (const auto& entry : snapshot.archive().entries())
      if (entry.uncompressed_size == data.size()) {
        ASSERT_EQ(entry.method, 0);
        offset = entry.data_offset + data.size() - 1;
      }
  }
  ASSERT_NE(offset, 0u);
  {
    std::fstream stream(world->asset_path(id), std::ios::binary | std::ios::in | std::ios::out);
    stream.seekp(static_cast<std::streamoff>(offset));
    stream.put('z');
    ASSERT_TRUE(stream);
  }
  EXPECT_EQ(take(am::match::feature_status(library))["images"], 0);
  EXPECT_FALSE(fs::exists(world->library / ".am/cache/features.sqlite"));
  const auto result = am::match::build_features(*world->catalog);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, am::Errc::corrupt_data);
  auto cache = take(am::db::FeatureCache::open(world->library / ".am/cache/features.sqlite"));
  EXPECT_FALSE(take(cache.get(digest)));
}

TEST_F(ImageFeatures, CacheReuseRebuildUnchangedSyncAndDeletedCache) {
  ASSERT_TRUE(am::image::available());
  asset("one.zip", "reference-0.png");
  asset("two.zip", "reference-0.png");
  EXPECT_EQ(take(am::match::feature_status(world->catalog->library()))["without_features"], 2);
  am::match::FeatureOptions options;
  int decoded = 0;
  options.on_decode = [&] {
    ++decoded;
    auto db = am::db::Connection::borrow(world->catalog->library().database(am::library::DatabaseKind::index));
    auto tx = take(am::db::Transaction::begin(db));
    take(tx.commit());
  };
  EXPECT_EQ(take(am::match::build_features(*world->catalog, options))["with_features"], 2);
  EXPECT_EQ(decoded, 1);
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "2");
  take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(decoded, 1);
  take(world->catalog->indexer().rebuild());
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "2");
  EXPECT_EQ(decoded, 1);
  sql("DELETE FROM image_hashes");
  int reads = 0;
  am::catalog::IndexerHooks hooks;
  hooks.before_read = [&](const auto&) -> am::Result<void> {
    ++reads;
    return {};
  };
  am::catalog::Indexer index(world->library, world->catalog->library(), hooks);
  take(index.sync({}));
  EXPECT_EQ(reads, 0);
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "2");
  const auto generation = scalar("SELECT value FROM meta WHERE key='index_generation'");
  take(index.sync({}));
  EXPECT_EQ(scalar("SELECT value FROM meta WHERE key='index_generation'"), generation);
  const auto cache = world->library / ".am/cache/features.sqlite";
  ASSERT_TRUE(fs::remove(cache));
  take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(decoded, 2);
  EXPECT_TRUE(fs::exists(cache));
  auto db = take(am::db::Connection::open(cache));
  take(db.exec("PRAGMA user_version=9"));
  db = am::db::Connection::borrow(nullptr);
  take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(decoded, 3);
}
// A2-005: an unreadable existing cache must not erase a confirmed projection.
TEST_F(ImageFeatures, UnreadableCacheLeavesIndexIntact) {
  asset("image.zip","reference-0.png");
  take(am::match::build_features(*world->catalog));
  const auto cache = world->library / ".am/cache/features.sqlite";
  auto db = take(am::db::Connection::open(cache));
  take(db.exec("PRAGMA user_version=99"));
  const auto generation = scalar("SELECT value FROM meta WHERE key='index_generation'");
  EXPECT_FALSE(world->catalog->sync());
  EXPECT_FALSE(world->catalog->indexer().rebuild());
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"),"1");
  EXPECT_EQ(scalar("SELECT value FROM meta WHERE key='index_generation'"),generation);
}

// A2-016: a nested failed pass cannot reset another pass's snapshot.
TEST_F(ImageFeatures, SnapshotBelongsToItsPass) {
  asset("one.zip","reference-0.png");
  take(am::match::build_features(*world->catalog));
  am::catalog::Indexer* active = nullptr;
  am::catalog::IndexerHooks hooks;
  hooks.before_read = [&](const auto&) -> am::Result<void> {
    EXPECT_TRUE(fs::remove(world->library / ".am/cache/features.sqlite"));
    EXPECT_FALSE(active->sync());
    return {};
  };
  am::catalog::Indexer index(world->library,world->catalog->library(),hooks);
  active = &index;
  take(index.rebuild());
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"),"1");
}

TEST_F(ImageFeatures, NegativeCacheLimitsAndRetryFailed) {
  world->import(zip(world->source / "mixed.zip", {{"ok.png", bytes(fixture("reference-0.png"))},
                                                  {"bad.png", bytes(fixture("truncated.png"))},
                                                  {"bad.psd", bytes(fixture("unsupported.psd"))},
                                                  {"same-bad.psd", bytes(fixture("unsupported.psd"))},
                                                  {"model.stl", "solid data"}}));
  am::match::FeatureOptions options;
  options.limits.max_pixels = 100;
  auto first = take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(first["images"], 4);
  EXPECT_EQ(first["limit_exceeded"], 1);
  EXPECT_EQ(first["corrupt"], 1);
  EXPECT_EQ(first["unsupported"], 2);
  options.limits.max_pixels = 100000000;
  EXPECT_EQ(take(am::match::build_features(*world->catalog, options))["decoded"], 0);
  options.retry_failed = true;
  auto retried = take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(retried["decoded"], 3);
  EXPECT_EQ(retried["with_features"], 1);
  const auto status = take(am::match::feature_status(world->catalog->library()));
  EXPECT_EQ(status["without_features"], 3);
  EXPECT_EQ(status["unsupported"], 2);
}
TEST_F(ImageFeatures, OversizedCorruptContentDoesNotPoisonTheSharedCache) {
  const auto id =
      world->import(zip(world->source / "oversized.zip", {{"preview/image.png", bytes(fixture("reference-0.png"))}}))
          .at("asset_id")
          .get<std::string>();
  std::uint64_t offset = 0;
  {
    auto snapshot =
        take(world->catalog->library().assets().snapshot({world->catalog->library().config().library_id, id}));
    const auto manifest = J::parse(snapshot.manifest_text());
    const auto path = manifest.at("files").at(0).at("storage_path").get<std::string>();
    bool found = false;
    for (const auto& entry : snapshot.archive().entries())
      if (entry.utf8_name == path) {
        ASSERT_EQ(entry.method, 0);
        ASSERT_GT(entry.uncompressed_size, 256);
        offset = entry.data_offset + 256;
        found = true;
      }
    ASSERT_TRUE(found);
  }
  {
    std::fstream file(world->asset_path(id), std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(file);
    file.seekg(static_cast<std::streamoff>(offset));
    char value = 0;
    file.get(value);
    file.seekp(static_cast<std::streamoff>(offset));
    file.put(static_cast<char>(value ^ 1));
    ASSERT_TRUE(file);
  }
  am::match::FeatureOptions options;
  options.limits.max_bytes = 16;
  const auto result = am::match::build_features(*world->catalog, options);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, am::Errc::corrupt_data);
  auto cache = take(am::db::FeatureCache::open(world->library / ".am/cache/features.sqlite"));
  EXPECT_FALSE(take(cache.get(sha(fixture("reference-0.png")))));
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "0");
}
TEST_F(ImageFeatures, CancellationKeepsCommittedBatchesAndResumeDoesNotDecodeThem) {
  std::vector<Entry> entries;
  const auto png = bytes(fixture("reference-0.png"));
  for (int i = 0; i < 130; ++i) entries.emplace_back("image-" + std::to_string(i) + ".png", png + std::to_string(i));
  world->import(zip(world->source / "many.zip", entries));
  std::stop_source stop;
  am::match::FeatureOptions options;
  options.stop = stop.get_token();
  int decoded = 0;
  options.on_decode = [&] {
    if (++decoded == 129) stop.request_stop();
  };
  auto cancelled = am::match::build_features(*world->catalog, options);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  options = {};
  auto resumed = take(am::match::build_features(*world->catalog, options));
  EXPECT_EQ(resumed["decoded"], 2);
  EXPECT_EQ(resumed["cache_hits"], 128);
  EXPECT_EQ(scalar("SELECT count(*) FROM image_hashes"), "130");
}
TEST_F(ImageFeatures, RealJobReportsProgressAndFillsCurrentIndex) {
  asset("first.zip", "reference-0.png");
  asset("second.zip", "half.jpg");
  am::jobs::HandlerRegistry handlers;
  take(am::match::register_feature_job(handlers, *world->catalog, "image-test"));
  am::contracts::JobSpec spec;
  spec.type = "features.build";
  const auto record = take(world->catalog->job_store().enqueue(spec));
  am::jobs::ExecutorOptions options;
  options.report_interval = std::chrono::milliseconds(0);
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(world->catalog->job_store(), resources, handlers, options);
  take(executor.run_until_idle());
  const auto result = take(world->catalog->job_store().get(record.job_id));
  ASSERT_TRUE(result);
  EXPECT_EQ(result->state, am::contracts::JobState::succeeded);
  EXPECT_EQ(result->progress.done, 2);
  ASSERT_TRUE(result->result_json);
  EXPECT_EQ(J::parse(*result->result_json)["with_features"], 2);
}
TEST_F(ImageFeatures, DeepVisualResultsAndMultiIndexRadiusAreComplete) {
  const auto a = asset("one.zip", "reference-0.png"), b = asset("two.zip", "half.jpg");
  take(am::match::build_features(*world->catalog));
  am::match::Options options;
  options.deep = true;
  std::vector<J> rows;
  auto raw = world->catalog->library().database(am::library::DatabaseKind::index);
  take(am::match::Service(raw).run_library(options, [&](const auto& row) -> am::Result<void> {
    rows.push_back(row);
    return {};
  }));
  ASSERT_EQ(rows.front()["type"], "pair");
  bool visual = false;
  for (const auto& e : rows.front()["evidence"])
    if (e["method"] == "image_phash") {
      visual = true;
      EXPECT_FALSE(e["exact"].get<bool>());
      EXPECT_EQ(e["kind"], "image_identical");
    }
  EXPECT_TRUE(visual);
  // All four parts differ by one bit: exact part matching would miss this pair.
  auto db = am::db::Connection::borrow(raw);
  auto q = take(db.prepare("SELECT phash FROM image_hashes WHERE asset_id=?"));
  take(q.bind(1, a));
  take(q.step());
  const auto hash = std::bit_cast<std::uint64_t>(q.integer(0));
  take(q.step());
  auto update = take(db.prepare("UPDATE image_hashes SET phash=? WHERE asset_id=?"));
  take(update.bind(1, std::bit_cast<std::int64_t>(hash ^ UINT64_C(0x1000100010001))));
  take(update.bind(2, b));
  take(update.step());
  options.identical_max = 0;
  options.similar_max = 4;
  auto found = take(am::match::visual_matches(raw, {{"source", hash}}, options, a));
  ASSERT_TRUE(found.contains(b));
  EXPECT_EQ(found[b]["details"]["distance"], 4);
  EXPECT_EQ(found[b]["kind"], "image_similar");
  options.similar_max = 0;
  EXPECT_TRUE(take(am::match::visual_matches(raw, {{"source", hash}}, options, a)).empty());
  options.similar_max = 64;
  const auto complement = ~(hash ^ UINT64_C(0x1000100010001));
  EXPECT_EQ(take(am::match::visual_matches(raw, {{"source", complement}}, options, a)).at(b)["details"]["distance"],
            64);
  options.similar_max = 4;
  sql("UPDATE files SET origin_kind='generated'");
  EXPECT_TRUE(take(am::match::visual_matches(raw, {{"source", hash}}, options, a)).contains(b));
  sql("UPDATE image_hashes SET algo_ver=2");
  EXPECT_TRUE(take(am::match::visual_matches(raw, {{"source", hash}}, options, a)).empty());
}
TEST_F(ImageFeatures, VisualStatementsSpanTheSearchAndExamplesStayOrdered) {
  const auto a = asset("one.zip", "reference-0.png");
  asset("two.zip", "half.jpg");
  take(am::match::build_features(*world->catalog));
  sql("UPDATE image_hashes SET phash=42");
  auto raw = world->catalog->library().database(am::library::DatabaseKind::index);
  auto runs = [&](std::string_view prefix) {
    int total = 0;
    for (auto* stmt = sqlite3_next_stmt(raw, nullptr); stmt; stmt = sqlite3_next_stmt(raw, stmt))
      if (std::string_view(sqlite3_sql(stmt)).starts_with(prefix))
        total += sqlite3_stmt_status(stmt, SQLITE_STMTSTATUS_RUN, 0);
    return total;
  };
  constexpr auto candidates = "SELECT i.asset_id,i.phash,count(*)";
  constexpr auto examples = "SELECT i.ref FROM image_hashes";
  am::match::Options options;
  options.deep = true;
  options.identical_max = 0;
  options.similar_max = 1;
  options.progress = [&](auto done, auto) {
    EXPECT_EQ(runs("SELECT i.ref,i.phash FROM image_hashes"), done);
    EXPECT_EQ(runs(candidates), 4 * done);
    EXPECT_EQ(runs(examples), done);
  };
  take(am::match::Service(raw).run_library(options, [](const auto&) -> am::Result<void> { return {}; }));
  EXPECT_EQ(runs(candidates), 0);
  options.progress = {};
  am::match::LookupObject source;
  source.id = "first";
  source.kind = "image";
  std::vector<std::pair<std::string, std::uint64_t>> refs;
  for (int n = 23; n >= 0; --n) {
    am::match::LookupEntry entry;
    entry.id = std::to_string(100 + n);
    entry.visual_only = true;
    const auto hash = 43 - n % 2;
    entry.image = {{"status", "ok"}, {"phash", hash}};
    source.files.push_back(entry);
    refs.emplace_back(entry.id, hash);
  }
  auto second = source;
  second.id = "second";
  am::match::LookupRequest request;
  request.mode = "deep";
  request.matching = options;
  unsigned objects = 0;
  take(am::match::match_lookup(raw, request, {source, second}, [&](const auto& row) -> am::Result<void> {
    if (row.at("type") == "object_summary") {
      ++objects;
      EXPECT_EQ(runs(candidates), 8 * objects);
      EXPECT_EQ(runs(examples), 4 * objects);
    }
    if (row.at("type") == "match") {
      const auto& details = row.at("evidence").at(0).at("details");
      EXPECT_EQ(details.at("file_pairs"), 24);
      EXPECT_EQ(details.at("files").size(), 20u);
      for (int n = 0; n < 20; ++n)
        EXPECT_EQ(details.at("files").at(n).at("source_ref"), std::to_string(100 + n));
    }
    return {};
  }));
  EXPECT_EQ(objects, 2u);
  EXPECT_EQ(runs(examples), 0);
  const auto reverse = take(am::match::visual_matches(raw, refs, options, "z"));
  const auto& files = reverse.at(a).at("details").at("files");
  ASSERT_EQ(files.size(), 20u);
  for (int n = 0; n < 20; ++n) EXPECT_EQ(files.at(n).at("b_ref"), std::to_string(100 + n));
}

TEST_F(ImageFeatures, PausedJobResumesFromItsCommittedCache) {
  asset("first.zip", "reference-0.png");
  asset("second.zip", "half.jpg");
  am::jobs::HandlerRegistry handlers;
  take(am::match::register_feature_job(handlers, *world->catalog, "image-test"));
  am::contracts::JobSpec spec;
  spec.type = "features.build";
  const auto job = take(world->catalog->job_store().enqueue(spec));
  struct Observer : am::jobs::JobObserver {
    am::jobs::Executor* executor = nullptr;
    bool paused = false, failed = false;
    void on_event(const am::jobs::JobEvent& e) noexcept override {
      if (e.kind == am::jobs::EventKind::progress && !paused) {
        paused = true;
        auto result = executor->pause(e.job.job_id);
        failed = !result;
      }
    }
  } observer;
  am::jobs::ExecutorOptions options;
  options.report_interval = std::chrono::milliseconds(0);
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(world->catalog->job_store(), resources, handlers, options, &observer);
  observer.executor = &executor;
  take(executor.run_until_idle());
  ASSERT_TRUE(observer.paused);
  EXPECT_FALSE(observer.failed);
  const auto paused = take(world->catalog->job_store().get(job.job_id));
  ASSERT_TRUE(paused);
  EXPECT_EQ(paused->state, am::contracts::JobState::paused);
  take(executor.resume(job.job_id));
  take(executor.run_until_idle());
  const auto resumed = take(world->catalog->job_store().get(job.job_id));
  ASSERT_TRUE(resumed);
  EXPECT_EQ(resumed->state, am::contracts::JobState::succeeded);
  ASSERT_TRUE(resumed->result_json);
  const auto result = J::parse(*resumed->result_json);
  EXPECT_EQ(result["decoded"], 1);
  EXPECT_EQ(result["cache_hits"], 1);
}
TEST_F(ImageFeatures, LookupUsesSameImageStreamForFilesDirectoriesAndNestedArchives) {
  asset("one.zip", "reference-0.png");
  auto before = lookup(fixture("half.jpg"));
  EXPECT_EQ(before.back()["completeness"]["images_without_features"], 1);
  EXPECT_EQ(before[before.size() - 2]["completeness"], "incomplete");
  take(am::match::build_features(*world->catalog));
  const auto rows = lookup(fixture("half.jpg"));
  EXPECT_EQ(rows[rows.size() - 2]["result"], "found_heuristic_only");
  EXPECT_EQ(rows.front()["kind"], "image");
  EXPECT_EQ(lookup(fixture("reference-0.png"))[2]["result"], "found_exact");
  write(world->source / "directory/picture.dat", bytes(fixture("half.jpg")));
  const auto directory = lookup(world->source / "directory");
  EXPECT_EQ(directory[directory.size() - 2]["result"], "found_heuristic_only");
  const auto nested = build({{"renamed.bin", bytes(fixture("half.jpg"))}});
  const auto zipbytes = std::string(reinterpret_cast<const char*>(nested.bytes.data()), nested.bytes.size());
  const auto archive = lookup(zip(world->source / "nested.zip", {{"inside.zip", zipbytes}}));
  EXPECT_EQ(archive[archive.size() - 2]["result"], "found_heuristic_only");
  EXPECT_EQ(lookup(fixture("reference-1.png"))[1]["result"], "not_found");
}
#ifdef AM_ARCHIVE_FIXTURES
TEST_F(ImageFeatures, HostImagesUseVerifiedStreamWithoutTemporaryImageFiles) {
  asset("one.zip", "reference-0.png");
  take(am::match::build_features(*world->catalog));
  for (const auto* name : {"host-images.7z", "host-images.rar"}) {
    am::match::LookupRequest request;
    request.scan.roots = {fixture(name)};
    request.scan.profile = take(am::application::load_import_profile());
    request.mode = "deep";
    request.work = world->workspace;
    std::uint64_t temporary = 0;
    request.scan.hooks.on_archive_temporary = [&](auto n) { temporary += n; };
    std::vector<J> rows;
    take(am::application::lookup_library(world->library, request, [&](const auto& row) -> am::Result<void> {
      rows.push_back(row);
      return {};
    }));
    ASSERT_EQ(rows[rows.size() - 2]["result"], "found_heuristic_only") << name;
    EXPECT_EQ(temporary, 0u);
    EXPECT_TRUE(fs::is_empty(world->workspace));
    bool found = false;
    for (const auto& row : rows)
      if (row["type"] == "match")
        for (const auto& e : row["evidence"])
          if (e["method"] == "image_phash") {
            found = true;
            EXPECT_EQ(e["details"]["file_pairs"], 2);
            EXPECT_EQ(e["details"]["distance"], 0);
          }
    EXPECT_TRUE(found);
  }
}
#endif
}  // namespace
