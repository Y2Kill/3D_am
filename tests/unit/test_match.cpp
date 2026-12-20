#include <gtest/gtest.h>

#include <sqlite3.h>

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
#include "am/storage/library/backup.hpp"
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
// A2-015: a child constraint failure cannot publish a partial projection.
TEST(Match, FailedCompositeInsertCannotCommit) {
  RecordProperty("req","ADR-0007");
  for (bool rebuilt : {false,true}) {
    World w;
    am::db::IndexStore store(w.library.database(am::library::DatabaseKind::index));
    {
      auto tx = take(store.begin_rebuild());
      auto row = w.record(1,{1});
      row.files.push_back(row.files.front());
      EXPECT_FALSE(tx.insert(row));
      EXPECT_FALSE(rebuilt ? tx.commit("now") : tx.commit());
    }
    EXPECT_EQ(take(store.count()),0);
    EXPECT_FALSE(take(store.rebuild_required()));
  }
}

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
  EXPECT_EQ(w.scalar("PRAGMA user_version"), "4");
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

namespace {
std::vector<J> relations(World& w, am::match::RelationsOptions options = {}) {
  if (options.action.empty()) options.action = "list";
  std::vector<J> rows;
  take(am::match::Relations(w.library).run(options, [&](const J& r) -> am::Result<void> {
    rows.push_back(r);
    return {};
  }));
  return rows;
}
am::match::RelationsOptions decision(const std::string& kind, unsigned a = 1, unsigned b = 2) {
  am::match::RelationsOptions o;
  o.action = "set";
  o.kind = kind;
  o.pairs = {{id(a), id(b)}};
  return o;
}
J exchange(const std::vector<J>& rows) {
  auto entries = J::array();
  for (auto r : rows) {
    r.erase("rel_id");
    r.erase("state");
    r.erase("current_revisions");
    entries.push_back(r);
  }
  return {{"format", "am-relations"},
          {"version", 1},
          {"library_id", am::Uuid::v7().to_string()},
          {"created_at", "2026-12-11T00:00:00Z"},
          {"relations", entries}};
}
void json_file(const fs::path& path, const J& value) { std::ofstream(path, std::ios::binary) << value.dump(); }
}  // namespace
// A5-001: a reversed pair must preserve the owner of each FileID.
TEST(Relations, AuditReversedExchangePreservesFileOwners) {
  RecordProperty("req", "K-45|K-46");
  World w;
  w.put(w.record(1, {1}));
  auto b = w.record(2, {1});
  b.files.front().id = id(77);
  b.summary.revision = 4;
  w.put(b);
  relations(w, decision("duplicate"));
  const auto original = exchange(relations(w));
  auto swapped = original;
  auto& pair = swapped["relations"][0];
  std::swap(pair["a"], pair["b"]);
  for (auto& e : pair["evidence"])
    if (e["details"].contains("files"))
      for (auto& f : e["details"]["files"]) std::swap(f["a_ref"], f["b_ref"]);
  am::match::RelationsOptions o;
  o.action = "import";
  o.source = w.work / "swap.json";
  json_file(*o.source, swapped);
  EXPECT_EQ(relations(w, o)[0]["result"], "unchanged");
  auto clear = decision("duplicate");
  clear.action = "clear";
  relations(w, clear);
  EXPECT_EQ(relations(w, o)[0]["result"], "imported");
  EXPECT_EQ(exchange(relations(w))["relations"], original["relations"]);
  json_file(*o.source, original);
  EXPECT_EQ(relations(w, o)[0]["result"], "unchanged");
}

// A5-002: even an earlier occurrence of a repeated pair can invalidate the batch.
TEST(Relations, AuditOldReportRejectsWholeBatch) {
  RecordProperty("req", "K-45|K-47");
  World w;
  for (unsigned i = 1; i <= 3; ++i) w.put(w.record(i, {1}));
  const auto rows = w.run();
  auto o = decision("duplicate");
  o.pairs.clear();
  o.source = w.work / "old.jsonl";
  auto newer = w.record(3, {2});
  newer.summary.revision = 2;
  w.put(newer);
  auto current = rows[1];
  current["b"]["rev"] = 2;
  for (bool repeat : {false, true}) {
    std::ofstream file(*o.source);
    file << rows[0] << '\n' << rows[1] << '\n';
    if (repeat) file << current << '\n';
    file.close();
    auto result = am::match::Relations(w.library).run(o, {});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, am::Errc::invalid_argument);
    EXPECT_EQ(result.error().message_id, "am.relations.report_stale");
    EXPECT_TRUE(relations(w).empty());
  }
  std::ofstream(*o.source) << current << '\n' << current << '\n';
  relations(w, o);
  EXPECT_EQ(relations(w).size(), 1u);
}

// A5-009: decimal and exponent syntax must not round counters through double.
TEST(Relations, AuditExactCountersInBothInputFormats) {
  RecordProperty("req", "K-45|K-46|ADR-0038");
  World w;
  for (unsigned i = 1; i <= 2; ++i) w.put(w.record(i, {1}));
  relations(w, decision("related"));
  auto pair = w.run().front();
  auto doc = exchange(relations(w));
  for (bool report : {false, true}) {
    auto o = decision("related");
    o.pairs.clear();
    o.source = w.work / "counters.json";
    if (!report) o.action = "import";
    o.replace_conflicts = true;
    auto submit = [&](const std::string& token) {
      auto text = (report ? pair : doc).dump();
      const std::string field = "\"file_pairs\":";
      text.replace(text.find(field) + field.size(), 1, token);
      std::ofstream(*o.source) << text;
      return am::match::Relations(w.library).run(o, {});
    };
    take(submit("9007199254740992"));
    take(submit("9007199254740993.0"));
    EXPECT_NE(relations(w)[0].dump().find("9007199254740993"), std::string::npos);
    take(submit("1.8446744073709551615e19"));
    EXPECT_NE(relations(w)[0].dump().find("18446744073709551615"), std::string::npos);
    for (const auto* bad : {"18446744073709551616", "9007199254740992.1", "-1", "1e-500"}) {
      auto result = submit(bad);
      EXPECT_FALSE(result);
      if (!result) EXPECT_EQ(result.error().message_id, "am.relations.file_invalid");
    }
    take(submit("0.0e10"));
  }
}

// A5-010: same revision, different manifest. Bound and unbound exports must be identical.
TEST(Relations, AuditContentBindingIsPrivateAndRefreshable) {
  RecordProperty("req", "K-45|K-46|ADR-0042");
  World w;
  for (unsigned i = 1; i <= 2; ++i) w.put(w.record(i, {1}));
  auto set = decision("duplicate");
  relations(w, set);
  am::match::RelationsOptions out;
  out.action = "export";
  const auto saved = relations(w, out).front().dump();
  EXPECT_EQ(saved.find("_binding"), std::string::npos);
  auto changed = w.record(2, {1});
  changed.manifest_sha256 = hash(9);
  w.put(changed);
  EXPECT_EQ(relations(w)[0]["state"], "stale");
  out.state = "current";
  EXPECT_TRUE(relations(w, out).empty());
  am::match::Relations service(w.library);
  am::match::Options options;
  options.verdict = [&](const auto& a, const auto& b) { return service.verdict(a, b); };
  options.hide_decided = true;
  auto rows = w.run(options);
  ASSERT_EQ(rows.back()["pairs"], 1);
  EXPECT_EQ(rows.front()["verdict"]["state"], "stale");
  EXPECT_EQ(rows.front().dump().find("_binding"), std::string::npos);
  auto doc = exchange(relations(w));
  auto clear = set;
  clear.action = "clear";
  relations(w, clear);
  am::match::RelationsOptions in;
  in.action = "import";
  in.source = w.work / "unbound.json";
  json_file(*in.source, doc);
  relations(w, in);
  EXPECT_EQ(relations(w, out).front().dump(), saved);
  relations(w, set);
  EXPECT_EQ(w.run(options).back()["pairs"], 0);
  auto left = w.record(1, {1});
  left.manifest_sha256 = hash(7);
  w.put(left);
  EXPECT_EQ(relations(w)[0]["state"], "stale");
}

// A5-011: observe the full Engine load and transaction boundary without a timing threshold.
TEST(Relations, AuditManualEvidenceIsLocalAndPrecedesWrite) {
  RecordProperty("req", "K-40|K-45|K-112");
  World w;
  for (unsigned i = 1; i <= 52; ++i) w.put(w.record(i, i <= 2 ? std::vector<unsigned>{1, 2} : std::vector<unsigned>{1}));
  const auto expected = w.run().front()["evidence"];
  struct Trace {
    sqlite3* user;
    int reads = 0, loads = 0, locked = 0;
  } trace{w.library.database(am::library::DatabaseKind::userdata)};
  auto* index = w.library.database(am::library::DatabaseKind::index);
  sqlite3_trace_v2(index, SQLITE_TRACE_STMT, [](unsigned, void* p, void*, void* sql) {
    auto& t = *static_cast<Trace*>(p);
    const std::string_view statement(static_cast<const char*>(sql));
    if (statement.starts_with("SELECT")) {
      ++t.reads;
      if (!sqlite3_get_autocommit(t.user)) ++t.locked;
      if (statement.find("FROM assets ORDER BY asset_id") != statement.npos) ++t.loads;
    }
    return 0;
  }, &trace);
  auto result = am::match::Relations(w.library).run(decision("related"), {});
  sqlite3_trace_v2(index, 0, nullptr, nullptr);
  ASSERT_TRUE(result);
  EXPECT_GT(trace.reads, 0);
  EXPECT_EQ(trace.loads, 0);
  EXPECT_EQ(trace.locked, 0);
  EXPECT_EQ(relations(w).front()["evidence"], expected);
}

// D-1: an unexpected exception must roll back, without blaming an input file.
TEST(Relations, AuditUnexpectedFailureIsInternal) {
  RecordProperty("req", "K-47|ADR-0032");
  World w;
  for (unsigned i = 1; i <= 2; ++i) w.put(w.record(i, {1}));
  auto o = decision("duplicate");
  o.after_pair = [](std::size_t) -> am::Result<void> { throw std::runtime_error("injected"); };
  auto result = am::match::Relations(w.library).run(o, {});
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, am::Errc::internal);
  EXPECT_EQ(result.error().message_id, "am.internal");
  EXPECT_TRUE(relations(w).empty());
}
TEST(Relations, FourKindsCanonicalReplacementStalenessAndOrphans) {
  RecordProperty("req", "K-45|K-46|K-47|ADR-0042");
  World w;
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  for (const auto* kind : {"duplicate", "related", "not_duplicate", "deferred"}) {
    auto o = decision(kind, 2, 1);
    o.note = "Model review";
    relations(w, o);
    auto rows = relations(w);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0]["a"]["asset"], id(1));
    EXPECT_EQ(rows[0]["kind"], kind);
    EXPECT_EQ(rows[0]["state"], "current");
    EXPECT_TRUE(rows[0]["evidence"].is_array());
    EXPECT_EQ(rows[0]["note"], "Model review");
  }
  auto newer = w.record(2, {1});
  newer.summary.revision = 2;
  w.put(newer);
  EXPECT_EQ(relations(w)[0]["state"], "stale");
  relations(w, decision("not_duplicate"));
  EXPECT_EQ(relations(w)[0]["state"], "current");
  newer.summary.in_trash = true;
  w.put(newer);
  EXPECT_EQ(relations(w)[0]["state"], "orphan");
  auto clear = decision("not_duplicate");
  clear.action = "clear";
  relations(w, clear);
  EXPECT_TRUE(relations(w).empty());
  w.put(w.record(3, {3}));
  relations(w, decision("related", 1, 3));
  EXPECT_EQ(relations(w)[0]["evidence"], J({{"manual", true}}));
}
TEST(Relations, HideDecidedAndResumeRetainGroupsAndCanonicalPairOrder) {
  RecordProperty("req", "K-45|K-47|ADR-0042");
  World w;
  for (unsigned n = 1; n <= 3; ++n) w.put(w.record(n, {1}));
  relations(w, decision("not_duplicate"));
  am::match::Relations service(w.library);
  am::match::Options o;
  o.verdict = [&](const auto& a, const auto& b) { return service.verdict(a, b); };
  auto rows = w.run(o);
  ASSERT_EQ(rows[0]["verdict"]["state"], "current");
  o.hide_decided = true;
  rows = w.run(o);
  EXPECT_EQ(rows.back()["pairs"], 2);
  auto changed = w.record(2, {1});
  changed.summary.revision = 2;
  w.put(changed);
  rows = w.run(o);
  EXPECT_EQ(rows.back()["pairs"], 3);
  EXPECT_EQ(rows[0]["verdict"]["state"], "stale");
  o.after = std::array<std::string, 2>{id(1), id(2)};
  rows = w.run(o);
  EXPECT_EQ(rows.back()["pairs"], 2);
  ASSERT_EQ(rows[rows.size() - 2]["type"], "group");
  EXPECT_EQ(rows[rows.size() - 2]["edges"].size(), 3u);
  EXPECT_EQ(rows[0]["a"]["asset"], id(1));
  EXPECT_EQ(rows[0]["b"]["asset"], id(3));
  EXPECT_EQ(rows[1]["a"]["asset"], id(2));
  EXPECT_EQ(rows[1]["b"]["asset"], id(3));
}
TEST(Relations, BulkConfirmationAndInjectedFailureAreAtomicAndJournalIsPostCommit) {
  RecordProperty("req", "K-45|K-46|K-47");
  World w;
  w.put(w.record(1, {1}));
  am::match::RelationsOptions o = decision("related");
  o.pairs.clear();
  const auto input = w.work / "matches.jsonl";
  {
    std::ofstream file(input);
    for (unsigned i = 2; i <= 26; ++i) {
      w.put(w.record(i, {i}));
      file << J{{"format", "am-match-result"},
                {"version", 1},
                {"type", "pair"},
                {"id", id(1) + ":" + id(i)},
                {"a", {{"asset", id(1)}, {"rev", 1}}},
                {"b", {{"asset", id(i)}, {"rev", 1}}},
                {"level", "file"},
                {"evidence",
                 J::array(
                     {{{"method", "name_size"}, {"kind", "name_size"}, {"exact", false}, {"details", J::object()}}})}}
           << '\n';
    }
  }
  o.source = input;
  o.filters = {"method=name_size", "kind=name_size"};
  auto denied = am::match::Relations(w.library).run(o, {});
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().message_id, "am.cli.confirmation_required");
  EXPECT_EQ(denied.error().ctx.detail, "25");
  o.confirmed = true;
  o.after_pair = [](std::size_t count) -> am::Result<void> {
    if (count == 13) return am::Error::make(am::Errc::io_error, "Injected failure");
    return {};
  };
  EXPECT_FALSE(am::match::Relations(w.library).run(o, {}));
  EXPECT_TRUE(relations(w).empty());
  o.after_pair = {};
  auto result = take(am::match::Relations(w.library).run(o, {}));
  EXPECT_EQ(result.summary["pairs"], 25);
  EXPECT_EQ(relations(w).size(), 25u);
  auto state = am::db::Connection::borrow(w.library.database(am::library::DatabaseKind::state));
  take(
      state.exec("CREATE TRIGGER fail_relation_log BEFORE INSERT ON op_log BEGIN SELECT RAISE(ABORT,'injected'); END"));
  auto set = decision("duplicate");
  auto logged = take(am::match::Relations(w.library).run(set, {}));
  ASSERT_EQ(logged.warnings.size(), 1u);
  EXPECT_EQ(logged.warnings[0].message_id, "am.relations.log_failed");
  EXPECT_EQ(relations(w)[0]["kind"], "duplicate");
}
TEST(Relations, ImportValidatesBeforeWritesAndComparesMeaningfulFields) {
  RecordProperty("req", "K-45|K-46|K-47");
  World w;
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  relations(w, decision("duplicate"));
  auto original = relations(w)[0];
  auto document = exchange({original});
  const auto file = w.work / "relations.json";
  am::match::RelationsOptions o;
  o.action = "import";
  o.source = file;
  json_file(file, document);
  auto reports = relations(w, o);
  ASSERT_EQ(reports[0]["result"], "unchanged");
  EXPECT_EQ(relations(w)[0], original);
  document["relations"][0]["a"]["rev"] = 2;
  json_file(file, document);
  reports = relations(w, o);
  EXPECT_EQ(reports[0]["result"], "conflict");
  EXPECT_EQ(reports[0]["differs"], J::array({"a_rev"}));
  o.replace_conflicts = true;
  reports = relations(w, o);
  EXPECT_EQ(reports[0]["result"], "replaced");
  EXPECT_EQ(relations(w)[0]["state"], "stale");
  EXPECT_NE(relations(w)[0]["rel_id"], original["rel_id"]);
  document["relations"][0]["kind"] = "scale_of";
  json_file(file, document);
  EXPECT_EQ(relations(w, o)[0]["result"], "skipped_unsupported_kind");
  document["relations"][0]["kind"] = "related";
  document["relations"][0]["b"]["asset"] = id(3);
  json_file(file, document);
  EXPECT_EQ(relations(w, o)[0]["result"], "skipped_missing_asset");
  auto before = relations(w);
  document = exchange({original});
  auto reversed = document["relations"][0];
  std::swap(reversed["a"], reversed["b"]);
  document["relations"].push_back(reversed);
  json_file(file, document);
  auto invalid = am::match::Relations(w.library).run(o, {});
  ASSERT_FALSE(invalid);
  EXPECT_EQ(invalid.error().message_id, "am.relations.file_invalid");
  EXPECT_EQ(relations(w), before);
  document = exchange({original});
  document["relations"][0]["kind"] = "unknown";
  json_file(file, document);
  EXPECT_FALSE(am::match::Relations(w.library).run(o, {}));
  document = exchange({original});
  document["relations"][0]["b"] = document["relations"][0]["a"];
  json_file(file, document);
  EXPECT_FALSE(am::match::Relations(w.library).run(o, {}));
  document = exchange({original});
  document["version"] = 2;
  json_file(file, document);
  EXPECT_FALSE(am::match::Relations(w.library).run(o, {}));
  document = exchange({original});
  document["relations"][0]["updated_at"] = "not-a-date";
  json_file(file, document);
  EXPECT_FALSE(am::match::Relations(w.library).run(o, {}));
  document = exchange({original});
  document["relations"][0]["evidence"] = {{"path", "private/file.stl"}};
  json_file(file, document);
  EXPECT_FALSE(am::match::Relations(w.library).run(o, {}));
  EXPECT_EQ(relations(w), before);
}
TEST(Relations, RestoreKeepsSupersededRowsAndExportOnlyEffectiveVerdict) {
  RecordProperty("req", "K-45|K-46|K-47");
  World source, target;
  for (auto* w : {&source, &target}) {
    w->put(w->record(1, {1}));
    w->put(w->record(2, {1}));
  }
  relations(source, decision("duplicate"));
  relations(target, decision("not_duplicate"));
  auto from = am::db::Connection::borrow(source.library.database(am::library::DatabaseKind::userdata));
  take(from.exec("UPDATE relations SET updated_at='2026-01-01T00:00:00Z'"));
  const auto snapshot = source.work / "userdata.sqlite";
  take(am::library::backup_database(source.library.database(am::library::DatabaseKind::userdata), snapshot));
  am::library::UserdataMergeOptions merge;
  merge.tables = {"relations"};
  take(am::library::merge_userdata(target.library.database(am::library::DatabaseKind::userdata), snapshot, merge));
  auto rows = relations(target);
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0]["kind"], "not_duplicate");
  EXPECT_EQ(rows[0]["state"], "current");
  EXPECT_EQ(rows[1]["state"], "superseded");
  am::match::RelationsOptions exporting;
  exporting.action = "export";
  rows = relations(target, exporting);
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0]["kind"], "not_duplicate");
  EXPECT_FALSE(rows[0].contains("state"));
  auto user = am::db::Connection::borrow(target.library.database(am::library::DatabaseKind::userdata));
  take(
      user.exec("UPDATE relations SET updated_at=CASE kind WHEN 'duplicate' THEN '2026-12-12T00:00:00.0001Z' ELSE "
                "'2026-12-12T00:00:00Z' END"));
  EXPECT_EQ(relations(target)[0]["kind"], "duplicate");
  take(
      user.exec("UPDATE relations SET updated_at=CASE kind WHEN 'duplicate' THEN '2026-12-12T01:00:00+01:00' ELSE "
                "'2026-12-12T00:00:00Z' END"));
  auto winner = take(user.prepare("SELECT kind FROM relations ORDER BY rel_id DESC LIMIT 1"));
  take(winner.step());
  EXPECT_EQ(relations(target)[0]["kind"], take(winner.text(0)));
  relations(target, decision("related"));
  EXPECT_EQ(relations(target).size(), 1u);
}
TEST(Relations, ReviewGenerationRollbackRebuildAndAmbiguousNamesAfterRestore) {
  RecordProperty("req", "K-45|K-46|K-47|ADR-0042");
  World w;
  const auto first_instance = w.scalar("SELECT value FROM meta WHERE key='index_instance'");
  EXPECT_FALSE(first_instance.empty());
  EXPECT_EQ(w.scalar("SELECT value FROM meta WHERE key='index_generation'"), "0");
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  EXPECT_EQ(w.scalar("SELECT value FROM meta WHERE key='index_generation'"), "2");
  am::db::IndexStore store(w.library.database(am::library::DatabaseKind::index));
  take(store.mark({id(1), "warn", "", {}}));
  take(store.remove(id(99)));
  EXPECT_EQ(w.scalar("SELECT value FROM meta WHERE key='index_generation'"), "4");
  {
    auto tx = take(store.begin_sync());
    take(tx.insert(w.record(3, {1})));
  }
  EXPECT_EQ(w.scalar("SELECT value FROM meta WHERE key='index_generation'"), "4");
  {
    // An empty sync commit writes nothing and must not invalidate saved reviews.
    auto tx = take(store.begin_sync());
    take(tx.commit());
  }
  EXPECT_EQ(w.scalar("SELECT value FROM meta WHERE key='index_generation'"), "4");
  am::match::Relations service(w.library);
  am::match::ReviewOptions o;
  o.action = "save";
  o.name = "review";
  o.cursor = std::array<std::string, 2>{id(1), id(2)};
  const auto saved = take(service.review(o, {})).summary;
  auto review_id = saved["review_id"].get<std::string>();
  am::match::Options resumed;
  EXPECT_FALSE(take(service.resume(resumed, "review", {})));
  EXPECT_EQ(resumed.after, o.cursor);
  const auto created = take(service.get_review("review", {}))["created_at"];
  take(service.review(o, {}));
  EXPECT_EQ(take(service.get_review("review", {}))["created_at"], created);
  {
    auto tx = take(store.begin_sync());
    take(tx.insert(w.record(3, {1})));
    take(tx.commit());
  }
  EXPECT_TRUE(take(service.resume(resumed, {}, review_id)));
  {
    auto tx = take(store.begin_rebuild());
    take(tx.insert(w.record(1, {1})));
  }
  EXPECT_EQ(w.scalar("SELECT value FROM meta WHERE key='index_instance'"), first_instance);
  {
    auto tx = take(store.begin_rebuild());
    take(tx.insert(w.record(1, {1})));
    take(tx.commit("2026-12-11T00:00:00Z"));
  }
  EXPECT_NE(w.scalar("SELECT value FROM meta WHERE key='index_instance'"), first_instance);
  World second;
  am::match::Relations other(second.library);
  take(other.review(o, {}));
  const auto snapshot = second.work / "userdata.sqlite";
  take(am::library::backup_database(second.library.database(am::library::DatabaseKind::userdata), snapshot));
  am::library::UserdataMergeOptions merge;
  merge.tables = {"dedup_reviews"};
  take(am::library::merge_userdata(w.library.database(am::library::DatabaseKind::userdata), snapshot, merge));
  auto ambiguous = service.get_review("review", {});
  ASSERT_FALSE(ambiguous);
  EXPECT_EQ(ambiguous.error().message_id, "am.dedup.review_name_ambiguous");
  EXPECT_NE(ambiguous.error().ctx.detail.find(review_id), std::string::npos);
  o.action = "delete";
  o.name.clear();
  o.id = review_id;
  take(service.review(o, {}));
  EXPECT_TRUE(service.get_review("review", {}));
  const auto old_instance = w.scalar("SELECT value FROM meta WHERE key='index_instance'");
  take(w.library.reset_index());
  auto fresh = am::db::Connection::borrow(w.library.database(am::library::DatabaseKind::index));
  auto q = take(fresh.prepare("SELECT value FROM meta WHERE key='index_generation'"));
  ASSERT_EQ(take(q.step()), am::db::Step::row);
  EXPECT_EQ(take(q.text(0)), "0");
  auto instance = take(fresh.prepare("SELECT value FROM meta WHERE key='index_instance'"));
  ASSERT_EQ(take(instance.step()), am::db::Step::row);
  EXPECT_NE(take(instance.text(0)), old_instance);
}
TEST(Relations, ExportPublicationWarnsWithoutLosingOutputAndNeverReplaces) {
  RecordProperty("req", "K-46|K-47");
  World w;
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  relations(w, decision("related"));
  am::match::RelationsOptions o;
  o.action = "export";
  const auto target = w.work / "export.json";
  am::storage::fs::PublishOptions publication;
  publication.directory_sync = []() -> am::Result<void> {
    return am::Error::make(am::Errc::io_error, "Injected directory flush failure");
  };
  const auto result = take(am::application::relations_library(w.root, o, {}, target, {}, publication));
  ASSERT_EQ(result.diagnostics.size(), 1u);
  EXPECT_EQ(result.diagnostics[0].message_id, "am.storage.publish_not_durable");
  std::ifstream file(target);
  J document;
  file >> document;
  file.close();
  ASSERT_EQ(document["relations"].size(), 1u);
  EXPECT_EQ(document["relations"][0]["kind"], "related");
  auto repeated = am::application::relations_library(w.root, o, {}, target);
  ASSERT_FALSE(repeated);
  EXPECT_EQ(repeated.error().message_id, "am.match.output_exists");
  for (const auto& entry : fs::directory_iterator(w.work))
    EXPECT_FALSE(entry.path().filename().string().starts_with(".am-relations-"));
}
TEST(Relations, ImportedRevisionNumbersRemainExactAcrossDecimalAndExponentSyntax) {
  RecordProperty("req", "K-45|K-46|ADR-0038");
  World w;
  w.put(w.record(1, {1}));
  w.put(w.record(2, {1}));
  relations(w, decision("related"));
  const auto file = w.work / "exact.json";
  am::match::RelationsOptions o;
  o.action = "import";
  o.source = file;
  o.replace_conflicts = true;
  const auto original = relations(w)[0];
  auto import = [&](const std::string& integer, const std::string& spelling) {
    auto value = exchange({original});
    value["relations"][0]["a"]["rev"] = std::stoll(integer);
    auto text = value.dump();
    const auto position = text.find(integer);
    EXPECT_NE(position, std::string::npos);
    text.replace(position, integer.size(), spelling);
    std::ofstream(file, std::ios::binary) << text;
    return am::match::Relations(w.library).run(o, {});
  };
  take(import("9007199254740993", "9.007199254740993e15"));
  EXPECT_EQ(relations(w)[0]["a"]["rev"], INT64_C(9007199254740993));
  take(import("9223372036854775807", "9223372036854775807.0"));
  EXPECT_EQ(relations(w)[0]["a"]["rev"], std::numeric_limits<std::int64_t>::max());
  EXPECT_FALSE(import("9223372036854775807", "9223372036854775808.0"));
  EXPECT_EQ(relations(w)[0]["a"]["rev"], std::numeric_limits<std::int64_t>::max());
}

TEST(Match, ExcludedFailedAndDirectoryCrcEntriesNeverLinkAssets) {
  RecordProperty("req", "K-33|SC-15");
  World w;
  for(unsigned i=1;i<=2;++i) {
    auto r=w.record(i,{i});
    for(unsigned j=0;j<4;++j)
      r.entries.push_back({id(80+j),id(71),id(70),"part","part",j==3?"directory":"file",
        j==0?"excluded":j==1?"failed":j==2?"unavailable":"included","13","abcd0000",{}});
    w.put(r);
  }
  am::match::Options o;o.include_weak=true;
  EXPECT_EQ(w.run(o).back()["pairs"],0);
  auto focus=take(am::match::Service(w.library.database(am::library::DatabaseKind::index)).find_for_asset(id(1),o));
  EXPECT_TRUE(focus.empty());
}

TEST(Match, ImportCandidateKeyQueriesUseIndexes) {
  RecordProperty("req", "K-33|SC-15");
  World w;
  const std::vector<std::pair<std::string,std::string>> queries={
    {"SELECT DISTINCT f.asset_id FROM files f JOIN assets a USING(asset_id) WHERE f.sha256=? AND f.size<>'0' AND f.origin_kind IN ('imported','user_added') AND a.in_trash=0 AND a.health IN ('ok','warn')","files_sha"},
    {"SELECT DISTINCT f.asset_id FROM input_objects f JOIN assets a USING(asset_id) WHERE f.sha256=? AND f.size<>'0' AND a.in_trash=0 AND a.health IN ('ok','warn')","input_objects_sha"},
    {"SELECT DISTINCT f.asset_id FROM files f JOIN assets a USING(asset_id) WHERE f.name_key=?1 AND length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND f.origin_kind IN ('imported','user_added') AND a.in_trash=0 AND a.health IN ('ok','warn')","files_name_size"},
    {"SELECT DISTINCT f.asset_id FROM input_objects f JOIN assets a USING(asset_id) WHERE f.name_key=?1 AND length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND a.in_trash=0 AND a.health IN ('ok','warn')","input_objects_name_size"},
    {"SELECT DISTINCT f.asset_id FROM input_entries f JOIN assets a USING(asset_id) WHERE f.crc32=?1 AND length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND f.entry_kind='file' AND f.result IN ('included','included_renamed') AND a.in_trash=0 AND a.health IN ('ok','warn')","input_entries_crc_size"},
    {"SELECT asset_id FROM assets WHERE set_sha256=?","assets_set_sha256"},
    {"SELECT asset_id FROM asset_lsh WHERE band=? AND bucket=?","INDEX"}};
  for(const auto& [sql,index]:queries) {
    SCOPED_TRACE(sql);
    auto query=take(w.db.prepare("EXPLAIN QUERY PLAN "+sql));std::string plan;
    while(take(query.step())==am::db::Step::row)plan+=take(query.text(3))+"\n";
    EXPECT_NE(plan.find(index),std::string::npos)<<plan;
    EXPECT_EQ(plan.find("SCAN f"),std::string::npos)<<plan;
  }
}
