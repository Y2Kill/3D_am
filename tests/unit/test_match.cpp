#include <gtest/gtest.h>

#include <fstream>
#include <iomanip>
#include <numeric>
#include <sstream>

#include "../support/scratch.hpp"
#include "am/application/match_service.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/match/features.hpp"
#include "am/storage/db/index_store.hpp"
#include "am/storage/library/library.hpp"
#include "match_reference.hpp"

namespace {
namespace fs = std::filesystem;
using J = am::match::Json;
template <class T>
T take(am::Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(*r);
}
void take(am::Result<void> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
}
std::string id(unsigned n) {
  std::ostringstream s;
  s << "00000000-0000-4000-8000-" << std::setfill('0') << std::setw(12) << n;
  return s.str();
}
std::string hash(unsigned n) {
  std::ostringstream s;
  s << std::hex << std::setfill('0') << std::setw(16) << n;
  return s.str() + std::string(48, '0');
}
std::string hex(const std::vector<std::byte>& bytes) {
  std::ostringstream s;
  for (auto b : bytes) s << std::hex << std::setfill('0') << std::setw(2) << std::to_integer<unsigned>(b);
  return s.str();
}
struct World {
  fs::path work = fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v7().to_string();
  fs::path root = work / "library";
  am::library::Library library;
  am::db::Connection db;
  static am::library::Library open(const fs::path& p) {
    fs::create_directories(p.parent_path());
    take(am::library::Library::init(p));
    am::library::OpenOptions o;
    o.capabilities.emplace();
    o.capabilities->mode = am::repository::StorageMode::full;
    return take(am::library::Library::open(p, o));
  }
  World() : library(open(root)), db(am::db::Connection::borrow(library.database(am::library::DatabaseKind::index))) {}
  am::db::IndexRecord record(unsigned n, const std::vector<unsigned>& hashes) {
    am::db::IndexRecord r;
    r.summary.asset_id = id(n);
    r.summary.revision = 1;
    r.summary.health = "ok";
    r.rel_path = "assets/" + id(n) + ".zip";
    r.zip_size = "0";
    r.created_at = r.modified_at = "2026-12-11T00:00:00Z";
    r.manifest_json = "{}";
    r.manifest_sha256 = std::string(64, 'f');
    r.formats = "[]";
    unsigned f = 0;
    for (auto h : hashes)
      r.files.push_back({id(++f),
                         "content/part" + std::to_string(h),
                         "part" + std::to_string(h),
                         "13",
                         hash(h),
                         "imported",
                         {},
                         am::match::name_key("part" + std::to_string(h))});
    return r;
  }
  void put(am::db::IndexRecord r) {
    std::vector<std::string> hashes;
    for (auto& f : r.files) {
      f.name_key = am::match::name_key(f.name);
      if (f.size != "0" && f.origin_kind != "generated") hashes.push_back(f.sha256);
    }
    for (auto& o : r.objects) o.name_key = am::match::name_key(o.name);
    auto features = take(am::match::set_features(hashes));
    r.set_sha256 = features.sha256;
    r.minhash_sig = features.signature;
    r.lsh_buckets = features.buckets;
    take(am::db::IndexStore(library.database(am::library::DatabaseKind::index)).replace(r));
  }
  std::vector<J> run(am::match::Options o = {}) {
    std::vector<J> rows;
    take(am::match::Service(library.database(am::library::DatabaseKind::index))
             .run_library(o, [&](const J& row) -> am::Result<void> {
               rows.push_back(row);
               return {};
             }));
    return rows;
  }
  std::string scalar(const std::string& sql) {
    auto q = take(db.prepare(sql));
    take(q.step());
    return take(q.text(0));
  }
};
const J* method(const J& pair, const std::string& name) {
  for (const auto& e : pair.at("evidence"))
    if (e.at("method") == name) return &e;
  return nullptr;
}
}  // namespace
TEST(Match, IndependentOracleEndianAndDuplicateSetHashes) {
  RecordProperty("req", "K-40|K-41|ADR-0042");
  auto a = take(am::match::set_features({hash(3), hash(1), hash(2), hash(1)}));
  EXPECT_EQ(hex(a.signature), match_reference::signature_0);
  EXPECT_EQ(a.buckets, match_reference::buckets_0);
  EXPECT_EQ(*a.sha256, match_reference::set_sha_0);
  auto b = take(am::match::set_features({hash(4), hash(2)}));
  EXPECT_EQ(hex(b.signature), match_reference::signature_1);
  EXPECT_EQ(b.buckets, match_reference::buckets_1);
  EXPECT_EQ(*b.sha256, match_reference::set_sha_1);
  auto empty = take(am::match::set_features({}));
  EXPECT_FALSE(empty.sha256);
  EXPECT_TRUE(empty.signature.empty());
  EXPECT_FALSE(am::match::set_features({"invalid"}));
}
TEST(Match, AggregatesMethodsAndCountsDistinctHashesAndAllFilePairs) {
  RecordProperty("req", "K-40|K-41|K-44");
  World w;
  auto a = w.record(1, {1, 1}), b = w.record(2, {1, 1, 1});
  for (auto* r : {&a, &b}) r->objects.push_back({id(70), id(71), "archive", "source.zip", -1, "100", hash(50), {}});
  w.put(a);
  w.put(b);
  auto rows = w.run();
  ASSERT_EQ(rows.size(), 3u);
  const auto& pair = rows[0];
  EXPECT_EQ(pair["a"]["asset"], id(1));
  EXPECT_EQ(pair["b"]["asset"], id(2));
  EXPECT_EQ(pair["level"], "asset");
  ASSERT_NE(method(pair, "sha256_file"), nullptr);
  auto details = method(pair, "sha256_file")->at("details");
  EXPECT_EQ(details["shared_files"], 1);
  EXPECT_EQ(details["shared_bytes"], "13");
  EXPECT_EQ(details["file_pairs"], 6);
  EXPECT_EQ(details["files"].size(), 6u);
  ASSERT_NE(method(pair, "set_equal"), nullptr);
  ASSERT_NE(method(pair, "sha256_input"), nullptr);
  ASSERT_NE(method(pair, "name_size"), nullptr);
  auto focus = take(am::match::Service(w.library.database(am::library::DatabaseKind::index)).find_for_asset(id(2), {}));
  ASSERT_EQ(focus.size(), 1u);
  EXPECT_EQ(focus.front().a.asset, pair["a"]["asset"].get<std::string>());
  EXPECT_EQ(focus.front().b.asset, pair["b"]["asset"].get<std::string>());
  EXPECT_EQ(focus.front().level, pair["level"].get<std::string>());
  EXPECT_EQ(focus.front().evidence.size(), pair["evidence"].size());
  EXPECT_EQ(w.scalar("SELECT count(*) FROM asset_lsh"), "64");
  take(am::db::IndexStore(w.library.database(am::library::DatabaseKind::index)).remove(id(1)));
  EXPECT_EQ(w.scalar("SELECT count(*) FROM asset_lsh"), "32");
}
TEST(Match, SamplesAreBoundedButCountsIncludeEveryCopy) {
  RecordProperty("req", "K-41|K-44");
  World w;
  w.put(w.record(1, {1, 1, 1, 1, 1}));
  w.put(w.record(2, {1, 1, 1, 1, 1}));
  auto rows = w.run();
  const auto& d = method(rows[0], "sha256_file")->at("details");
  EXPECT_EQ(d["file_pairs"], 25);
  EXPECT_EQ(d["files"].size(), 20u);
  EXPECT_EQ(d["shared_files"], 1);
}
TEST(Match, UnicodeNameKeysAndInvalidUtf8Fallback) {
  RecordProperty("req", "K-41|ADR-0042");
  World w;
  auto a = w.record(1, {1}), b = w.record(2, {2});
  a.files[0].name = "МОДЕЛЬ.stl";
  b.files[0].name = "модель.stl";
  w.put(a);
  w.put(b);
  auto rows = w.run();
  ASSERT_EQ(rows[0]["type"], "pair");
  ASSERT_NE(method(rows[0], "name_size"), nullptr);
  EXPECT_FALSE(method(rows[0], "name_size")->at("exact").get<bool>());
  std::string raw(1, static_cast<char>(255));
  EXPECT_EQ(am::match::name_key(raw), raw);
}
TEST(Match, EmptyAndGeneratedFilesAndInputsNeverLinkAssets) {
  RecordProperty("req", "K-40|K-41|K-44");
  World w;
  for (unsigned i = 1; i <= 2; ++i) {
    auto r = w.record(i, {1, 2});
    r.files[0].size = "0";
    r.files[1].origin_kind = "generated";
    r.objects.push_back({id(70), id(71), "file", "empty", -1, "0", hash(10), {}});
    r.entries.push_back({id(80), id(71), id(70), "empty", "empty", "file", "included", "0", "abcd0000", {}});
    w.put(r);
  }
  am::match::Options o;
  o.include_weak = true;
  auto rows = w.run(o);
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0]["pairs"], 0);
  EXPECT_EQ(w.scalar("SELECT count(*) FROM asset_minhash"), "0");
}
TEST(Match, FanoutCountsOwnersAcrossAllPairMethodsAndKeepsSets) {
  RecordProperty("req", "K-40|K-41|K-44");
  World w;
  for (unsigned i = 1; i <= 4; ++i) {
    auto r = w.record(i, {1});
    r.objects.push_back({id(70), id(71), "archive", "same.zip", -1, "99", hash(10), {}});
    r.entries.push_back({id(80), id(71), id(70), "part", "part", "file", "included", "13", "abcd0000", {}});
    w.put(r);
  }
  am::match::Options o;
  o.include_weak = true;
  o.max_file_fanout = 2;
  auto rows = w.run(o);
  EXPECT_EQ(rows.back()["pairs"], 6);
  for (std::size_t i = 0; i < 6; ++i) {
    ASSERT_EQ(rows[i]["evidence"].size(), 1u);
    EXPECT_EQ(rows[i]["evidence"][0]["method"], "set_equal");
  }
  EXPECT_EQ(rows.back()["fanout_skipped"]["sha256_file"], 1);
  EXPECT_EQ(rows.back()["fanout_skipped"]["sha256_input"], 1);
  EXPECT_EQ(rows.back()["fanout_skipped"]["crc32_size"], 1);
  EXPECT_EQ(rows.back()["fanout_skipped"]["name_size"], 2);
  auto focus = take(am::match::Service(w.library.database(am::library::DatabaseKind::index)).find_for_asset(id(1), o));
  ASSERT_EQ(focus.size(), 3u);
  for (const auto& p : focus) EXPECT_EQ(p.evidence.size(), 1u);
}
TEST(Match, WeakCrcIsOptInAndNeverExact) {
  RecordProperty("req", "K-40|K-41");
  World w;
  for (unsigned i = 1; i <= 2; ++i) {
    auto r = w.record(i, {i});
    r.entries.push_back({id(80), id(71), id(70), "part", "part", "file", "included", "13", "abcd0000", {}});
    w.put(r);
  }
  EXPECT_EQ(w.run().back()["pairs"], 0);
  am::match::Options o;
  o.include_weak = true;
  auto rows = w.run(o);
  ASSERT_EQ(rows[0]["type"], "pair");
  ASSERT_NE(method(rows[0], "crc32_size"), nullptr);
  EXPECT_EQ(method(rows[0], "crc32_size")->at("exact"), false);
}
TEST(Match, ExactJaccardAndTransitiveGroupsKeepActualEdges) {
  RecordProperty("req", "K-41|K-44");
  World w;
  std::vector<unsigned> a(20);
  std::iota(a.begin(), a.end(), 1);
  auto b = a, c = a, d = a;
  b[19] = 21;
  c[18] = 21;
  c[19] = 22;
  d.resize(10);
  w.put(w.record(1, a));
  w.put(w.record(2, b));
  w.put(w.record(3, c));
  w.put(w.record(4, d));
  auto rows = w.run();
  bool found_near = false, half = false, group = false;
  for (const auto& row : rows) {
    if (row["type"] == "pair" && row["a"]["asset"] == id(1) && row["b"]["asset"] == id(2)) {
      const auto* e = method(row, "set_overlap");
      ASSERT_NE(e, nullptr);
      EXPECT_EQ((*e)["kind"], "set_near");
      EXPECT_DOUBLE_EQ((*e)["score"].get<double>(), 19.0 / 21.0);
      found_near = true;
    }
    if (row["type"] == "pair" && row["a"]["asset"] == id(1) && row["b"]["asset"] == id(4)) {
      const auto* e = method(row, "set_overlap");
      ASSERT_NE(e, nullptr);
      EXPECT_DOUBLE_EQ((*e)["score"].get<double>(), 0.5);
      half = true;
    }
    if (row["type"] == "group") {
      EXPECT_EQ(row["assets"].size(), 3u);
      EXPECT_EQ(row["edges"].size(), 2u);
      group = true;
    }
  }
  EXPECT_TRUE(found_near);
  EXPECT_TRUE(half);
  EXPECT_TRUE(group);
}
TEST(Match, ExcludesTrashAndUnhealthyOwnersAndRejectsInvalidOptions) {
  RecordProperty("req", "K-40|K-44");
  World w;
  w.put(w.record(1, {1}));
  auto b = w.record(2, {1});
  b.summary.in_trash = true;
  w.put(b);
  auto c = w.record(3, {1});
  c.summary.health = "missing";
  w.put(c);
  auto rows = w.run();
  EXPECT_EQ(rows.back()["pairs"], 0);
  EXPECT_EQ(rows.back()["completeness"]["assets_excluded"]["trash"], 1);
  EXPECT_EQ(rows.back()["completeness"]["assets_excluded"]["missing"], 1);
  am::match::Options o;
  o.near_jaccard = 0.2;
  EXPECT_FALSE(am::match::validate(o));
  o = {};
  o.group_by = {"sha256_input"};
  auto invalid = am::match::validate(o);
  ASSERT_FALSE(invalid);
  EXPECT_NE(invalid.error().ctx.detail.find("same_input"), std::string::npos);
}
TEST(Match, ReadOnlyPublicationCancellationAndNoReplaceWhileWriterIsOpen) {
  RecordProperty("req", "K-40|K-44|ADR-0042");
  World w;
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  am::application::DedupOptions o;
  o.output = w.work / "matches.jsonl";
  o.publication.directory_sync = []() -> am::Result<void> {
    return am::Error::make(am::Errc::io_error, "Injected directory flush failure");
  };
  const auto before = w.scalar("SELECT group_concat(key||'='||value) FROM meta");
  auto result = take(am::application::dedup_library(w.root, o, [](const J&) -> am::Result<void> { return {}; }));
  ASSERT_TRUE(fs::exists(*o.output));
  ASSERT_EQ(result.diagnostics.size(), 1u);
  EXPECT_EQ(result.diagnostics[0].message_id, "am.storage.publish_not_durable");
  auto repeat = am::application::dedup_library(w.root, o, {});
  ASSERT_FALSE(repeat);
  EXPECT_EQ(repeat.error().message_id, "am.match.output_exists");
  std::stop_source stop;
  o.output = w.work / "cancelled.jsonl";
  o.matching.stop = stop.get_token();
  o.matching.progress = [&](auto, auto) { stop.request_stop(); };
  auto cancelled = am::application::dedup_library(w.root, o, {});
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  EXPECT_FALSE(fs::exists(*o.output));
  for (const auto& p : fs::directory_iterator(w.work))
    EXPECT_FALSE(p.path().filename().string().starts_with(".am-dedup-"));
  EXPECT_EQ(w.scalar("SELECT group_concat(key||'='||value) FROM meta"), before);
}
TEST(Match, SchemaFixturesAndMetadataCompatibilityAreReadOnly) {
  RecordProperty("req", "K-40|K-44|ADR-0042");
  World w;
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  const auto artifacts = test_scratch::artifact(test_scratch::project() / ".cache/match-result-cases");
  unsigned i = 0;
  for (const auto& row : w.run()) {
    std::ofstream out(artifacts / (std::to_string(i++) + ".json"));
    out << row;
  }
  EXPECT_EQ(w.scalar("PRAGMA user_version"), "3");
  for (const auto* key : {"minhash_algo", "name_key_algo"}) {
    const auto old = w.scalar(std::string("SELECT value FROM meta WHERE key='") + key + "'");
    take(am::db::IndexStore(w.library.database(am::library::DatabaseKind::index)).set_meta(key, "other"));
    auto bad = am::application::dedup_library(w.root, {}, [](const J&) -> am::Result<void> { return {}; });
    ASSERT_FALSE(bad);
    EXPECT_EQ(bad.error().message_id, "am.match.index_rebuild_required");
    EXPECT_EQ(w.scalar(std::string("SELECT value FROM meta WHERE key='") + key + "'"), "other");
    take(am::db::IndexStore(w.library.database(am::library::DatabaseKind::index)).set_meta(key, old));
  }
  take(w.db.exec("PRAGMA user_version=2"));
  auto old = am::application::dedup_library(w.root, {}, {});
  ASSERT_FALSE(old);
  EXPECT_EQ(old.error().message_id, "am.match.index_rebuild_required");
  EXPECT_EQ(w.scalar("PRAGMA user_version"), "2");
}

TEST(Match, BandOwnerLookupUsesIndexRatherThanScanningAllBands) {
  RecordProperty("req", "K-40|K-112|ADR-0042");
  World w;
  w.put(w.record(1, {1}));
  auto query =
      take(w.db.prepare("EXPLAIN QUERY PLAN SELECT y.asset_id FROM asset_lsh x JOIN asset_lsh y ON x.band=y.band AND "
                        "x.bucket=y.bucket WHERE x.asset_id=?"));
  take(query.bind(1, id(1)));
  std::string plan;
  while (take(query.step()) == am::db::Step::row) plan += take(query.text(3)) + "\n";
  EXPECT_NE(plan.find("asset_lsh_asset"), std::string::npos) << plan;
  EXPECT_EQ(plan.find("SCAN x"), std::string::npos) << plan;
}
