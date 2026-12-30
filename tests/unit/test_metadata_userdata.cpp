#include <gtest/gtest.h>

#include <algorithm>
#include <barrier>
#include <thread>

#include "am/services/catalog/query.hpp"
#include "am/services/metadata/attention.hpp"
#include "am/storage/library/backup.hpp"
#include "fault_world.hpp"

namespace {
namespace meta = am::metadata;
namespace query = am::catalog::query;
using fault_test::take;
using fault_test::World;
using fault_test::writable;
using Json = meta::Json;
namespace fs = std::filesystem;

struct Commands {
  meta::Service service;
  am::Result<Json> run(std::string group, std::string action, std::string id = {}, Json args = Json::object()) {
    meta::Request r;
    r.group = std::move(group);
    r.action = std::move(action);
    r.id = std::move(id);
    r.args = std::move(args);
    return service.execute(r);
  }
  std::string add(std::string name, Json parent = nullptr) {
    return take(run("collection", "add", {}, {{"name", name}, {"parent", parent}}))
        .at("object")
        .at("id")
        .get<std::string>();
  }
};
TEST(MetadataUserdata, AttentionRollsBackBeforeCommitAndUsesSingleLineUtf16Limit) {
  RecordProperty("req", "ADR-0066");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  const auto id = w.asset.ref.asset_id;
  meta::AttentionRequest request{"set", {id}, "Initial"};
  EXPECT_EQ(take(meta::attention(cat, request)).at("changed"), 1);
  auto list = [&] { return take(meta::attention(cat, {"list", {}, {}})).at("items"); };
  auto original = list();
  std::stop_source stop;
  request.stop = stop.get_token();
  request.on_progress = [&] { stop.request_stop(); };
  request.note = "Do not keep";
  auto cancelled = meta::attention(cat, request);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  EXPECT_EQ(list(), original);
  for (auto bad : {"x\ry", "x\ny", "x\u0085y", "x\u2028y", "x\u2029y"})
    EXPECT_FALSE(meta::attention(cat, {"set", {id}, bad}));
  const auto limit = std::string(32765, 'x') + "\U0001F6A9";
  EXPECT_FALSE(meta::attention(cat, {"set", {id}, limit + "!"}));
  EXPECT_EQ(list(), original);
  EXPECT_EQ(take(meta::attention(cat, {"set", {id}, limit})).at("changed"), 1);
  EXPECT_EQ(list().at(0).at("note"), limit);
}

TEST(MetadataUserdata, CollectionTreeMembershipOrderAndFavorites) {
  RecordProperty("req", "K-66|K-15");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands s{meta::Service(cat)};
  auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
  take(db.exec("DELETE FROM collections"));
  const auto a = s.add("A"), b = s.add("B"), child = s.add("Child", a);
  auto cycle = s.run("collection", "move", a, {{"parent", child}});
  ASSERT_FALSE(cycle);
  EXPECT_EQ(cycle.error().message_id, "am.metadata.collection_cycle");
  take(s.run("collection", "order", b, {{"position", 0}}));
  take(s.run("collection", "rename", b, {{"name", "B2"}}));
  auto tree = take(s.run("collection", "list")).at("items");
  ASSERT_EQ(tree.size(), 3u);
  EXPECT_EQ(tree[0]["name"], "B2");
  EXPECT_EQ(tree[0]["position"], 0);
  take(s.run("collection", "move", child, {{"parent", b}}));
  const std::string first = w.asset.ref.asset_id, second = am::Uuid::v4().to_string();
  auto input = Json{{"assets", Json::array({first, second})}};
  auto changed = take(s.run("collection", "add-assets", child, input));
  auto op = am::Uuid::parse(changed.at("op_id").get<std::string>());
  ASSERT_TRUE(op);
  EXPECT_EQ(op->version(), 7);
  auto no_op = take(s.run("collection", "add-assets", child, input));
  EXPECT_EQ(no_op["no_op"], true);
  EXPECT_FALSE(no_op.contains("op_id"));
  auto log = take(cat.operation_log().query({}));
  EXPECT_EQ(std::count_if(log.begin(), log.end(),
                          [&](const auto& e) {
                            return e.code == "metadata.collection.add-assets" && e.detail_json &&
                                   Json::parse(*e.detail_json).at("op_id") == changed.at("op_id");
                          }),
            1);
  take(s.run("collection", "order-assets", child, {{"assets", {second, first}}}));
  auto members = take(s.run("collection", "list", child)).at("items");
  EXPECT_EQ(members[0]["asset_id"], second);
  EXPECT_EQ(members[1]["position"], 1);
  take(s.run("collection", "remove-assets", child, {{"assets", {second}}}));
  EXPECT_EQ(take(s.run("collection", "list", child))["items"][0]["position"], 0);
  take(s.run("collection", "add-assets", "favorites", input));
  EXPECT_EQ(take(s.run("collection", "list", "favorites"))["items"].size(), 2u);
  for (auto action : {"move", "remove", "rename"}) {
    auto bad = s.run("collection", action, "favorites");
    ASSERT_FALSE(bad);
    EXPECT_EQ(bad.error().message_id, "am.metadata.favorites_protected");
  }
  take(s.run("collection", "clear", "favorites"));
  EXPECT_TRUE(take(s.run("collection", "list", "favorites"))["items"].empty());
  take(s.run("collection", "remove", b));
  EXPECT_EQ(take(s.run("collection", "list"))["items"].size(), 2u);
  EXPECT_TRUE(fs::exists(w.zip()));
}
TEST(MetadataUserdata, SynonymsExpandOnlyAcceptedEdgesInTagFilters) {
  RecordProperty("req", "K-66|K-15");
  World w;
  {
    auto cat = take(am::catalog::Catalog::open(w.root, writable()));
    for (auto tag : {"blue", "azure"}) {
      auto r = fault_test::request(w.source);
      r.metadata.value()["tags"] = Json::array({tag});
      take(cat.create(r));
    }
    Commands s{meta::Service(cat)};
    take(s.run("tag", "dict-set", "blue", {{"display", "Blue"}, {"color", "#0000ff"}}));
    take(s.run("tag", "dict-set", "cyan"));
    take(s.run("tag", "dict-set", "sky"));
    take(s.run("tag", "alias-add", "blue", {{"alias", "azure"}}));
    EXPECT_EQ(take(s.run("tag", "alias-add", "blue", {{"alias", "azure"}}))["no_op"], true);
    EXPECT_EQ(s.run("tag", "dict-set", "azure").error().message_id, "am.metadata.alias_conflict");
    EXPECT_EQ(s.run("tag", "alias-add", "blue", {{"alias", "cyan"}}).error().message_id, "am.metadata.alias_conflict");
    auto d = take(s.run("tag", "dict-list"))["items"];
    EXPECT_EQ(d[0]["aliases"], Json::array({"azure"}));
    auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
    take(
        db.exec("INSERT INTO tag_relations(tag_a,tag_b,kind,status,created_at) "
                "VALUES('cyan','blue','synonym','accepted','2020'),('blue','sky','synonym','proposed','2020')"));
  }
  auto reader = take(query::Service::open(w.root));
  auto count = [&](const std::string& text) {
    return take(reader.count(take(query::parse(text)))).at("count").get<int>();
  };
  for (auto tag : {"blue", "azure", "cyan"}) EXPECT_EQ(count(std::string("tag:") + tag), 2);
  EXPECT_EQ(count("tag:sky"), 0);
  EXPECT_EQ(count("azure"), 1);
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands s{meta::Service(cat)};
  take(s.run("tag", "alias-remove", "blue", {{"alias", "azure"}}));
  EXPECT_EQ(count("tag:azure"), 1);
}
TEST(MetadataUserdata, FieldDefinitionAndSavedQueryValidationAndRevision) {
  RecordProperty("req", "K-66|K-15");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands s{meta::Service(cat)};
  Json definition = {{"name", "Length"}, {"type", "decimal"}, {"scopes", Json::array({"asset"})}};
  std::string id = take(s.run("field", "define", {}, {{"value", definition}}))["object"]["id"];
  ASSERT_TRUE(id.starts_with("user:"));
  EXPECT_EQ(am::Uuid::parse(id.substr(5))->version(), 4);
  EXPECT_TRUE(take(s.run("field", "update", id, {{"value", definition}})).at("no_op").get<bool>());
  definition["constraints"] = {{"unexpected", 1}};
  EXPECT_EQ(s.run("field", "update", id, {{"value", definition}}).error().message_id, "am.metadata.invalid_definition");
  definition.erase("constraints");
  definition["name"] = "Height";
  take(s.run("field", "update", id, {{"value", definition}}));
  EXPECT_EQ(take(s.run("field", "list"))["items"][0]["schema_revision"], 2);
  Json q = take(query::parse("tag:blue"));
  std::string sid = take(s.run("saved-search", "add", {}, {{"name", "Blue"}, {"value", q}}))["object"]["id"];
  EXPECT_EQ(take(s.run("saved-search", "set", sid, {{"value", q}}))["no_op"], true);
  EXPECT_FALSE(s.run("saved-search", "set", sid, {{"value", Json{{"v", 99}}}}));
  q = take(query::parse("tag:red"));
  take(s.run("saved-search", "set", sid, {{"value", q}}));
  take(s.run("saved-search", "rename", sid, {{"name", "Red"}}));
  auto saved = take(s.run("saved-search", "list"))["items"][0];
  EXPECT_EQ(saved["name"], "Red");
  EXPECT_EQ(nlohmann::json(saved["query"]), nlohmann::json(q));
  take(s.run("saved-search", "remove", sid));
  EXPECT_TRUE(take(s.run("saved-search", "list"))["items"].empty());
}
TEST(MetadataUserdata, LegacyCategoryPathsPreserveLiteralSlashesAndReportWarning) {
  RecordProperty("req", "K-66|K-15");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands s{meta::Service(cat)};
  auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
  take(db.exec("INSERT INTO category_tree VALUES('A/B','Old',4)"));
  auto d = take(s.run("category", "tree-list"));
  EXPECT_EQ(d["warnings"][0]["message_id"], "metadata.legacy_category_path");
  EXPECT_EQ(d["items"][0]["path"], Json::array({"A", "B"}));
  take(s.run("category", "tree-set", {}, {{"path", {"A/B"}}, {"display", "Literal"}, {"position", 1}}));
  take(s.run("category", "tree-set", {}, {{"path", {"A", "B"}}, {"position", 0}}));
  d = take(s.run("category", "tree-list"));
  EXPECT_TRUE(d["warnings"].empty());
  ASSERT_EQ(d["items"].size(), 2u);
  EXPECT_EQ(d["items"][0]["display"], "Old");
  EXPECT_EQ(d["items"][1]["path"], Json::array({"A/B"}));
}

TEST(MetadataUserdata, GenericEditorPreservesOpaquePluginDefinitionsByteForByte) {
  RecordProperty("req", "K-15|K-66|ADR-0038");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands commands{meta::Service(cat)};
  const std::string id = "user:" + am::Uuid::v4().to_string();
  const std::string type = "plugin:org.example.color:data";
  const std::string raw = "{\"id\":\"" + id + "\",\"type\":\"" + type +
                          "\",\"name\":\"Opaque\",\"schema_revision\":7,\"scopes\":[\"asset\"],"
                          "\"default\":1e400,\"constraints\":{\"wide\":123456789012345678901234567890}}";
  auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
  auto seed = take(db.prepare(
      "INSERT INTO field_defs(field_id,schema_revision,name,type,scopes,definition_json,created_at,updated_at)"
      " VALUES(?1,7,'Opaque',?2,'[\"asset\"]',?3,'2020','2020')"));
  take(seed.bind(1, id));
  take(seed.bind(2, type));
  take(seed.bind(3, raw));
  take(seed.step());
  auto listed = take(commands.run("field", "list")).at("items").at(0);
  EXPECT_EQ(listed.at("type"), type);
  EXPECT_FALSE(listed.contains("constraints"));
  EXPECT_FALSE(listed.contains("default"));
  auto opaque = Json{{"type", type}, {"name", "Example"}, {"scopes", Json::array({"asset"})}};
  EXPECT_EQ(commands.run("field", "define", {}, {{"value", opaque}}).error().message_id,
            "am.metadata.unsupported_type");
  opaque["type"] = "boolean";
  EXPECT_EQ(commands.run("field", "update", id, {{"value", opaque}}).error().message_id,
            "am.metadata.unsupported_type");
  EXPECT_EQ(commands.run("field", "set", w.asset.ref.asset_id, {{"field", id}, {"value", true}}).error().message_id,
            "am.metadata.unsupported_type");
  EXPECT_EQ(commands.run("field", "clear", w.asset.ref.asset_id, {{"field", id}}).error().message_id,
            "am.metadata.unsupported_type");
  auto verify = take(db.prepare("SELECT definition_json FROM field_defs WHERE field_id=?"));
  take(verify.bind(1, id));
  ASSERT_EQ(take(verify.step()), am::db::Step::row);
  EXPECT_EQ(take(verify.text(0)), raw);
}

TEST(MetadataUserdata, FailedPostCommitLogReturnsGeneratedIdAndCommittedUserdata) {
  RecordProperty("req", "K-66|K-15");
  World world;
  auto catalog = take(am::catalog::Catalog::open(world.root, writable()));
  Commands commands{meta::Service(catalog)};
  auto state = am::db::Connection::borrow(catalog.library().database(am::library::DatabaseKind::state));
  take(
      state.exec("CREATE TEMP TRIGGER reject_test_log BEFORE INSERT ON op_log "
                 "WHEN NEW.code='metadata.collection.add' BEGIN SELECT RAISE(FAIL,'injected log failure'); END"));
  auto result = take(commands.run("collection", "add", {}, {{"name", "Persisted"}}));
  EXPECT_FALSE(result.at("no_op").get<bool>());
  auto operation = am::Uuid::parse_canonical(result.at("op_id").get<std::string>());
  ASSERT_TRUE(operation);
  EXPECT_EQ(operation->version(), 7);
  ASSERT_EQ(result.at("warnings").size(), 1u);
  EXPECT_EQ(result["warnings"][0]["message_id"], "metadata.op_log_failed");
  auto tree = take(commands.run("collection", "list")).at("items");
  auto matches = std::count_if(tree.begin(), tree.end(), [&](const Json& row) {
    return row.at("id") == result.at("object").at("id") && row.at("name") == "Persisted";
  });
  EXPECT_EQ(matches, 1);
}

TEST(MetadataUserdata, FindStillReportsMissingUserDatabaseWithoutCreatingIt) {
  RecordProperty("req", "K-15|K-66");
  World w;
  auto path = w.root / ".am/userdata.sqlite";
  fs::rename(path, w.work / "saved-userdata.sqlite");
  auto reader = query::Service::open(w.root);
  ASSERT_FALSE(reader);
  EXPECT_EQ(reader.error().message_id, "am.query.userdata_unavailable");
  EXPECT_FALSE(fs::exists(path));
}

TEST(MetadataUserdata, IndependentServiceInstancesSerializeWholeTransactionsOnOneCatalog) {
  RecordProperty("req", "K-15|K-66");
  World w;
  auto catalog = take(am::catalog::Catalog::open(w.root, writable()));
  Commands first{meta::Service(catalog)}, second{meta::Service(catalog)};
  std::barrier start(2);
  constexpr int edits = 12;
  std::vector<am::Result<Json>> a, b;
  auto create = [&](Commands& caller, std::vector<am::Result<Json>>& results) {
    for (int i = 0; i < edits; ++i) {
      start.arrive_and_wait();
      results.push_back(caller.run("collection", "add", {}, {{"name", "Concurrent"}}));
    }
  };
  {
    std::jthread left(create, std::ref(first), std::ref(a)), right(create, std::ref(second), std::ref(b));
  }
  for (const auto& batch : {std::cref(a), std::cref(b)}) {
    for (const auto& result : batch.get()) {
      ASSERT_TRUE(result) << am::to_log_string(result.error());
      EXPECT_FALSE(result->at("no_op").get<bool>());
    }
  }
  auto items = take(first.run("collection", "list")).at("items");
  ASSERT_EQ(items.size(), 1u + 2u * edits);
  for (std::size_t i = 0; i < items.size(); ++i) EXPECT_EQ(items.at(i).at("position"), i);
}

// Include every column (including NULL, timestamps, ordering, and the serialized
// definition/query), independent of the in-database physical row order.
Json dump_userdata(am::db::Connection& db) {
  Json result = Json::object();
  for (const char* table : {"collections", "collection_items", "saved_searches", "tag_dict", "tag_aliases",
                            "tag_relations", "category_tree", "field_defs", "suggestion_decisions", "attention_marks"}) {
    auto info = take(db.prepare("PRAGMA table_info(" + std::string(table) + ")"));
    std::string cols;
    while (take(info.step()) == am::db::Step::row) {
      if (!cols.empty()) cols += ",";
      cols += take(info.text(1));
    }
    auto query = take(db.prepare("SELECT json_array(" + cols + ") FROM " + table + " ORDER BY " + cols));
    auto rows = Json::array();
    while (take(query.step()) == am::db::Step::row) rows.push_back(Json::parse(take(query.text(0))));
    result[table] = std::move(rows);
  }
  return result;
}
TEST(MetadataUserdata, TagKeysGroupSpellingsAndFollowLegacySynonymsReadOnly) {
  RecordProperty("req", "K-62|K-66|ADR-0052");
  World w;
  EXPECT_FALSE(am::catalog::tag_search_key("\xff"));
  EXPECT_EQ(take(am::catalog::tag_search_key("  ＰＬＡ\tStraße  ")), "pla strasse");
  std::map<std::string, am::asset_zip::Sha256Digest> hashes;
  std::string first;
  {
    auto cat = take(am::catalog::Catalog::open(w.root, writable()));
    for (auto tag : {"PLA", "Pla", "pla", "PLA", "Plastic", "МАТОВАЯ　 ДЕТАЛЬ"}) {
      auto r = fault_test::request(w.source);
      auto tags = Json::array({tag});
      if (first.empty()) tags.push_back("pla");
      r.metadata.value()["tags"] = tags;
      auto id = take(cat.create(r)).change.ref.asset_id;
      if (first.empty()) first = id;
      hashes[id] = fault_test::hash(fault_test::asset_path(w.root, id));
    }
    auto reader = take(query::Service::open(cat.library()));
    auto plain = take(query::parse(""));
    auto tags = take(reader.facets(plain, {"tag"}))["facets"]["tag"];
    ASSERT_EQ(tags.size(), 3u);
    EXPECT_EQ(tags[0]["value"], "PLA");
    EXPECT_EQ(tags[0]["count"], 4);
    // An asset carrying both spellings counts once, also under a bound filter.
    auto filtered = take(reader.facets(take(query::parse("health:ok -health:missing")), {"tag"}))["facets"]["tag"];
    EXPECT_EQ(filtered, tags);
    EXPECT_TRUE(take(reader.facets(take(query::parse("health:missing")), {"tag"}))["facets"]["tag"].empty());
    EXPECT_EQ(take(reader.count(take(query::parse("tag:pla"))))["count"], 4);
    EXPECT_EQ(take(reader.view({first}))["rows"][0]["tags"], query::Json::array({"PLA", "pla"}));
    auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
    take(db.exec("INSERT INTO tag_dict VALUES('PLA','Filament',NULL,'2021'),('pla','Later',NULL,'2022'),"
                 "('Plastic','Plastic',NULL,'2020'); INSERT INTO tag_aliases VALUES('POLY','pla');"
                 "INSERT INTO tag_relations VALUES('PLA','Plastic','synonym','accepted','user','2022')"));
  }
  {
    auto options = writable();
    options.mode = am::library::Mode::read_only;
    auto cat = take(am::catalog::Catalog::open(w.root, options));
    Commands s{meta::Service(cat)};
    auto items = take(s.run("tag", "dict-list"))["items"];
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0]["aliases"], Json::array({"poly"}));
    auto reader = take(query::Service::open(cat.library()));
    for (auto text : {"tag:pla", "tag:Poly", "tag:PLASTIC"})
      EXPECT_EQ(take(reader.count(take(query::parse(text))))["count"], 5);
    EXPECT_EQ(take(reader.count(take(query::parse("tag:\"  матовая  деталь  \""))))["count"], 1);
    auto labels = take(reader.facets(take(query::parse("")), {"tag"}))["facets"]["tag"];
    EXPECT_EQ(labels[0]["value"], "Filament");
    EXPECT_EQ(labels[0]["count"], 4);
  }
  {
    auto db = take(am::db::Connection::open(w.root / ".am/index.sqlite"));
    take(db.exec("DROP INDEX asset_tags_key; ALTER TABLE asset_tags DROP COLUMN tag_key;"
                 "CREATE INDEX asset_tags_tag ON asset_tags(tag); PRAGMA user_version=4"));
  }
  {
    auto cat = take(am::catalog::Catalog::open(w.root, writable()));
    ASSERT_TRUE(cat.open_report().rebuild);
    EXPECT_EQ(cat.open_report().rebuild->indexed, hashes.size()+1);
    Commands s{meta::Service(cat)};
    auto edit = take(s.run("tag", "dict-set", "Pla"));
    EXPECT_TRUE(edit.at("no_op"));
    ASSERT_EQ(edit.at("warnings").size(), 1u);
    EXPECT_EQ(edit["warnings"][0]["message_id"], "metadata.tag_keys_merged");
    EXPECT_EQ(edit["warnings"][0]["args"]["count"], 1);
    const auto log = take(cat.operation_log().query({}));
    EXPECT_TRUE(std::any_of(log.begin(), log.end(), [](const auto& row) {
      return row.code == "metadata.tag_keys_merged" && Json::parse(*row.detail_json)["count"] == 1;
    }));
    auto reader = take(query::Service::open(cat.library()));
    EXPECT_EQ(take(reader.count(take(query::parse("tag:PoLy"))))["count"], 5);
  }
  for (const auto& [id, digest] : hashes)
    EXPECT_EQ(fault_test::hash(fault_test::asset_path(w.root, id)), digest);
}

TEST(MetadataUserdata, DictionaryCollisionInterruptionAndReopen) {
  RecordProperty("req", "K-66|ADR-0052");
  World w;
  Json final_rows;
  {
    auto cat = take(am::catalog::Catalog::open(w.root, writable()));
    auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
    Commands s{meta::Service(cat)};
    take(db.exec("INSERT INTO tag_dict VALUES('Red','Old','color','2019'),('RED','New',NULL,'2022'),"
                 "('Blue','B',NULL,'2020'); INSERT INTO tag_aliases VALUES('red','Red'),('Pink','RED'),"
                 "('PINK','Blue'); INSERT INTO tag_relations VALUES('RED','Blue','related','accepted','src','2021')"));
    auto original = dump_userdata(db);
    auto conflict = s.run("tag", "dict-set", "PLA");
    ASSERT_FALSE(conflict);
    EXPECT_EQ(conflict.error().message_id, "am.metadata.alias_conflict");
    for (auto word : {"pink", "blue", "red"}) EXPECT_NE(conflict.error().ctx.detail.find(word), std::string::npos);
    EXPECT_EQ(dump_userdata(db), original);
    take(db.exec("DELETE FROM tag_aliases WHERE alias='PINK';"
                 "CREATE TEMP TRIGGER interrupt BEFORE INSERT ON tag_aliases BEGIN SELECT raise(ABORT,'stop'); END"));
    original = dump_userdata(db);
    EXPECT_FALSE(s.run("tag", "dict-set", "PLA"));
    EXPECT_EQ(dump_userdata(db), original);
    take(db.exec("DROP TRIGGER interrupt"));
    take(s.run("tag", "dict-set", "PLA"));
    auto duplicate = s.run("tag", "alias-add", "Blue", {{"alias", " pINk "}});
    ASSERT_FALSE(duplicate);
    EXPECT_EQ(duplicate.error().ctx.detail, "pink -> red, blue");
    final_rows = dump_userdata(db);
    EXPECT_EQ(final_rows["tag_aliases"], Json::array({{"pink", "red"}}));
    EXPECT_EQ(final_rows["tag_relations"], Json::array({{"red", "blue", "related", "accepted", "src", "2021"}}));
    auto items = take(s.run("tag", "dict-list"))["items"];
    ASSERT_EQ(items.size(), 3u);
    EXPECT_EQ(items[1]["display"], "Old");
    EXPECT_EQ(items[1]["color"], "color");
    EXPECT_EQ(items[2]["tag"], "pla");
    EXPECT_EQ(items[2]["display"], "PLA");
    EXPECT_TRUE(take(s.run("tag", "alias-add", "rEd", {{"alias", " PINK "}}))["no_op"]);
  }
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands s{meta::Service(cat)};
  auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
  take(db.exec("CREATE TEMP TRIGGER no_rewrite BEFORE DELETE ON tag_dict BEGIN SELECT raise(ABORT,'repeat'); END"));
  EXPECT_TRUE(take(s.run("tag", "dict-set", "pla"))["warnings"].empty());
  EXPECT_EQ(dump_userdata(db), final_rows);
}

TEST(MetadataUserdata, RemoveConflictingAliasEdgesOneAtATime) {
  RecordProperty("req", "K-66|ADR-0052");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  auto db = am::db::Connection::borrow(cat.library().database(am::library::DatabaseKind::userdata));
  Commands s{meta::Service(cat)};
  take(db.exec("INSERT INTO tag_dict VALUES('PLA','First',NULL,'2019'),('Pla','Second',NULL,'2020'),"
               "('Other','Other',NULL,'2021'); INSERT INTO tag_aliases VALUES('pla','Other'),"
               "('Rose','Other'),('ROSE','Pla')"));
  auto original = dump_userdata(db);
  auto blocked = s.run("tag", "dict-set", "new");
  ASSERT_FALSE(blocked);
  EXPECT_EQ(blocked.error().message_id, "am.metadata.alias_conflict");
  EXPECT_EQ(dump_userdata(db), original);
  auto first = take(s.run("tag", "alias-remove", " OTHER ", {{"alias", "PLA"}}));
  EXPECT_FALSE(first.at("no_op").get<bool>());
  ASSERT_EQ(first.at("warnings").size(), 1u);
  const auto& warning = first["warnings"][0];
  EXPECT_EQ(warning["message_id"], "metadata.alias_conflicts_remaining");
  EXPECT_EQ(warning["args"]["detail"], "rose -> other, pla");
  auto midway = dump_userdata(db);
  EXPECT_EQ(midway["tag_dict"], original["tag_dict"]);
  EXPECT_EQ(midway["tag_aliases"].size(), 2u);
  EXPECT_FALSE(s.run("tag", "alias-add", "PLA", {{"alias", "new"}}));
  EXPECT_EQ(dump_userdata(db), midway);
  auto second = take(s.run("tag", "alias-remove", "other", {{"alias", " rose "}}));
  EXPECT_EQ(second["warnings"][0]["message_id"], "metadata.tag_keys_merged");
  auto final_rows = dump_userdata(db);
  EXPECT_EQ(final_rows["tag_aliases"], Json::array({{"rose", "pla"}}));
  ASSERT_EQ(final_rows["tag_dict"].size(), 2u);
  EXPECT_EQ(final_rows["tag_dict"][1][0], "pla");
  EXPECT_EQ(final_rows["tag_dict"][1][1], "First");
  // Both rows may already be lower-case even though the alias shadows a tag.
  take(db.exec("INSERT INTO tag_aliases VALUES('pla','other')"));
  EXPECT_FALSE(s.run("tag", "dict-set", "new"));
  take(s.run("tag", "alias-remove", "Other", {{"alias", "Pla"}}));
  EXPECT_EQ(dump_userdata(db), final_rows);
}

TEST(MetadataUserdata, OldBackupUsesKeysForFullAndSelectiveRestore) {
  RecordProperty("req", "K-118|K-119|ADR-0052");
  World w;
  auto copy = w.work / "old.snapshot";
  {
    auto src = take(am::library::Library::open(w.root, writable()));
    auto* raw = src.database(am::library::DatabaseKind::userdata);
    auto db = am::db::Connection::borrow(raw);
    take(db.exec("INSERT INTO tag_dict VALUES('PLA','First',NULL,'2019'),('Pla','Later',NULL,'2020'),"
                 "('X','X',NULL,'2020'); INSERT INTO tag_aliases VALUES('Alias','Pla');"
                 "INSERT INTO tag_relations VALUES('PLA','X','synonym','accepted','src','2021')"));
    take(am::library::backup_database(raw, copy));
  }
  auto digest = fault_test::hash(copy);
  auto full = w.work / "full";
  take(am::library::Library::init(full));
  take(am::library::restore_database(copy, full / ".am/userdata.sqlite"));
  auto db = take(am::db::Connection::open(full / ".am/userdata.sqlite", true));
  auto expected = dump_userdata(db);
  EXPECT_EQ(expected["tag_dict"].size(), 2u);
  EXPECT_EQ(expected["tag_dict"][0][0], "pla");
  EXPECT_EQ(expected["tag_dict"][0][1], "First");
  EXPECT_EQ(expected["tag_aliases"], Json::array({{"alias", "pla"}}));
  EXPECT_EQ(expected["tag_relations"][0][1], "x");
  auto selective = w.work / "selective";
  take(am::library::Library::init(selective));
  auto lib = take(am::library::Library::open(selective, writable()));
  auto* raw = lib.database(am::library::DatabaseKind::userdata);
  auto target = am::db::Connection::borrow(raw);
  take(target.exec("INSERT INTO tag_dict VALUES('pLA','First',NULL,'2019')"));
  auto before = dump_userdata(target);
  am::library::UserdataMergeOptions o;
  o.dry_run = true;
  auto plan = take(am::library::merge_userdata(raw, copy, o));
  EXPECT_FALSE(plan.unresolved);
  EXPECT_EQ(dump_userdata(target), before);
  o.dry_run = false;
  auto applied = take(am::library::merge_userdata(raw, copy, o));
  EXPECT_TRUE(applied.committed);
  EXPECT_EQ(dump_userdata(target), expected);
  EXPECT_EQ(fault_test::hash(copy), digest);
}

TEST(MetadataUserdata, CatalogRebuildSyncAndSelectiveBackupPreserveEveryUserColumn) {
  RecordProperty("req", "K-66|K-15");
  World w;
  auto cat = take(am::catalog::Catalog::open(w.root, writable()));
  Commands s{meta::Service(cat)};
  auto coll = s.add("Collection");
  take(s.run("collection", "add-assets", coll, {{"assets", {w.asset.ref.asset_id}}}));
  take(s.run("category", "tree-set", {}, {{"path", {"A", "B"}}, {"display", "Tree label"}, {"position", 3}}));
  take(s.run("tag", "dict-set", "A", {{"display", "First"}, {"color", "#223344"}}));
  take(s.run("tag", "dict-set", "B"));
  take(s.run("tag", "alias-add", "A", {{"alias", "other spelling"}}));
  take(s.run("saved-search", "add", {}, {{"name", "A"}, {"value", query::parse("tag:A").value()}}));
  take(s.run("saved-search", "add", {}, {{"name", "Review"}, {"value", query::parse("review:pending").value()}}));
  take(s.run("field", "define", {},
             {{"value",
               {{"name", "Color"},
                {"type", "enum"},
                {"scopes", {"asset"}},
                {"options", Json::array({{{"id", "r"}, {"label", "Red"}, {"deprecated", true}}})}}}}));
  auto* raw = cat.library().database(am::library::DatabaseKind::userdata);
  auto db = am::db::Connection::borrow(raw);
  take(db.exec(
      "INSERT INTO tag_relations(tag_a,tag_b,kind,status,created_at) VALUES('a','b','synonym','accepted','2020')"));
  take(db.exec("INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,value_json,"
               "candidate_key,basis_key,created_at) VALUES('decision','" + w.asset.ref.asset_id +
               "','asset','" + w.asset.ref.asset_id + "','{}','[]','candidate','basis','2026')"));
  auto before = dump_userdata(db);
  take(cat.indexer().rebuild());
  EXPECT_EQ(dump_userdata(db), before);
  take(cat.sync());
  EXPECT_EQ(dump_userdata(db), before);
  auto copy = w.work / "userdata.snapshot";
  take(am::library::backup_database(raw, copy));
  auto restored = w.work / "restored";
  take(am::library::Library::init(restored));
  auto target = take(am::library::Library::open(restored, writable()));
  auto* into = target.database(am::library::DatabaseKind::userdata);
  auto merged = take(am::library::merge_userdata(into, copy, {}));
  EXPECT_TRUE(merged.committed);
  auto target_db = am::db::Connection::borrow(into);
  EXPECT_EQ(dump_userdata(target_db), before);
}
}  // namespace
