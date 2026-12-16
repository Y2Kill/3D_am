#include <gtest/gtest.h>

#include <random>
#include <set>

#include "../support/scratch.hpp"
#include "am/application/query_service.hpp"
#include "am/foundation/uuid.hpp"
#include "../performance/gen_library/plan.hpp"

namespace {
namespace query = am::catalog::query;
using Json = query::Json;

const std::vector<std::string> examples{"",
                                        "blue OR tag:red",
                                        "tag:a tag:b -tag:c",
                                        "(tag:a OR tag:b) -format:stl",
                                        "in:trash",
                                        "category:A\\/B/C",
                                        "name:\"cool part.stl\"",
                                        "tag:\"-x\"",
                                        "tag:\"OR\"",
                                        "cat:日本",
                                        "src:\"A B\"",
                                        "\"two words\"",
                                        "unknown:literal",
                                        "size:1.5KiB..2MB",
                                        "files:>=3",
                                        "modified:2026-01-02",
                                        "added:>=2026-01-01T00:00:00.00100Z",
                                        "field:user:00000000-0000-4000-8000-000000000001",
                                        "health:ok"};
TEST(CatalogQuery, GrammarAndFixedSeedRoundTrip) {
  RecordProperty("req", "K-62");
  std::vector<Json> leaves;
  for (const auto& text : examples) {
    auto parsed = perf::take(query::parse(text));
    auto printed = perf::take(query::print(parsed));
    ASSERT_TRUE(printed.at("expressible")) << text;
    ASSERT_EQ(perf::take(query::parse(printed.at("text").get<std::string>())), parsed) << text;
    if (!parsed.at("where").is_null()) leaves.push_back(parsed.at("where"));
  }
  std::mt19937 random(67);
  auto generate = [&](auto&& self, unsigned depth) -> Json {
    auto choice = random() % 5;
    if (!depth || choice < 2) return leaves[random() % leaves.size()];
    if (choice == 2) return Json{{"not", self(self, depth - 1)}};
    Json group = Json::array();
    unsigned count = 2 + random() % 2;
    for (unsigned i = 0; i < count; ++i) group.push_back(self(self, depth - 1));
    return Json{{choice == 3 ? "any" : "all", group}};
  };
  for (int i = 0; i < 10000; ++i) {
    auto q = perf::take(query::normalize({{"v", 1},
                                          {"where", generate(generate, 3)},
                                          {"trash", i % 3 == 0   ? "only"
                                                    : i % 3 == 1 ? "exclude"
                                                                 : "include"}}));
    auto printed = perf::take(query::print(q));
    ASSERT_TRUE(printed.at("expressible")) << q;
    ASSERT_EQ(perf::take(query::parse(printed.at("text").get<std::string>())), q);
  }
  EXPECT_EQ(perf::take(query::parse("size:1.5KiB"))["where"]["value"], "1536");
  EXPECT_EQ(perf::take(query::parse("size:18446744073709551615"))["where"]["value"], "18446744073709551615");
  for (auto text : {"size:18446744073709551616", "size:0.1B", "added:2026-02-29", "tag:", "tag:-x", "tag:OR"})
    EXPECT_EQ(query::parse(text).error().message_id, "am.query.invalid_value");
  for (auto text : {"(in:trash)", "-in:trash", "blue OR in:trash", "in:trash OR blue", "in:trash trash:include"})
    EXPECT_EQ(query::parse(text).error().message_id, "am.query.parse_error");
  auto e = query::parse("я😀 \"oops");
  ASSERT_FALSE(e);
  EXPECT_EQ(e.error().ctx.detail, "3");
  auto p = perf::take(query::print({{"v", 1}, {"where", nullptr}, {"scope", "all"}}));
  EXPECT_FALSE(p.at("expressible"));
}

struct LibraryFixture {
  std::filesystem::path root = test_scratch::directory(AM_QUERY_TEST_ROOT) / am::Uuid::v4().to_string();
  std::string library_id;
  std::vector<std::string> ids;
  LibraryFixture() {
    library_id = perf::take(am::library::Library::init(root)).library_id;
    auto catalog = perf::take(am::catalog::Catalog::open(root, perf::options(true)));
    perf::take(catalog.indexer().rebuild());
    perf::Parameters params;
    params.query_profile = true;
    for (unsigned i = 0; i < 8; ++i) {
      auto a = perf::asset(params, i);
      a.metadata["title"] = i < 2 ? "blue" : "other";
      if (i == 2) a.metadata["description"] = "blue";
      a.metadata["tags"] = i < 4 ? perf::Json::array({"red"}) : perf::Json::array({"green"});
      a.metadata["categories"] =
          perf::Json::array({{{"path", perf::Json::array({i % 2 ? "Blue" : "Other", "nested"})}}});
      perf::create(catalog, a, root / "scratch");
      ids.push_back(a.id);
      auto snapshot = perf::take(catalog.library().assets().snapshot({library_id, a.id}));
      auto manifest = Json::parse(snapshot.manifest_text());
      EXPECT_EQ(manifest.at("files")[0].at("type").at("id"), a.files[0].path.substr(a.files[0].path.rfind('.') + 1));
      EXPECT_EQ(manifest.at("files")[0].at("type").at("by"), "extension");
      auto verified = perf::take(am::repository::verify_snapshot(snapshot));
      EXPECT_EQ(verified.v1, am::repository::CheckStatus::passed);
      EXPECT_EQ(verified.v2, am::repository::CheckStatus::passed);
      EXPECT_EQ(verified.v3, am::repository::CheckStatus::passed);
      EXPECT_EQ(verified.container_verification, am::repository::ContainerVerification::full);
    }
  }
};
TEST(CatalogQuery, PageTiesScopesRankAndStaleness) {
  RecordProperty("req", "K-62|K-15");
  LibraryFixture w;
  auto s = perf::take(query::Service::open(w.root));
  auto q = perf::take(query::parse("blue OR tag:red"));
  auto first = perf::take(s.page(q, 1));
  auto cursor = first.at("next_cursor").get<std::string>();
  std::size_t total = perf::take(s.count(q)).at("count");
  ASSERT_EQ(total, 6u);
  for (auto key : {"relevance", "added", "modified", "title", "size", "files"})
    for (auto dir : {"asc", "desc"}) {
      auto ordered = q;
      ordered["sort"] = {{"key", key}, {"dir", dir}};
      std::set<std::string> seen;
      std::vector<std::string> order;
      std::string after;
      do {
        auto page = perf::take(s.page(ordered, 1, after));
        ASSERT_EQ(page.at("rows").size(), 1u);
        const auto& row = page.at("rows")[0];
        EXPECT_EQ(row.at("library_id"), w.library_id);
        auto id = row.at("asset_id").get<std::string>();
        ASSERT_TRUE(seen.insert(id).second);
        order.push_back(id);
        if (page.at("next_cursor").is_null()) break;
        after = page.at("next_cursor").get<std::string>();
      } while (seen.size() <= total);
      EXPECT_EQ(seen.size(), total);
      if (std::string_view(key) == "relevance" && std::string_view(dir) == "desc") {
        ASSERT_EQ(order.size(), 6u);
        EXPECT_EQ((std::set<std::string>{order[0], order[1]}), (std::set<std::string>{w.ids[0], w.ids[1]}));
        EXPECT_EQ(order[2], w.ids[2]);
        EXPECT_EQ((std::set<std::string>{order[3], order[4], order[5]}),
                  (std::set<std::string>{w.ids[3], w.ids[5], w.ids[7]}));
      }
    }
  auto other = q;
  other["trash"] = "include";
  EXPECT_EQ(s.page(other, 1, cursor).error().message_id, "am.query.cursor_stale");
  EXPECT_EQ(s.page(q, 1, "not-a-cursor").error().message_id, "am.query.cursor_invalid");
  auto all = q;
  all["scope"] = "all";
  EXPECT_EQ(s.count(all).error().message_id, "am.query.scope_unsupported");
  auto before = perf::take(s.facets(q, {"format"})).at("facets");
  {
    auto catalog = perf::take(am::catalog::Catalog::open(w.root, perf::options(true)));
    perf::take(catalog.indexer().rebuild());
  }
  EXPECT_EQ(before, perf::take(s.facets(q, {"format"})).at("facets"));
  auto fresh = perf::take(s.page(q, 1)).at("next_cursor").get<std::string>();
  {
    auto catalog = perf::take(am::catalog::Catalog::open(w.root, perf::options(true)));
    am::repository::ChangeRequest change;
    change.ref = {w.library_id, w.ids[0]};
    change.expected_rev = 1;
    change.ops.push_back(am::repository::SetMetadata{"asset", "title", "Renamed!"});
    perf::take(catalog.change(change));
  }
  EXPECT_EQ(s.page(q, 1, fresh).error().message_id, "am.query.cursor_stale");
  auto archive = perf::take(s.page(perf::take(query::parse("original_0.zip"))));
  ASSERT_EQ(archive.at("rows").size(), 1u);
  EXPECT_EQ(archive.at("rows")[0].at("asset_id"), w.ids[0]);
  EXPECT_EQ(archive.at("rows")[0].at("title"), "Renamed!");
  const auto data = perf::asset(perf::Parameters{}, 0);
  auto name = std::filesystem::path(data.files[0].path).filename().string();
  auto inner = perf::take(s.page(perf::take(query::parse("name:" + name))));
  EXPECT_TRUE(std::any_of(inner.at("rows").begin(), inner.at("rows").end(),
                          [&](const Json& row) { return row.at("asset_id") == w.ids[0]; }));
  am::application::FindOptions options;
  options.text = "original_0.zip";
  EXPECT_EQ(perf::take(am::application::find_library(w.root, options)), archive);
}
TEST(CatalogQuery, FacetRemovalAndCancellationReleasesReader) {
  RecordProperty("req", "K-62");
  LibraryFixture w;
  auto s = perf::take(query::Service::open(w.root));
  auto counts = [&](std::string text) {
    return perf::take(s.facets(perf::take(query::parse(text)), {"tag"})).at("facets").at("tag");
  };
  EXPECT_EQ(counts("tag:red"), counts(""));
  EXPECT_EQ(counts("-tag:red"), counts(""));
  EXPECT_EQ(counts("tag:red OR tag:green"), counts(""));
  EXPECT_NE(counts("tag:red OR format:absent"), counts(""));
  // Enough synthetic category rows for multiple SQLite VM callbacks during count.
  auto c = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
  perf::take(
      c.exec("WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL SELECT x+1 FROM n WHERE x<5000) "
             "INSERT INTO asset_categories SELECT (SELECT asset_id FROM assets LIMIT 1),json_array('test'||x) FROM n"));
  std::stop_source source;
  int calls = 0;
  query::Execution exec{source.get_token(), [&] {
                          if (++calls == 4) source.request_stop();
                        }};
  auto query = perf::take(query::parse("nonexistent"));
  auto cancelled = s.count(query, exec);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  EXPECT_EQ(cancelled.error().message_id, "am.cancelled");
  EXPECT_EQ(perf::take(s.count(query)).at("count"), 0);
  auto checkpoint = perf::take(c.prepare("PRAGMA wal_checkpoint(TRUNCATE)"));
  EXPECT_EQ(perf::take(checkpoint.step()), am::db::Step::row);
  EXPECT_EQ(checkpoint.integer(0), 0);
}
TEST(CatalogQuery, NullableKeysExactSizesAndUtcInstants) {
  RecordProperty("req", "K-62");
  LibraryFixture w;
  auto db = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
  auto update = perf::take(db.prepare("UPDATE assets SET title=?,content_bytes=?,created_at=? WHERE asset_id=?"));
  for (std::size_t i = 0; i < w.ids.size(); ++i) {
    perf::take(update.reset());
    if (i < 2) {
      perf::take(update.bind_null(1));
      perf::take(update.bind_null(2));
    } else {
      perf::take(update.bind(1, i % 2 ? "Tie" : "tie"));
      perf::take(update.bind(2, i < 4 ? "18446744073709551615" : "2"));
    }
    perf::take(update.bind(3, i < 4 ? "2026-12-15T00:00:00Z" : "2026-12-15T00:00:00.00000000000001Z"));
    perf::take(update.bind(4, w.ids[i]));
    perf::take(update.step());
  }
  auto service = perf::take(query::Service::open(w.root));
  auto count = [&](std::string text) { return perf::take(service.count(perf::take(query::parse(text)))).at("count"); };
  EXPECT_EQ(count("size:>=18446744073709551615"), 2);
  EXPECT_EQ(count("-size:2"), 4);
  EXPECT_EQ(count("added:2026-12-15"), 8);
  EXPECT_EQ(count("added:>2026-12-15T01:00:00+01:00"), 4);
  EXPECT_EQ(count("added:2026-12-15T00:00:00.00000000000001000Z"), 4);
  for (auto key : {"title", "size"})
    for (auto dir : {"asc", "desc"}) {
      auto q = perf::take(query::parse(""));
      q["sort"] = {{"key", key}, {"dir", dir}};
      std::string after;
      std::set<std::string> ids;
      for (unsigned i = 0; i < 8; ++i) {
        auto page = perf::take(service.page(q, 1, after));
        ASSERT_EQ(page.at("rows").size(), 1u);
        const auto& row = page.at("rows")[0];
        EXPECT_EQ(row.at("content_bytes").is_null(), i >= 6);
        EXPECT_TRUE(ids.insert(row.at("asset_id").get<std::string>()).second);
        if (i < 7)
          after = page.at("next_cursor").get<std::string>();
        else
          EXPECT_TRUE(page.at("next_cursor").is_null());
      }
    }
}
TEST(CatalogQuery, KeysetAcrossTiesNullBoundariesDirectionsAndTrash) {
  RecordProperty("req", "K-62|ADR-0044");
  LibraryFixture w;
  auto db = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
  auto change = perf::take(db.prepare(
      "UPDATE assets SET title=?,content_bytes=?,in_trash=?,created_at=?,modified_at=?,file_count=2 WHERE asset_id=?"));
  for (std::size_t i = 0; i < w.ids.size(); ++i) {
    perf::take(change.reset());
    if (i < 4) {
      perf::take(change.bind_null(1));
      perf::take(change.bind_null(2));
    } else {
      perf::take(change.bind(1, i < 6 ? "TIE" : "tie"));
      perf::take(change.bind(2, "18446744073709551615"));
    }
    perf::take(change.bind(3, static_cast<std::int64_t>(i % 2)));
    const auto date = i % 3 ? "2026-12-15T00:00:00Z" : "2026-12-14T00:00:00Z";
    perf::take(change.bind(4, date));
    perf::take(change.bind(5, date));
    perf::take(change.bind(6, w.ids[i]));
    perf::take(change.step());
  }
  auto service = perf::take(query::Service::open(w.root));
  auto q = perf::take(query::parse("blue OR tag:red OR tag:green"));
  for (auto trash : {"exclude", "only", "include"}) {
    q["trash"] = trash;
    for (auto key : {"title", "size", "added", "modified", "files", "relevance"}) {
      for (auto dir : {"asc", "desc"}) {
        SCOPED_TRACE(std::string(trash) + " " + key + " " + dir);
        q["sort"] = {{"key", key}, {"dir", dir}};
        auto expected = perf::take(service.page(q, 100)).at("rows");
        ASSERT_EQ(expected.size(), std::string_view(trash) == "include" ? 8u : 4u);
        for (int limit : {1, 3}) {
          std::string cursor;
          std::size_t position = 0;
          do {
            auto page = perf::take(service.page(q, limit, cursor));
            ASSERT_FALSE(page.at("rows").empty());
            for (const auto& row : page.at("rows")) {
              ASSERT_LT(position, expected.size());
              EXPECT_EQ(row.dump(), expected[position++].dump());
            }
            ASSERT_EQ(page.at("next_cursor").is_null(), position == expected.size());
            if (position == expected.size()) break;
            cursor = page.at("next_cursor").get<std::string>();
          } while (position < expected.size());
        }
      }
    }
  }
}
}  // namespace
