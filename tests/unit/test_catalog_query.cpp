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

TEST(CatalogQuery, OperatorWords) {
  RecordProperty("req", "K-62");
  const std::pair<const char*, const char*> same[]{
      {"zebra AND leg", "zebra leg"},
      {"zebra NOT leg", "zebra -leg"},
      {"zebra AND NOT leg", "zebra -leg"},
      {"NOT zebra", "-zebra"},
      {"NOT NOT zebra", "zebra"},
      {"NOT -zebra", "zebra"},
      {"NOT(tag:a OR tag:b) AND c", "-(tag:a OR tag:b) c"},
      {"a AND b OR c AND d", "(a b) OR (c d)"},
      {"a OR NOT b", "a OR -b"},
      {"NOT a b", "(-a) b"},
      {"(a)AND(b)", "a b"},
      {"in:trash AND zebra", "in:trash zebra"},
      {"zebra\tAND\nleg", "zebra leg"}};
  for (const auto& [words, signs] : same) {
    const auto q = perf::take(query::parse(words));
    EXPECT_EQ(q, perf::take(query::parse(signs))) << words;
    const auto text = perf::take(query::print(q)).at("text").get<std::string>();
    EXPECT_EQ(perf::take(query::parse(text)), q) << text;
  }
  for (const auto* word : {"and", "not", "And", "Not", "ANDY", "NOTE", "BAND"})
    EXPECT_EQ(perf::take(query::parse(word)).at("where"), (Json{{"word", word}})) << word;
  for (const auto* word : {"AND", "NOT"}) {
    const auto quoted = '"' + std::string(word) + '"';
    EXPECT_EQ(perf::take(query::parse(quoted)).at("where"), (Json{{"phrase", word}}));
    EXPECT_EQ(perf::take(query::parse(std::string("tag:") + word)).at("where").at("value"), word);
    // Saved searches keep the structure. A literal word has no plain spelling now.
    const Json saved{{"v", 1}, {"where", {{"word", word}}}};
    const auto printed = perf::take(query::print(saved));
    EXPECT_EQ(printed.at("query").at("where"), saved.at("where"));
    EXPECT_FALSE(printed.at("expressible"));
  }
  const std::pair<const char*, const char*> broken[]{{"AND", "0"},       {"NOT", "3"},     {"AND a", "0"},
                                                     {"a AND", "5"},     {"a NOT", "5"},   {"a AND AND b", "6"},
                                                     {"a AND OR b", "6"}, {"a OR AND b", "5"}, {"(a AND)", "6"},
                                                     {"NOT in:trash", "4"}};
  for (const auto& [text, position] : broken) {
    const auto q = query::parse(text);
    ASSERT_FALSE(q) << text;
    EXPECT_EQ(q.error().message_id, "am.query.parse_error") << text;
    EXPECT_EQ(q.error().ctx.detail, position) << text;
  }
}

TEST(CatalogQuery, ReviewVersionAndLiteralWord) {
  RecordProperty("req", "ADR-0053");
  for (const auto text : {"review:pending", "-review:pending", "health:warn OR tag:a -review:pending"}) {
    auto q = perf::take(query::parse(text));
    EXPECT_EQ(q.at("v"), 2);
    EXPECT_EQ(perf::take(query::print(q)).at("text"), text);
    q["v"] = 1;
    EXPECT_FALSE(query::normalize(q));
  }
  auto q = perf::take(query::parse("health:ok"));
  EXPECT_EQ(q.at("v"), 1);
  auto upgraded = q;
  upgraded["v"] = 2;
  EXPECT_EQ(perf::take(query::normalize(upgraded)).dump(), q.dump());
  upgraded["v"] = 3;
  EXPECT_EQ(perf::take(query::normalize(upgraded)).dump(), q.dump());
  upgraded["v"] = 4;
  EXPECT_FALSE(query::normalize(upgraded));
  EXPECT_EQ(query::parse("review:foo").error().message_id, "am.query.invalid_value");
  Json literal{{"v", 1}, {"where", {{"word", "review:pending"}}}};
  auto printed = perf::take(query::print(literal));
  EXPECT_EQ(printed.at("query").at("where"), literal.at("where"));
  EXPECT_FALSE(printed.at("expressible"));
  EXPECT_TRUE(printed.at("text").is_null());
}

TEST(CatalogQuery, AttentionRequiresV3AndPreservesLiteralWords) {
  RecordProperty("req", "ADR-0066");
  for (const auto text : {"attention:marked", "-attention:marked", "attention:marked OR review:pending"}) {
    auto q = perf::take(query::parse(text));
    EXPECT_EQ(q.at("v"), 3);
    EXPECT_EQ(perf::take(query::print(q)).at("text"), text);
    q["v"] = 2;
    EXPECT_FALSE(query::normalize(q));
  }
  EXPECT_FALSE(query::parse("attention:pending"));
  Json literal{{"v", 1}, {"where", {{"word", "attention:marked"}}}};
  EXPECT_FALSE(perf::take(query::print(literal)).at("expressible"));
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
TEST(CatalogQuery, EditorValues) {
  RecordProperty("req", "ADR-0052|K-64");
  LibraryFixture w;
  {
    auto db = perf::take(am::db::Connection::open(w.root / ".am/userdata.sqlite"));
    perf::take(db.exec("INSERT INTO tag_dict(tag,display,created_at) VALUES ('red','RED','t'),('redder','Redder','t');"
                       "INSERT INTO tag_aliases(alias,tag) VALUES ('scarlet','red');"
                       "INSERT INTO tag_dict(tag,display,created_at) VALUES ('crimson','Crimson','t');"
                       "INSERT INTO tag_relations(tag_a,tag_b,kind,status,created_at) "
                       "VALUES ('red','crimson','synonym','accepted','t'),('redder','crimson','synonym','proposed','t');"
                       "INSERT INTO category_tree(path,display,sort_order) VALUES ('[\"Blue\",\"nested\"]','nested',0)"));
  }
  {
    auto db = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
    perf::take(db.exec("INSERT INTO asset_tags SELECT asset_id,'Red','red' FROM asset_tags WHERE tag='red' LIMIT 1"));
  }
  auto reader = perf::take(query::Service::open(w.root));
  const std::set<std::string> expected{"red", "scarlet", "crimson"};
  for (const auto& word : {"scarLET", "Crimson", "RED"}) {
    EXPECT_EQ(perf::take(reader.tag_keys({std::string(" ") + word + " "})), expected);
    auto filter = perf::take(query::parse(std::string("tag:") + word));
    EXPECT_EQ(perf::take(reader.count(filter)).at("count"), 4);
  }
  auto values = perf::take(reader.editor_values());
  auto hits = perf::take(values.filter(false, " scarLET ", 1));
  ASSERT_EQ(hits.size(), 1u);
  const auto& red = values.tags[hits.front().index];
  EXPECT_TRUE(hits.front().exact && red.dictionary);
  EXPECT_EQ(red.display, "RED");
  EXPECT_EQ(red.count, 4);
  hits = perf::take(values.filter(false, "red", 5));
  ASSERT_EQ(hits.size(), 3u);
  EXPECT_TRUE(hits[0].exact);
  EXPECT_FALSE(hits[1].exact);
  EXPECT_EQ(values.tags[hits[1].index].display, "Crimson");
  auto synonyms = perf::take(values.filter(false, "crimson", 5));
  ASSERT_EQ(synonyms.size(), 2u);
  EXPECT_EQ(values.tags[synonyms[0].index].display, "Crimson");
  EXPECT_TRUE(synonyms[0].exact);
  EXPECT_EQ(values.tags[synonyms[1].index].display, "RED");
  EXPECT_FALSE(synonyms[1].exact);
  auto first = perf::take(values.filter(false, "CRIMSON", 1));
  ASSERT_EQ(first.size(), 1u);
  EXPECT_EQ(first[0].index, synonyms[0].index);
  EXPECT_FALSE(hits[2].exact);
  EXPECT_EQ(values.tags[hits[1].index].count, 0);
  EXPECT_EQ(values.tags[hits[2].index].display, "Redder");
  const auto& green = values.tags.at(perf::take(values.filter(false, "ree", 1)).at(0).index);
  EXPECT_FALSE(green.dictionary);
  EXPECT_EQ(green.count, 4);
  const auto& blue = values.categories.at(perf::take(values.filter(true, "lue/ne", 1)).at(0).index);
  EXPECT_TRUE(blue.dictionary);
  EXPECT_EQ(blue.count, 4);
}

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
TEST(CatalogQuery, OrderedFormatRequiresCompletePrefixAndLookahead) {
  RecordProperty("req", "K-62|ADR-0044");
  LibraryFixture w;
  auto db = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
  perf::take(db.exec("DELETE FROM asset_formats;"
                     "INSERT INTO asset_formats SELECT asset_id,'PNG' FROM assets;"
                     "INSERT INTO asset_formats SELECT asset_id,'png' FROM assets;"
                     "INSERT INTO asset_formats SELECT asset_id,'rare' FROM assets LIMIT 1"));
  auto reader = perf::take(query::Service::open(w.root));
  for (const auto* dir : {"asc", "desc"}) {
    for (const auto* text : {"format:png", "health:ok format:PnG", "format:png tag:absent",
                             "format:rare", "-format:png", "format:png health:missing"}) {
      SCOPED_TRACE(text);
      auto q = perf::take(query::parse(text));
      q["sort"] = {{"key", "added"}, {"dir", dir}};
      std::vector<std::string> direct;
      query::Execution reference;
      reference.on_page_plan = [&](const auto& plan) { direct = plan; };
      const auto expected = perf::take(reader.page(q, 100, {}, reference)).at("rows");
      std::string cursor;
      Json actual = Json::array();
      do {
        bool walk = false;
        query::Execution exec;
        exec.on_page_plan = [&](const auto& plan) {
          for (const auto& step : plan)
            if (step.find("assets_created") != std::string::npos) walk = true;
          if (walk)
            for (const auto& step : plan) EXPECT_EQ(step.find("TEMP B-TREE"), std::string::npos) << step;
        };
        auto page = perf::take(reader.page(q, 2, cursor, exec));
        if (cursor.empty() && expected.size() == w.ids.size()) EXPECT_TRUE(walk);
        else if (cursor.empty()) {
          // Negation can use an ordered index even in the original plan.
          query::Execution compare;
          compare.on_page_plan = [&](const auto& plan) { EXPECT_EQ(plan, direct); };
          EXPECT_TRUE(reader.page(q, 2, {}, compare));
        } else EXPECT_FALSE(walk);
        for (auto& row : page.at("rows")) actual.push_back(row);
        cursor = page.at("next_cursor").is_null() ? "" : page.at("next_cursor").get<std::string>();
      } while (!cursor.empty());
      EXPECT_EQ(actual, expected);
    }
  }
}
TEST(CatalogQuery, BroadAndSelectiveFtsPlansReturnIdenticalPages) {
  RecordProperty("req", "K-62|ADR-0044");
  LibraryFixture w;
  auto service = perf::take(query::Service::open(w.root));
  for (auto text : {"blue", "name:file_0"}) {
    SCOPED_TRACE(text);
    auto q = perf::take(query::parse(text));
    const auto expected = perf::take(service.page(q, 100)).at("rows");
    ASSERT_GT(expected.size(), 1u);
    std::string cursor;
    for (std::size_t i = 0; i < expected.size(); ++i) {
      auto page = perf::take(service.page(q, 1, cursor));
      ASSERT_EQ(page.at("rows").size(), 1u);
      EXPECT_EQ(page.at("rows")[0], expected[i]);
      ASSERT_EQ(page.at("next_cursor").is_null(), i + 1 == expected.size());
      if (i + 1 < expected.size()) cursor = page.at("next_cursor").get<std::string>();
    }
  }
}
TEST(CatalogQuery, UnfilteredPagesSeekEveryKeyInV3Order) {
  RecordProperty("req", "K-15|K-62|ADR-0044");
  LibraryFixture w;
  auto db = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
  // Include invalid manifest timestamps. The old expression also defined their order.
  const char* dates[] = {"", "short", "2026-02-30T00:00:00Z", "2026-01-01T00:00:00+05:00",
                         "2026-01-01T00:00:00.000Z", "2026-01-01T00:00:00.1000000000000001Z",
                         "2026-01-01T00:00:00Z", "2026-01-01T00:00:00.1000Z"};
  auto change = perf::take(db.prepare(
      "UPDATE assets SET title=?,content_bytes=?,in_trash=?,created_at=?,modified_at=?,file_count=? WHERE asset_id=?"));
  for (std::size_t i = 0; i < w.ids.size(); ++i) {
    perf::take(change.reset());
    if (i < 4) {
      perf::take(change.bind_null(1));
      perf::take(change.bind_null(2));
    } else {
      perf::take(change.bind(1, i < 6 ? "Tie" : "TIE"));
      perf::take(change.bind(2, i < 6 ? "9" : "18446744073709551615"));
    }
    perf::take(change.bind(3, static_cast<std::int64_t>(i % 2)));
    perf::take(change.bind(4, dates[i]));
    perf::take(change.bind(5, dates[w.ids.size() - 1 - i]));
    perf::take(change.bind(6, static_cast<std::int64_t>(i % 3)));
    perf::take(change.bind(7, w.ids[i]));
    perf::take(change.step());
  }
  auto service = perf::take(query::Service::open(w.root));
  auto q = perf::take(query::parse(""));
  for (std::string trash : {"exclude", "only", "include"}) {
    q["trash"] = trash;
    for (std::string key : {"title", "added", "modified", "size", "files"}) {
      for (std::string dir : {"asc", "desc"}) {
        SCOPED_TRACE(trash + " " + key + " " + dir);
        q["sort"] = {{"key", key}, {"dir", dir}};
        const auto suffix = " " + dir + ",";
        std::string order;
        if (key == "title") order = "title IS NULL,title COLLATE NOCASE" + suffix;
        if (key == "size") order = "content_bytes IS NULL,length(content_bytes)" + suffix + "content_bytes" + suffix;
        if (key == "files") order = "file_count" + suffix;
        if (key == "added" || key == "modified") {
          std::string col = key == "added" ? "created_at" : "modified_at";
          order = "substr(" + col + ",1,19)||rtrim(rtrim(substr(" + col + ",20,length(" + col + ")-20),'0'),'.')" + suffix;
        }
        std::string filter = trash == "only" ? "in_trash=1" : trash == "exclude" ? "in_trash=0" : "1";
        auto oracle = perf::take(db.prepare("SELECT asset_id FROM assets NOT INDEXED WHERE " + filter +
                                            " ORDER BY " + order + "asset_id " + dir));
        std::vector<std::string> expected;
        while (perf::take(oracle.step()) == am::db::Step::row) expected.push_back(perf::take(oracle.text(0)));
        ASSERT_EQ(expected.size(), trash == "include" ? 8u : 4u);
        std::string cursor;
        for (std::size_t i = 0; i < expected.size(); ++i) {
          SCOPED_TRACE(i);
          query::Execution exec;
          int ranges = 0;
          exec.on_page_plan = [&](const std::vector<std::string>& plan) {
            // Only the second range can start at the beginning of the NULL group.
            const bool continuation = ranges++ == 0 && !cursor.empty();
            bool ordered = false;
            for (const auto& step : plan) {
              EXPECT_FALSE(step.find("TEMP B-TREE") != step.npos && step.find("ORDER BY") != step.npos) << step;
              if (step.find("USING INDEX") == step.npos && step.find("USING COVERING INDEX") == step.npos) continue;
              if (!step.starts_with("SCAN a ") && !step.starts_with("SEARCH a ")) continue;
              ordered = true;
              if (continuation) {
                EXPECT_TRUE(step.starts_with("SEARCH ")) << step;
                const std::string op = dir == "asc" ? ">" : "<";
                EXPECT_TRUE(step.find(op + "?") != step.npos || step.find(op + "(?") != step.npos) << step;
              }
            }
            EXPECT_TRUE(ordered) << ::testing::PrintToString(plan);
          };
          auto page = perf::take(service.page(q, 1, cursor, exec));
          EXPECT_GT(ranges, 0);
          ASSERT_EQ(page.at("rows").size(), 1u);
          EXPECT_EQ(page["rows"][0]["asset_id"], expected[i]);
          ASSERT_EQ(page.at("next_cursor").is_null(), i + 1 == expected.size());
          if (i + 1 < expected.size()) cursor = page.at("next_cursor").get<std::string>();
        }
      }
    }
  }
}

TEST(CatalogQuery, WriterRebuildsV3AndInvalidatesOldCursor) {
  RecordProperty("req", "K-112|K-62");
  LibraryFixture w;
  auto zip_hashes = [&] {
    std::vector<std::string> result;
    for (const auto& id : w.ids) {
      auto zip = w.root / "assets" / id.substr(34) / (id + ".zip");
      std::ifstream stream(am::paths::native(zip), std::ios::binary);
      EXPECT_TRUE(stream);
      result.push_back(perf::sha(std::string(std::istreambuf_iterator<char>(stream), {})));
    }
    return result;
  };
  const auto before = zip_hashes();
  const auto q = perf::take(query::parse(""));
  std::string cursor, instance;
  {
    auto service = perf::take(query::Service::open(w.root));
    cursor = perf::take(service.page(q, 1)).at("next_cursor").get<std::string>();
  }
  {
    auto db = perf::take(am::db::Connection::open(w.root / ".am/index.sqlite"));
    // Restore the v3 schema without changing the cursor identity. compare_find.py
    // additionally uses the old executable to produce both the database and cursor.
    perf::take(db.exec("DROP TABLE asset_formats; DROP INDEX sources_asset_name;"
                       "DROP INDEX assets_trash; DROP INDEX assets_files;"
                       "DROP INDEX assets_modified; DROP INDEX assets_created; DROP INDEX assets_size;"
                       "DROP INDEX assets_title; ALTER TABLE assets DROP COLUMN size_len;"
                       "ALTER TABLE assets DROP COLUMN stream_damage;"
                       "CREATE INDEX assets_title ON assets(title COLLATE NOCASE);"
                       "CREATE INDEX assets_created ON assets(created_at); PRAGMA user_version=3"));
    auto meta = perf::take(db.prepare("SELECT value FROM meta WHERE key='index_instance'"));
    ASSERT_EQ(perf::take(meta.step()), am::db::Step::row);
    instance = perf::take(meta.text(0));
  }
  const auto index = am::library::DatabaseKind::index;
  {
    auto ro = perf::take(am::library::Library::open(w.root, perf::options(true, am::library::Mode::read_only)));
    EXPECT_EQ(ro.database_info(index).state, am::library::DatabaseState::incompatible);
  }
  {
    auto catalog = perf::take(am::catalog::Catalog::open(w.root, perf::options(true)));
    EXPECT_EQ(catalog.library().database_info(index).user_version, 5);
    am::db::IndexStore store(catalog.library().database(index));
    const auto current = perf::take(store.get_meta("index_instance"));
    ASSERT_TRUE(current);
    EXPECT_NE(*current, instance);
    EXPECT_FALSE(perf::take(store.rebuild_required()));
    const auto rows = perf::take(store.list());
    ASSERT_EQ(rows.size(), w.ids.size());
    for (const auto& row : rows) EXPECT_EQ(row.revision, 1);
  }
  EXPECT_EQ(zip_hashes(), before);
  auto service = perf::take(query::Service::open(w.root));
  auto stale = service.page(q, 1, cursor);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.query.cursor_stale");
}

void check_formats(am::db::Connection& db) {
  auto diff = perf::take(db.prepare(
      "WITH expected AS (SELECT a.asset_id,j.value FROM assets a,json_each(a.formats) j),"
      "missing AS (SELECT * FROM expected EXCEPT SELECT asset_id,type_id FROM asset_formats),"
      "extra AS (SELECT asset_id,type_id FROM asset_formats EXCEPT SELECT * FROM expected) "
      "SELECT * FROM missing UNION ALL SELECT * FROM extra"));
  EXPECT_EQ(perf::take(diff.step()), am::db::Step::done);
}

TEST(CatalogQuery, FormatProjectionTracksRandomEditsAndRollback) {
  RecordProperty("req", "K-62|K-112");
  LibraryFixture w;
  auto catalog = perf::take(am::catalog::Catalog::open(w.root, perf::options(true)));
  auto raw = catalog.library().database(am::library::DatabaseKind::index);
  auto db = am::db::Connection::borrow(raw);
  am::db::IndexStore store(raw);
  auto check = [&] {
    EXPECT_FALSE(perf::take(store.rebuild_required()));
    check_formats(db);
  };
  check();
  std::mt19937 random(86);
  perf::Parameters params;
  params.query_profile = true;
  unsigned next = 8;
  std::vector<std::string> ops{"create", "change", "restore", "purge", "mark", "refresh", "sync", "full", "rebuild"};
  for (int round = 0; round < 3; ++round) {
    std::shuffle(ops.begin(), ops.end(), random);
    for (const auto& op : ops) {
      SCOPED_TRACE(op);
      const auto rows = perf::take(store.list());
      ASSERT_FALSE(rows.empty());
      const auto& row = rows[random() % rows.size()];
      am::repository::AssetRef ref{w.library_id, row.asset_id};
      if (op == "create") {
        perf::create(catalog, perf::asset(params, next++), w.root / "scratch");
      } else if (op == "change") {
        am::repository::ChangeRequest change;
        change.ref = ref;
        change.expected_rev = static_cast<std::uint64_t>(row.revision);
        change.ops.push_back(am::repository::SetMetadata{"asset", "title", "Title " + std::to_string(round)});
        perf::take(catalog.change(change));
      } else if (op == "restore" || op == "purge") {
        perf::take(catalog.trash(ref));
        check();
        if (op == "restore") perf::take(catalog.restore(ref));
        else perf::take(catalog.purge(ref));
      } else if (op == "mark") {
        perf::take(store.mark({row.asset_id, "warn", "am.catalog.newer_minor", std::nullopt}));
      } else if (op == "refresh") {
        perf::take(catalog.indexer().refresh(row.asset_id));
      } else if (op == "sync" || op == "full") {
        perf::take(store.remove(row.asset_id));
        check();
        perf::take(catalog.sync({op == "full"}));
        EXPECT_EQ(perf::take(store.list()).size(), rows.size());
      } else {
        perf::take(catalog.indexer().rebuild());
      }
      check();
    }
  }
  const auto rows = perf::take(store.list());
  {
    auto tx = perf::take(store.begin_rebuild());
    check_formats(db);
    EXPECT_EQ(perf::take(store.count()), 0);
  }
  check();
  EXPECT_EQ(perf::take(store.list()), rows);
}

TEST(CatalogQuery, FormatsAreBinaryPairsAndNamesUseOnlyFirstVolumes) {
  RecordProperty("req", "K-62");
  LibraryFixture w;
  auto catalog = perf::take(am::catalog::Catalog::open(w.root, perf::options(true)));
  auto raw = catalog.library().database(am::library::DatabaseKind::index);
  auto db = am::db::Connection::borrow(raw);
  am::db::IndexStore store(raw);
  am::db::IndexRecord record;
  record.summary.asset_id = w.ids[0];
  record.summary.health = "ok";
  record.rel_path = "test.zip";
  record.zip_size = "1";
  record.formats = R"(["stl","STL","stl"])";
  for (int i : {4, 3, 1, 2, 0}) {
    const auto id = std::to_string(i);
    record.objects.push_back({id, id, "archive", "name" + id, 0, {}, {}});
  }
  record.objects.push_back({"0", "0", "archive", "ignored", 1, {}, {}});
  auto tx = perf::take(store.begin_rebuild());
  perf::take(tx.insert(record));
  perf::take(tx.commit(perf::now()));
  check_formats(db);
  auto service = perf::take(query::Service::open(w.root));
  const auto q = perf::take(query::parse("format:StL"));
  const auto rows = perf::take(service.page(q)).at("rows");
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(rows[0]["formats"], Json::parse(record.formats));
  EXPECT_EQ(rows[0]["source_count"], 5);
  EXPECT_EQ(rows[0]["sources"], Json::array({"name0", "name1", "name2"}));
  const auto values = perf::take(service.facets(q, {"format"})).at("facets").at("format");
  EXPECT_EQ(values, Json::parse(R"([{"count":1,"value":"STL"},{"count":1,"value":"stl"}])"));
  for (int n : {0, 1, 2, 3, 4}) {
    record.objects.clear();
    for (int i = n; i > 0; --i) {
      auto id = std::to_string(i);
      record.objects.push_back({id, id, "archive", "part" + id, 0, {}, {}});
    }
    perf::take(store.replace(record));
    const auto row = perf::take(service.page(q)).at("rows").at(0);
    EXPECT_EQ(row.at("source_count"), n);
    auto names = Json::array();
    for (int i = 1; i <= n && i <= 3; ++i) names.push_back("part" + std::to_string(i));
    EXPECT_EQ(row.at("sources"), names);
    EXPECT_TRUE(row.at("title").is_null());
  }
  record.formats = R"(["obj"])";
  perf::take(store.replace(record));
  check_formats(db);
  EXPECT_EQ(perf::take(service.count(q)).at("count"), 0);
  record.formats = "bad JSON";
  EXPECT_FALSE(store.replace(record));
  check_formats(db);
  EXPECT_EQ(perf::take(service.count(perf::take(query::parse("format:obj")))).at("count"), 1);
}
}  // namespace
