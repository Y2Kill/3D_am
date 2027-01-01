#include <gtest/gtest.h>
#include <sqlite3.h>
#include <set>

#include "am/application/job_service.hpp"
#include "am/application/window_bulk.hpp"
#include "am/application/window_owner.hpp"
#include "am/application/edit_draft.hpp"
#include "am/services/catalog/query.hpp"
#include "am/services/metadata/bulk.hpp"
#include "fault_world.hpp"
#include "../support/repository_callbacks.hpp"
#include "zip_builder.hpp"
namespace {
using namespace am;
using namespace fault_test;
class MetadataBulk : public ::testing::Test {
 protected:
  World w;
  std::string id = w.asset.ref.asset_id;
  std::optional<application::JobService> owner;
  std::string job;
  void open(metadata::BulkHook hook = {}) {
    application::JobServiceOptions o;
    o.poll_backup_schedule = false;
    o.bulk_hook = std::move(hook);
    owner.emplace(take(application::JobService::open(w.root, o, writable())));
  }
  auto& cat() { return owner->catalog(); }
  auto& repo() { return cat().library().assets(); }
  auto index() { return db::Connection::borrow(cat().library().database(library::DatabaseKind::index)); }
  Json doc() { return Json::parse(take(repo().snapshot(w.asset.ref)).manifest_text()); }
  void verify() {
    auto v = take(repo().verify(w.asset.ref));
    ASSERT_FALSE(v.error);
    EXPECT_EQ(v.v1, repository::CheckStatus::passed);
    EXPECT_EQ(v.v2, repository::CheckStatus::passed);
    EXPECT_EQ(v.v3, repository::CheckStatus::passed);
    EXPECT_EQ(v.container_verification, repository::ContainerVerification::full);
  }
  void enqueue(Json input) {
    if (!input.contains("ids") && !input.contains("query")) input["ids"] = Json::array({id});
    job = take(owner->enqueue(take(metadata::prepare_bulk(cat(), input)))).job_id;
  }
  contracts::JobRecord execute() {
    take(owner->run({}, jobs::RunMode::keep_session, job));
    return take(owner->store().get(job)).value();
  }
  Json run(Json input) {
    enqueue(input);
    auto rec = execute();
    EXPECT_EQ(rec.state, contracts::JobState::succeeded) << rec.error_json.value_or("");
    return Json::parse(rec.result_json.value());
  }
  Json action(std::string a, Json args) {
    auto result = run({{"action", a}, {"args", args}});
    EXPECT_EQ(result.at("outcome"), "completed") << result;
    return result.at("rows").at(0);
  }
  void suggest(int n, Json target, Json value, std::string key = "") {
    if (key.empty()) key = std::to_string(n);
    auto db = index();
    bool done = take(metadata::dismissed(cat(), id, key, "basis"));
    auto q =
        take(db.prepare("INSERT INTO "
                        "suggestions(id,asset_id,owner_scope,owner_id,target_json,value_json,handler,handler_version,"
                        "basis,confidence,content_key,candidate_key,basis_key,created_at,state) "
                        "VALUES(?1,?2,'asset',?2,?3,?4,'test','1',?5,'0.7','content',?6,'basis','now',?7)"));
    take(q.bind(1, static_cast<std::int64_t>(n)));
    take(q.bind(2, id));
    take(q.bind(3, target.dump()));
    take(q.bind(4, value.dump()));
    take(q.bind(5, R"({"method":"content_analysis","evidence":[{"note":"test"}]})"));
    take(q.bind(6, key));
    take(q.bind(7, done ? "dismissed" : "open"));
    take(q.step());
  }
  Json standard(std::string f) { return {{"kind", "standard"}, {"field", f}}; }
  application::EditDraft draft() {
    auto snap = take(repo().snapshot(w.asset.ref));
    return {{id, snap.revision(), snap.base().manifest_sha256, {}},
            {{"metadata", snap.manifest().known().at("asset").at("metadata")}}};
  }
  metadata::Request suggestion(std::string action) {
    auto rows = take(metadata::draft_suggestions(cat(), id));
    return {"suggestion", action, id, {{"snapshot", rows.at("items").front().at("snapshot")}}, {}, {}};
  }
  Json review(std::string a, Json ids) {
    return run({{"action", "suggestion." + a}, {"suggestion_ids", ids}}).at("rows");
  }
};
Json source_args(const std::string& action) {
  return {{"field","sources"},{action,{{"kind","channel"},{"name"," Straße "}}}};
}
TEST_F(MetadataBulk, SourceSelectionEmptyAndTwoHundredDistinctIdentities) {
  RecordProperty("req","K-64|ADR-0056");
  open();
  Json input{{"action","meta.set"},{"args",source_args("add")},
             {"query",take(catalog::query::parse("tag:absent"))}};
  EXPECT_TRUE(run(input).at("rows").empty());
  for (auto bad : {Json{{"kind","channel"}}, Json{{"name","A"}}, Json{{"kind","a"},{"url","relative"}},
                   Json{{"kind","a"},{"name","x"},{"source_id",Uuid::v4().to_string()}}}) {
    auto invalid = input;
    invalid["args"]["add"] = bad;
    EXPECT_FALSE(metadata::prepare_bulk(cat(),invalid));
  }
  input.erase("query");
  input["ids"] = Json::array({id});
  for (int n = 1; n < 200; ++n)
    input["ids"].push_back(take(cat().create(repository::CreateRequest{})).change.ref.asset_id);
  EXPECT_EQ(action("meta.set",source_args("add"))["outcome"],"changed");
  auto result = run(input);
  ASSERT_EQ(result.at("rows").size(),200u);
  std::set<std::string> seen;
  for (const auto& r : result.at("rows")) {
    EXPECT_EQ(r.at("outcome"), r.at("asset_id") == id ? "no_op" : "changed");
    auto snap = take(repo().snapshot({w.asset.ref.library_id,r.at("asset_id").get<std::string>()}));
    const auto& sources = snap.manifest().known().at("origin").at("sources");
    ASSERT_EQ(sources.size(),1u);
    EXPECT_TRUE(seen.insert(sources.front().at("id").get<std::string>()).second);
    EXPECT_EQ(snap.revision(),2u);
  }
}
TEST_F(MetadataBulk, SourceConfirmAllGuessesAndAtomicRemovalPerAsset) {
  RecordProperty("req","ADR-0056|ADR-0052");
  open();
  auto create = [&](bool blocked) {
    auto r = request(w.source);
    auto sources = Json::array();
    for (auto name : {"STRASSE","Straße","strasse"}) {
      Json item{{"id",Uuid::v4().to_string()},{"kind","channel"},{"name",name}};
      if (sources.size() < 2)
        item["claims"] = Json::array({Json{{"id",Uuid::v4().to_string()},{"method","directory_inference"},
             {"relation","supports_selected"},{"created_at","2026-11-27T00:00:00Z"},{"target",{{"kind","self"}}}}});
      sources.push_back(item);
    }
    if (blocked) {
      Json claim{{"id",Uuid::v4().to_string()},{"method","user_input"},{"target",{{"kind","self"}}},
                 {"relation","supports_selected"},{"created_at","2026-11-27T00:00:00Z"},
                 {"evidence",Json::array({Json{{"source_id",sources.back().at("id")}}})}};
      r.files.front().files.front().metadata = Json{{"claims",Json::array({claim})}};
    }
    r.origin = Json{{"sources",sources}};
    return take(cat().create(r)).change.ref;
  };
  const auto blocked = create(true), other = create(false);
  auto operate = [&](const std::string& key) {
    return run({{"action","meta.set"},{"args",source_args(key)},{"ids",{blocked.asset_id,other.asset_id,id}}});
  };
  EXPECT_EQ(operate("add")["rows"][0]["outcome"],"no_op");
  auto result = operate("confirm");
  EXPECT_EQ(result["rows"][0]["outcome"],"changed");
  EXPECT_EQ(result["rows"][2]["outcome"],"no_op");
  EXPECT_EQ(operate("confirm")["rows"][1]["outcome"],"no_op");
  auto snap = take(repo().snapshot(blocked));
  const auto& m = snap.manifest().known();
  EXPECT_EQ(snap.revision(),2u);
  EXPECT_EQ(m.at("history").at("entries").back().at("changes").size(),2u);
  const auto& rows = m.at("origin").at("sources");
  EXPECT_EQ(rows[0].at("claims").size(),2u);
  EXPECT_EQ(rows[1].at("claims").back().at("method"),"user_input");
  EXPECT_FALSE(rows[2].contains("claims"));
  auto remove = operate("remove");
  EXPECT_EQ(remove["rows"][0]["outcome"],"failed");
  EXPECT_EQ(remove["rows"][0]["message_id"],"am.metadata.source_referenced");
  EXPECT_EQ(take(repo().snapshot(blocked)).base().manifest_sha256,snap.base().manifest_sha256);
  auto success = take(repo().snapshot(other));
  EXPECT_EQ(success.revision(),3u);
  EXPECT_TRUE(success.manifest().known().at("origin").at("sources").empty());
  EXPECT_EQ(operate("remove")["rows"][1]["outcome"],"no_op");
}
TEST_F(MetadataBulk, SourceResumeAfterZipCommitAndCancelBetweenAssets) {
  RecordProperty("req","K-64|ADR-0056");
  open([&](std::string_view point, size_t) {
    if (point == "acquired") take(owner->control("pause",job));
  });
  auto other = take(cat().create(repository::CreateRequest{})).change.ref;
  enqueue({{"action","meta.set"},{"args",source_args("add")},{"ids",{id,other.asset_id}}});
  auto rec = execute();
  ASSERT_EQ(rec.state,contracts::JobState::paused);
  // Materialize the crash boundary: ZIP committed, job checkpoint still pending.
  auto pending = Json::parse(rec.result_json.value()).at("checkpoint").at("pending");
  metadata::Request edit{"meta","set",id,source_args("add"),{},{},false,pending.at("op_id").get<std::string>()};
  take(metadata::Service(cat()).execute(edit));
  auto before = bytes(w.zip());
  owner.reset();
  open([&](std::string_view point, size_t n) {
    if (point == "checkpoint" && n == 0) take(owner->control("cancel",job));
  });
  take(owner->control("resume",job));
  auto resumed = execute();
  ASSERT_EQ(resumed.state,contracts::JobState::cancelled);
  auto rows = Json::parse(resumed.result_json.value()).at("checkpoint").at("rows");
  ASSERT_EQ(rows.size(),1u);
  EXPECT_EQ(rows[0].at("outcome"),"changed");
  EXPECT_EQ(rows[0].at("revision"),2);
  EXPECT_EQ(bytes(w.zip()),before);
  EXPECT_EQ(take(repo().snapshot(other)).revision(),1u);
  verify();
}
TEST_F(MetadataBulk, OnlineRebuildKeepsDismissalAndCurrentSuggestions) {
  RecordProperty("req", "K-68|K-112");
  open();
  suggest(1, standard("title"), "Dismissed", "key");
  const auto before = bytes(w.zip());
  catalog::OnlineRebuildOptions options;
  options.checkpoint = [&](std::string_view point) {
    if (point != "batch") return;
    EXPECT_EQ(review("dismiss", {1})[0]["outcome"], "changed");
    suggest(2, standard("title"), "New suggestion");
  };
  take(cat().rebuild_online(options));
  EXPECT_EQ(bytes(w.zip()), before);
  EXPECT_TRUE(take(metadata::dismissed(cat(), id, "key", "basis")));
  auto q = take(index().prepare("SELECT id,state FROM suggestions ORDER BY id"));
  ASSERT_EQ(take(q.step()), db::Step::row);
  EXPECT_EQ(q.integer(0), 1);
  EXPECT_EQ(take(q.text(1)), "dismissed");
  ASSERT_EQ(take(q.step()), db::Step::row);
  EXPECT_EQ(q.integer(0), 2);
  EXPECT_EQ(take(q.text(1)), "open");
  EXPECT_EQ(take(q.step()), db::Step::done);
}
TEST_F(MetadataBulk, DraftSuggestionCommit) {
  RecordProperty("req", "K-63|K-65|ADR-0049");
  open();
  auto file = request(w.source).files.front();
  file.files.front().path = "image.png";
  file.files.front().file_id = Uuid::v4().to_string();
  repository::ChangeRequest change;
  change.ref = w.asset.ref;
  change.expected_rev = 1;
  change.ops.emplace_back(file);
  take(cat().change(change));
  for (bool cover : {false, true}) {
    suggest(1, standard("tags"), Json::array({cover ? "oak" : "pine"}));
    auto d = draft();
    d = take(application::fold(d, {"tag", "add", id, {{"value", cover ? "B" : "A"}}, {}, {}}));
    d = take(application::fold(d, suggestion("confirm")));
    if (cover) d = take(application::fold(d, {"cover", "set", id, {{"value", *file.files.front().file_id}}, {}, {}}));
    const auto projection = take(application::projected(d));
    std::vector<metadata::Outcome> outcomes;
    auto result = take(metadata::Service(cat()).apply(d.batch, outcomes));
    auto manifest = doc();
    const auto& entry = manifest["history"]["entries"].back();
    EXPECT_EQ(entry["operation"], cover ? "session_committed" : "metadata_changed");
    EXPECT_EQ(entry["revision"], d.batch.revision + 1);
    EXPECT_EQ(entry["operation_id"], result["op_id"]);
    ASSERT_EQ(entry["changes"].size(), cover ? 4u : 3u);
    EXPECT_EQ(entry["changes"][0]["field"], "tags");
    EXPECT_EQ(entry["changes"][1]["field"], "tags");
    if (cover) {
      // Same handler and method already support the tags array.
      EXPECT_EQ(entry["changes"][2]["kind"], "preview_add");
      EXPECT_EQ(entry["changes"][3]["field"], "primary_id");
    } else EXPECT_EQ(entry["changes"][2]["kind"], "claim_add");
    EXPECT_EQ(manifest["asset"]["metadata"]["claims"].size(), 1u);
    EXPECT_EQ(manifest["asset"]["metadata"]["tags"], projection.at("metadata").at("tags"));
    EXPECT_TRUE(take(metadata::suggestions(cat(), id))["items"].empty());
    EXPECT_FALSE(take(metadata::dismissed(cat(), id, "1", "basis")));
    EXPECT_EQ(take(metadata::Service(cat()).apply(d.batch, outcomes))["no_op"], true);
    verify();
  }
}

TEST_F(MetadataBulk, DraftSuggestionRejectRecovery) {
  RecordProperty("req", "K-63|K-65|ADR-0049");
  open();
  suggest(1, standard("title"), "Other");
  application::DraftStore store(w.work, w.asset.ref.library_id);
  auto d = take(application::fold(draft(), suggestion("reject")));
  d.submitted = d.batch.actions.size();
  auto next = take(application::fold(d, {"tag", "add", id, {{"value", "later"}}, {}, {}}, d.submitted));
  take(store.save(next));
  std::vector<metadata::Outcome> outcomes;
  {
    auto db = db::Connection::borrow(cat().library().database(library::DatabaseKind::userdata));
    take(db.exec("CREATE TEMP TRIGGER interrupt BEFORE INSERT ON suggestion_decisions "
                 "BEGIN SELECT RAISE(FAIL,'interrupt decision'); END"));
    ASSERT_FALSE(metadata::Service(cat()).apply(d.batch, outcomes));
    EXPECT_FALSE(take(metadata::dismissed(cat(), id, "1", "basis")));
    EXPECT_EQ(doc()["asset"]["revision"], 2);
  }
  owner.reset();
  open();
  const auto before = bytes(w.zip());
  auto recovered = take(store.load());
  ASSERT_EQ(recovered.size(), 1u);
  auto batch = recovered.front().batch;
  ASSERT_EQ(recovered.front().submitted, 1u);
  ASSERT_EQ(batch.actions.size(), 2u);
  EXPECT_EQ(batch.actions.back().args.at("value"), "later");
  batch.actions.resize(recovered.front().submitted);
  auto result = take(metadata::Service(cat()).apply(batch, outcomes));
  EXPECT_EQ(result["no_op"], true);
  EXPECT_TRUE(take(metadata::dismissed(cat(), id, "1", "basis")));
  EXPECT_EQ(bytes(w.zip()), before);
  EXPECT_EQ(doc()["asset"]["metadata"]["claims"].size(), 1u);
}

TEST_F(MetadataBulk, DraftSuggestionFoldAndConflict) {
  RecordProperty("req", "K-63|K-65|ADR-0049");
  open();
  suggest(1, standard("title"), "Chair");
  auto d = take(application::fold(draft(), suggestion("confirm")));
  EXPECT_EQ(take(application::projected(d))["metadata"]["title"], "Chair");
  d = take(application::fold(d, suggestion("reject")));
  ASSERT_EQ(d.batch.actions.size(), 1u);
  EXPECT_EQ(d.batch.actions.front().action, "reject");
  EXPECT_EQ(take(application::projected(d)), d.base);
  EXPECT_TRUE(take(application::fold(d, suggestion("dismiss"))).batch.actions.empty());
  d = take(application::fold(d, suggestion("confirm")));
  ASSERT_EQ(d.batch.actions.size(), 1u);
  application::DraftStore store(w.work, w.asset.ref.library_id);
  take(store.save(d));
  std::vector<metadata::Outcome> outcomes;
  for (bool removed : {false, true}) {
    take(index().exec(removed ? "DELETE FROM suggestions" : "UPDATE suggestions SET handler_version='2'"));
    auto r = metadata::Service(cat()).apply(d.batch, outcomes);
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().message_id, removed ? "am.suggestion.not_found" : "am.suggestion.changed");
    EXPECT_EQ(outcomes.front().state, "conflict");
    EXPECT_EQ(take(store.load()).front().batch.actions.front().args, d.batch.actions.front().args);
    EXPECT_EQ(doc()["asset"]["revision"], 1);
  }
}

TEST_F(MetadataBulk, DraftFollowsOnlyOneBulkRevision) {
  RecordProperty("req", "K-63|K-65|ADR-0049");
  open();
  auto d = take(application::fold(draft(), {"meta", "set", id, {{"field", "title"}, {"value", "Next"}}, {}, {}}));
  auto changed = action("tag.add", {{"value", "During"}});
  d.batch.preceding_bulk_revision = changed.at("revision").get<std::uint64_t>();
  std::vector<metadata::Outcome> outcomes;
  auto result = take(metadata::Service(cat()).apply(d.batch, outcomes));
  EXPECT_EQ(result["revision"], d.batch.revision + 2);
  EXPECT_EQ(doc()["asset"]["metadata"]["title"], "Next");
  EXPECT_EQ(doc()["asset"]["metadata"]["tags"].back(), "During");
  auto stale = metadata::Service(cat()).apply(d.batch, outcomes);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.repo.revision_conflict");
}

TEST_F(MetadataBulk, KeyComparisonIsOptionalAndReplacesAtFirstOccurrence) {
  RecordProperty("req", "K-63|K-64|ADR-0052");
  open();
  action("tag.replace", {{"value", {"Before", "pla", "Middle", "Pla", "After"}}});
  const auto before = hash(w.zip());
  EXPECT_EQ(action("tag.add", {{"value", " PLA "}, {"by_key", true}})["outcome"], "no_op");
  EXPECT_EQ(hash(w.zip()), before);
  EXPECT_EQ(action("tag.replace", {{"value", "pla"}, {"to", "PLA"}, {"by_key", true}})["outcome"], "changed");
  EXPECT_EQ(doc()["asset"]["metadata"]["tags"], Json::array({"Before", "PLA", "Middle", "After"}));
  EXPECT_EQ(action("tag.add", {{"value", "pla"}})["outcome"], "changed");
  action("tag.add", {{"value", "Petg"}});
  action("tag.replace", {{"value", "pLa"}, {"to", "PETG"}, {"by_key", true}});
  EXPECT_EQ(doc()["asset"]["metadata"]["tags"], Json::array({"Before", "PETG", "Middle", "After"}));
  action("tag.add", {{"value", "petg"}});
  action("tag.remove", {{"value", "Petg"}, {"by_key", true}});
  EXPECT_EQ(doc()["asset"]["metadata"]["tags"], Json::array({"Before", "Middle", "After"}));
  // A mixed selection from Details is unchanged; the manager's selection is skipped.
  EXPECT_EQ(action("tag.remove", {{"value", "Petg"}, {"by_key", true}})["outcome"], "no_op");
  auto required = run({{"action", "tag.remove"}, {"args", {{"value", "Petg"}, {"by_key", true}, {"require_value", true}}}});
  EXPECT_EQ(required["rows"][0]["outcome"], "skipped");
  auto d = take(application::fold(draft(), {"tag", "add", id, {{"value", "PLA"}, {"by_key", true}}, {}, {}}));
  d = take(application::fold(d, {"tag", "add", id, {{"value", "Pla"}, {"by_key", true}}, {}, {}}));
  EXPECT_EQ(take(application::projected(d))["metadata"]["tags"].back(), "PLA");
  d = take(application::fold(d, {"tag", "remove", id, {{"value", "pla"}, {"by_key", true}}, {}, {}}));
  EXPECT_TRUE(d.batch.actions.empty());
  verify();
}

TEST_F(MetadataBulk, ManagerSelectionMergeAndTrash) {
  RecordProperty("req", "K-64|K-66|ADR-0052");
  open();
  namespace q = catalog::query;
  using Kind = q::ManagerFilter::Kind;
  action("tag.replace", {{"value", {"Before", "pla", "Middle", "Pla", "After"}}});
  auto make = [&](const std::string& tag) {
    auto r = request(w.source);
    r.metadata.value()["tags"] = Json::array({tag});
    return take(cat().create(r)).change.ref;
  };
  auto other = make("Plastic"), gone = make("PLA");
  const auto old = hash(w.zip()), keep = hash(asset_path(w.root, other.asset_id));
  take(cat().trash(gone));
  auto discarded = w.root / "trash" / (gone.asset_id + ".zip");
  const auto trash = hash(discarded);
  auto reader = take(q::Service::open(cat().library()));
  auto select = [&] { return take(reader.manager_assets({Kind::tags, {"pla"}})); };
  EXPECT_EQ(select().active, std::vector<std::string>{id});
  EXPECT_EQ(select().trash, std::vector<std::string>{gone.asset_id});
  EXPECT_EQ(take(reader.manager_assets({Kind::spelling, {}, "Pla"})).active.size(), 1u);
  EXPECT_TRUE(take(reader.manager_assets({Kind::other_spellings, {"pla"}, "PLA"})).trash.empty());
  metadata::Service service(cat());
  auto edit = [&](std::string actionName, std::string key, Json args = Json::object()) {
    return service.execute({"tag", actionName, key, args, {}, {}});
  };
  take(edit("dict-set", "PLA"));
  take(edit("dict-set", "unused"));
  take(edit("alias-add", "pla", {{"alias", "polylactic"}}));
  auto values = take(reader.manager_values());
  EXPECT_FALSE(values.tags.at("plastic").dictionary);
  EXPECT_EQ(values.tags.at("unused").owners.active, 0);
  const auto& row = values.tags.at("pla");
  EXPECT_EQ(row.spellings.size(), 3u);
  EXPECT_EQ(row.owners.active, 1);
  EXPECT_EQ(row.owners.trash, 1);
  EXPECT_EQ(row.spellings.at("Pla").active, 1);
  auto db = db::Connection::borrow(cat().library().database(library::DatabaseKind::userdata));
  take(db.exec("CREATE TRIGGER fail_link BEFORE INSERT ON tag_aliases WHEN NEW.alias='unused' "
               "BEGIN SELECT RAISE(ABORT,'rollback'); END"));
  auto link = [&] { return edit("merge", "Plastic", {{"tags", {"pla", "unused"}}}); };
  EXPECT_FALSE(link());
  EXPECT_EQ(take(reader.manager_values()).tags.at("polylactic").canonical, "pla");
  EXPECT_FALSE(take(reader.manager_values()).tags.at("plastic").dictionary);
  take(db.exec("DROP TRIGGER fail_link"));
  take(link());
  EXPECT_TRUE(take(link()).at("no_op").get<bool>());
  EXPECT_EQ(hash(w.zip()), old);
  EXPECT_EQ(hash(asset_path(w.root, other.asset_id)), keep);
  EXPECT_EQ(hash(discarded), trash);
  for (auto tag : {"pla", "Plastic", "polylactic"})
    EXPECT_EQ(take(reader.count(take(q::parse(std::string("tag:") + tag))))["count"], 2);
  Json change = {{"action", "tag.replace"}, {"ids", select().active},
                 {"args", {{"value", "pla"}, {"to", "Plastic"}, {"by_key", true}}}};
  auto preview = take(metadata::plan_bulk(cat(), change, {}));
  auto actual = run(change);
  ASSERT_EQ(actual["rows"].size(), 1u);
  EXPECT_EQ(actual["rows"][0]["asset_id"], preview[0]["asset_id"]);
  EXPECT_EQ(preview[0]["outcome"], "change");
  EXPECT_EQ(actual["rows"][0]["outcome"], "changed");
  EXPECT_EQ(doc()["asset"]["metadata"]["tags"], Json::array({"Before", "Plastic", "Middle", "After"}));
  EXPECT_EQ(hash(asset_path(w.root, other.asset_id)), keep);
  EXPECT_EQ(hash(discarded), trash);
  EXPECT_EQ(run(change)["rows"][0]["outcome"], "skipped");
  take(cat().restore(gone));
  EXPECT_EQ(take(reader.count(take(q::parse("tag:Plastic"))))["count"], 3);
  take(edit("dict-remove", "plastic"));
  EXPECT_EQ(take(reader.count(take(q::parse("tag:Plastic"))))["count"], 2);
}

TEST_F(MetadataBulk, MergeKeepsLinksOutsideTheSelection) {
  RecordProperty("req", "K-64|ADR-0052");
  open();
  metadata::Service service(cat());
  auto edit = [&](std::string name, std::string key, Json args = Json::object()) {
    return take(service.execute({"tag", name, key, args, {}, {}}));
  };
  auto reader = take(catalog::query::Service::open(cat().library()));
  auto links = [&](const char* tag) { return take(reader.manager_values()).tags.at(tag).links; };
  using Names = std::vector<std::string>;
  edit("dict-set", "PLA");
  edit("dict-set", "Resin");
  edit("alias-add", "PLA", {{"alias", "polylactide"}});
  edit("alias-add", "Resin", {{"alias", "sla"}});
  // Both the new main tag and a source were aliases of entries that are not selected.
  edit("merge", "polylactide", {{"tags", {"sla"}}});
  EXPECT_EQ(links("polylactide"), (Names{"pla", "resin", "sla"}));
  EXPECT_EQ(links("pla"), Names{"polylactide"});
  EXPECT_TRUE(edit("merge", "polylactide", {{"tags", {"sla"}}}).at("no_op").get<bool>());
  // A selected old owner becomes an ordinary alias.
  edit("merge", "polylactide", {{"tags", {"pla", "sla"}}});
  EXPECT_EQ(take(reader.manager_values()).tags.at("pla").canonical, "polylactide");
  EXPECT_EQ(links("polylactide"), (Names{"pla", "resin", "sla"}));
}

TEST_F(MetadataBulk, ManagerBranchSegmentsAndFields) {
  RecordProperty("req", "K-64|K-66");
  open();
  using Kind = catalog::query::ManagerFilter::Kind;
  Json paths = Json::array({{"Sci-fi", "A/B"}, {"Sci-fi old"}, {"Other", "A/B"}, {"Sci-fi"}});
  action("category.replace", {{"value", paths}});
  auto reader = take(catalog::query::Service::open(cat().library()));
  auto values = take(reader.manager_values());
  EXPECT_EQ(values.categories.at({"Sci-fi"}).direct.active, 1);
  EXPECT_EQ(values.categories.at({"Sci-fi"}).branch.active, 1);
  auto ids = take(reader.manager_assets({Kind::branch, {"Sci-fi"}})).active;
  ASSERT_EQ(ids, std::vector<std::string>{id});
  Json move = {{"action", "category.replace"}, {"ids", ids},
               {"args", {{"value", {"Sci-fi"}}, {"branch_to", {"Sci-fi", "child"}}}}};
  EXPECT_FALSE(metadata::prepare_bulk(cat(), move));
  move["args"]["branch_to"] = Json::array({"Other"});
  EXPECT_EQ(take(metadata::plan_bulk(cat(), move, {}))[0]["outcome"], "change");
  EXPECT_EQ(run(move)["rows"][0]["outcome"], "changed");
  auto after = doc()["asset"]["metadata"]["categories"];
  ASSERT_EQ(after.size(), 3u);
  EXPECT_EQ(after[0]["path"], Json::array({"Other", "A/B"}));
  EXPECT_EQ(after[1]["path"], Json::array({"Sci-fi old"}));
  EXPECT_EQ(after[2]["path"], Json::array({"Other"}));
  EXPECT_EQ(run(move)["rows"][0]["outcome"], "skipped");
  metadata::Service service(cat());
  Json def = {{"name", "Active"}, {"scopes", {"asset"}}, {"type", "boolean"}};
  auto field = take(service.execute({"field", "define", {}, {{"value", def}}, {}, {}}))["object"]["id"].get<std::string>();
  action("field.set", {{"field", field}, {"value", true}});
  EXPECT_EQ(take(reader.manager_values()).fields.at(field).values.active, 1);
  EXPECT_EQ(take(reader.manager_assets({Kind::definitions, {field}})).active, ids);
  auto before = hash(w.zip());
  take(service.execute({"field", "undefine", field, Json::object(), {}, {}}));
  take(cat().indexer().rebuild());
  EXPECT_EQ(hash(w.zip()), before);
  EXPECT_TRUE(take(service.execute({"field", "list", {}, Json::object(), {}, {}}))["items"].empty());
}

TEST_F(MetadataBulk, ActionsQueryAndPropagation) {
  RecordProperty("req", "K-64");
  open();
  enqueue({{"action", "tag.add"}, {"args", {{"value", "A"}}}, {"query", catalog::query::parse("").value()}});
  auto other = take(cat().create(repository::CreateRequest{})).change.ref;
  auto first = execute();
  EXPECT_EQ(Json::parse(first.result_json.value()).at("rows").size(), 1u);
  EXPECT_EQ(take(repo().snapshot(other)).revision(), 1u);
  EXPECT_EQ(take(take(catalog::query::Service::open(cat().library())).count(take(catalog::query::parse("tag:A"))))
                .at("count"),
            1);
  EXPECT_EQ(action("tag.add", {{"value", "A"}})["outcome"], "no_op");
  action("tag.remove", {{"value", "A"}});
  action("tag.replace", {{"value", {"a", "b"}}});
  action("category.add", {{"value", {"a", "b"}}});
  action("category.remove", {{"value", {"a", "b"}}});
  action("category.replace", {{"value", Json::array({Json::array({"X"})})}});
  action("meta.set", {{"field", "title"}, {"value", "Edited"}});
  action("meta.clear", {{"field", "title"}});
  auto def = Json{{"name", "One"}, {"type", "boolean"}, {"scopes", {"asset"}}};
  metadata::Service service(cat());
  std::string f = take(service.execute({"field", "define", "", {{"value", def}}, {}, {}}))["object"]["id"];
  action("field.set", {{"field", f}, {"value", false}});
  action("field.clear", {{"field", f}});
  def["name"] = "Two";
  take(service.execute({"field", "update", f, {{"value", def}}, {}, {}}));
  enqueue({{"action", "field.propagate"}, {"args", {{"field", f}}}, {"ids", {id, other.asset_id}}});
  def["name"] = "Three";
  take(service.execute({"field", "update", f, {{"value", def}}, {}, {}}));
  auto result = Json::parse(execute().result_json.value());
  EXPECT_EQ(result["rows"][1]["outcome"], "no_op");
  EXPECT_EQ(doc()["field_definitions"][0]["name"], "Two");
  verify();
}
TEST_F(MetadataBulk, PartialAndConflict) {
  RecordProperty("req", "K-64");
  open([&](std::string_view phase, size_t n) {
    if (phase == "snapshot" && n == 0)
      take(metadata::Service(cat()).execute({"meta", "set", id, {{"field", "title"}, {"value", "Other"}}, {}, {}}));
  });
  auto trash = take(cat().create(repository::CreateRequest{})).change.ref;
  take(cat().trash(trash));
  auto newer = take(cat().create(repository::CreateRequest{})).change.ref;
  auto d = Json::parse(take(repo().snapshot(newer)).manifest_text());
  d["format"]["version"]["minor"] = 1;
  zip_test::Entry member;
  member.name = "manifest.json";
  member.data = d.dump();
  auto a = zip_test::build({member});
  write(asset_path(w.root, newer.asset_id),
        std::string_view(reinterpret_cast<const char*>(a.bytes.data()), a.bytes.size()));
  auto ok = take(cat().create(repository::CreateRequest{})).change.ref;
  auto result = run({{"action", "meta.set"},
                     {"args", {{"field", "title"}, {"value", "Mine"}}},
                     {"ids", {id, trash.asset_id, newer.asset_id, Uuid::v4().to_string(), ok.asset_id}}});
  EXPECT_EQ(result["outcome"], "completed_with_errors") << result;
  auto rows = result.at("rows");
  EXPECT_EQ(rows[0]["outcome"], "conflict");
  EXPECT_EQ(rows[1]["message_id"], "am.metadata.in_trash");
  EXPECT_EQ(rows[2]["message_id"], "am.repo.write_unsupported_version");
  EXPECT_EQ(rows[3]["message_id"], "am.repo.not_found");
  EXPECT_EQ(rows[4]["outcome"], "changed");
  EXPECT_EQ(doc()["asset"]["metadata"]["title"], "Other");
}
class WindowEdit : public MetadataBulk {
 protected:
  std::string library;
  void SetUp() override {
    open();
    library = cat().library().config().library_id;
    owner.reset();
  }
  application::WindowBulk edit(std::string second = "tag.add") {
    application::WindowBulk request;
    request.ids = {id};
    request.action = "tag.add";
    request.args = {{"value", "One"}};
    auto& other = request.additional.emplace_back();
    other.action = std::move(second);
    other.args = {{"value", "Two"}};
    return request;
  }
  Result<application::BulkResult> start(application::WindowBulk request, std::stop_token stop = {},
                                        std::stop_token cancel = {}, std::function<void(size_t, size_t, const std::string&)> progress = {}) {
    application::WindowOwner::Options options;
    options.storage = writable();
    options.jobs.bulk_step = [&](const metadata::BulkStep& step) {
      if (progress && !step.completed) progress(step.index, step.total, step.asset);
    };
    application::WindowOwner window(w.root, library, std::move(options));
    return application::run_bulk(window, std::move(request), stop, cancel);
  }
  Json tags() {
    open();
    auto result = doc()["asset"]["metadata"].value("tags", Json::array());
    owner.reset();
    return result;
  }
  bool has(const Json& list, const char* tag) { return std::find(list.begin(), list.end(), tag) != list.end(); }
  size_t jobs() {
    open();
    auto n = take(owner->store().list()).size();
    owner.reset();
    return n;
  }
};
TEST_F(WindowEdit, RetryOnlyFailedPartsAfterReopen) {
  RecordProperty("req", "K-64|ADR-0054");
  open();
  auto request = edit();
  request.additional.emplace_back().action = "tag.add";
  request.additional.back().args = {{"value", "Three"}};
  auto second = take(cat().create(repository::CreateRequest{})).change.ref;
  auto third = take(cat().create(repository::CreateRequest{})).change.ref;
  request.ids.clear();
  request.skipped = {id, second.asset_id, third.asset_id};
  request.owners = { {id} };
  request.additional[0].owners = { {second.asset_id} };
  request.additional[1].owners = { {third.asset_id} };
  owner.reset();
  auto before = take(start(request));
  ASSERT_EQ(before.jobs.size(), 3u);
  open();
  auto records = take(owner->store().list());
  ASSERT_EQ(records.size(), 3u);
  auto retry = take(application::retry_bulk({&records[2], &records[0], &records[1]}, library));
  EXPECT_EQ(retry.retry_of, before.jobs.front());
  EXPECT_EQ(retry.ids.size(), 3u);
  owner.reset();
  std::stop_source stop;
  auto paused = take(start(retry, stop.get_token(), {}, [&](auto, auto, auto) { stop.request_stop(); }));
  EXPECT_FALSE(start(retry));
  auto pending = take(application::pending_bulk(w.root, library));
  ASSERT_FALSE(pending.job.empty());
  EXPECT_EQ(take(start(pending)).state, "succeeded");
  open();
  for (size_t i = 0; i < 3; ++i) {
    const auto record = take(owner->store().get(paused.jobs.at(i))).value();
    auto data = Json::parse(record.params_json);
    EXPECT_EQ(data.at("window_retry_of"), before.jobs[i]);
    EXPECT_NE(data.at("window_group"), Json::parse(records[i].params_json).at("window_group"));
    auto snap = take(repo().snapshot({library, request.skipped[i]}));
    EXPECT_EQ(snap.revision(), 2u);
    EXPECT_EQ(snap.manifest().known().at("asset").at("metadata").at("tags"),
              Json::array({data.at("args").at("value")}));
    take(owner->store().remove(record.job_id));
  }
  owner.reset();
  EXPECT_EQ(take(start(retry)).state, "succeeded");
}

TEST_F(WindowEdit, RetrySkipsSuccessfulFieldAndLegacyOwnerGuesses) {
  RecordProperty("req", "K-64|ADR-0044");
  auto request = edit("tag.replace");
  request.additional.front().args = {{"value", "Missing"}, {"to", "Two"}};
  auto result = take(start(request));
  ASSERT_EQ(result.rows.size(), 2u);
  EXPECT_EQ(result.rows[0]["outcome"], "changed");
  EXPECT_EQ(result.rows[1]["outcome"], "skipped");
  open();
  auto records = take(owner->store().list());
  ASSERT_EQ(records.size(), 2u);
  auto params = Json::parse(records[1].params_json);
  params.erase("window_order");
  params["window_skipped"] = {Uuid::v4().to_string()};
  records[1].params_json = params.dump();
  auto retry = take(application::retry_bulk({&records[0], &records[1]}, library));
  EXPECT_EQ(retry.retry_of, records[1].job_id);
  EXPECT_TRUE(retry.additional.empty());
  EXPECT_EQ(retry.ids, std::vector<std::string>{id});
  params.erase("window_library");
  records[1].params_json = params.dump();
  EXPECT_FALSE(application::retry_bulk({&records[1]}, library));
}

TEST_F(WindowEdit, RetryValidatesAllFieldsBeforeEnqueue) {
  RecordProperty("req", "K-64|ADR-0044");
  open();
  Json def = {{"name", "Flag"}, {"scopes", {"asset"}}, {"type", "boolean"}};
  std::string field = take(metadata::Service(cat()).execute({"field", "define", {}, {{"value", def}}, {}, {}}))["object"]["id"];
  auto request = edit("field.set");
  request.additional.front().args = {{"field", field}, {"value", true}};
  request.skipped = {id};
  request.ids.clear();
  owner.reset();
  take(start(request));
  open();
  auto records = take(owner->store().list());
  ASSERT_EQ(records.size(), 2u);
  auto retry = take(application::retry_bulk({&records.front(), &records.back()}, library));
  EXPECT_FALSE(retry.missing_definition);
  auto old = Json::parse(records.back().params_json);
  old.erase("window_definitions");
  records.back().params_json = old.dump();
  EXPECT_TRUE(take(application::retry_bulk({&records.back()}, library)).missing_definition);
  take(metadata::Service(cat()).execute({"field", "undefine", field, Json::object(), {}, {}}));
  owner.reset();
  const auto before = hash(w.zip());
  auto result = start(retry);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.bulk.field_removed");
  EXPECT_EQ(result.error().ctx.detail, "Flag");
  EXPECT_EQ(hash(w.zip()), before);
  EXPECT_EQ(jobs(), 2u);
}

TEST_F(WindowEdit, RetryPreservesFrozenSuggestions) {
  RecordProperty("req", "K-63|K-64");
  open();
  suggest(1, standard("title"), "Original");
  owner.reset();
  auto request = edit();
  request.additional.clear();
  request.action = "suggestion.confirm";
  request.args = Json::object();
  auto failed = take(start(request, {}, {}, [&](auto, auto, auto) {
    fs::rename(w.zip(), w.work / "held.zip");
  }));
  fs::create_directories(w.zip().parent_path());
  fs::rename(w.work / "held.zip", w.zip());
  open();
  suggest(2, standard("description"), "Later");
  auto source = take(owner->store().get(failed.jobs.at(0))).value();
  auto retry = take(application::retry_bulk({&source}, library));
  ASSERT_EQ(retry.ids.size(), 1u);
  owner.reset();
  auto result = take(start(retry));
  ASSERT_EQ(result.rows.size(), 1u);
  EXPECT_EQ(result.rows.front().at("suggestion_id"), 1);
  open();
  EXPECT_EQ(doc()["asset"]["metadata"]["title"], "Original");
  EXPECT_FALSE(doc()["asset"]["metadata"].contains("description"));
}

TEST_F(WindowEdit, OneOwnerServesEveryField) {
  RecordProperty("req", "K-64|K-123");
  int fields = 0;
  auto result = take(start(edit(), {}, {}, [&](size_t, size_t, const std::string&) {
    ++fields;
    // The library stays owned between fields.
    auto other = application::JobService::open(w.root, {}, writable());
    ASSERT_FALSE(other);
    EXPECT_EQ(other.error().message_id, "am.library.locked");
  }));
  EXPECT_EQ(fields, 2);
  EXPECT_EQ(result.state, "succeeded");
  EXPECT_TRUE(result.remaining.empty());
  ASSERT_EQ(result.rows.size(), 1u);
  EXPECT_EQ(result.rows[0]["outcome"], "changed");
  const auto now = tags();
  EXPECT_TRUE(has(now, "One") && has(now, "Two")) << now;
}
TEST_F(WindowEdit, InvalidLaterFieldWritesNothing) {
  RecordProperty("req", "K-64");
  const auto before = hash(w.zip());
  const auto queued = jobs();
  EXPECT_FALSE(start(edit("tag.unknown")));
  EXPECT_EQ(hash(w.zip()), before);
  EXPECT_EQ(jobs(), queued);
}
TEST_F(WindowEdit, RestartContinuesTheWaitingFields) {
  RecordProperty("req", "K-64|K-68");
  std::stop_source stop;
  auto stopped = take(start(edit(), stop.get_token(), {}, [&](size_t, size_t, const std::string&) { stop.request_stop(); }));
  EXPECT_EQ(stopped.remaining, std::vector<std::string>{id});
  auto pending = take(application::pending_bulk(w.root, library));
  ASSERT_FALSE(pending.job.empty());
  auto result = take(start(pending));
  EXPECT_EQ(result.state, "succeeded");
  const auto now = tags();
  EXPECT_TRUE(has(now, "One") && has(now, "Two")) << now;
  EXPECT_TRUE(take(application::pending_bulk(w.root, library)).job.empty());
}
TEST_F(WindowEdit, FailedLaterFieldKeepsEarlierResults) {
  RecordProperty("req", "K-64|K-68");
  bool broken = false;
  auto result = take(start(edit(), {}, {}, [&](size_t, size_t, const std::string&) {
    if (std::exchange(broken, true)) return;
    sqlite3* db = nullptr;
    ASSERT_EQ(sqlite3_open((w.root / ".am/state.sqlite").string().c_str(), &db), SQLITE_OK);
    sqlite3_busy_timeout(db, 5000);
    EXPECT_EQ(sqlite3_exec(db, "UPDATE jobs SET params_json=json_set(params_json,'$.action','tag.unknown') "
                               "WHERE state='queued' AND type='metadata.bulk'", nullptr, nullptr, nullptr), SQLITE_OK);
    EXPECT_EQ(sqlite3_changes(db), 1);
    sqlite3_close(db);
  }));
  EXPECT_EQ(result.state, "failed");
  EXPECT_EQ(result.message_id, "am.metadata.invalid_argument");
  EXPECT_EQ(result.remaining, std::vector<std::string>{id});
  ASSERT_EQ(result.rows.size(), 1u);
  EXPECT_EQ(result.rows[0]["outcome"], "changed");
  EXPECT_TRUE(has(tags(), "One"));
  // Cancel clears a failed field as well.
  std::stop_source cancel;
  cancel.request_stop();
  auto pending = take(application::pending_bulk(w.root, library));
  EXPECT_EQ(take(start(pending, cancel.get_token(), cancel.get_token())).state, "cancelled");
  EXPECT_TRUE(take(application::pending_bulk(w.root, library)).job.empty());
}
TEST_F(WindowEdit, SuggestionsAndTagsShareOneEdit) {
  RecordProperty("req", "K-63|K-64");
  open();
  suggest(1, standard("description"), "Suggested text");
  owner.reset();
  auto request = edit("suggestion.confirm");
  request.additional.front().args = Json::object();
  auto result = take(start(request));
  EXPECT_EQ(result.state, "succeeded");
  open();
  const auto metadata = doc()["asset"]["metadata"];
  EXPECT_EQ(metadata["description"], "Suggested text") << result.rows;
  EXPECT_TRUE(has(metadata["tags"], "One"));
}
TEST_F(MetadataBulk, CancelBetweenAssets) {
  RecordProperty("req", "K-64");
  open([&](std::string_view p, size_t n) {
    if (p == "checkpoint" && n == 0) take(owner->control("cancel", job));
  });
  auto other = take(cat().create(repository::CreateRequest{})).change.ref;
  enqueue({{"action", "tag.add"}, {"args", {{"value", "A"}}}, {"ids", {id, other.asset_id}}});
  auto rec = execute();
  EXPECT_EQ(rec.state, contracts::JobState::cancelled);
  EXPECT_EQ(Json::parse(rec.result_json.value())["checkpoint"]["rows"].size(), 1u);
  EXPECT_EQ(take(repo().snapshot(other)).revision(), 1u);
}
TEST_F(MetadataBulk, MetadataEditPauseInVerificationReusesPendingOperation) {
  RecordProperty("req", "K-64|ADR-0035");
  open();
  enqueue({{"action", "tag.add"}, {"args", {{"value", "Pending"}}}});
  std::string operation;
  {
    repository::RepositoryOptions options;
    bool called = false;
    options.test_hooks.edit_checkpoint = [&](const auto&, std::uint64_t done) -> Result<void> {
      if (done && !called) {
        called = true;
        take(owner->control("pause", job));
      }
      return {};
    };
    am::test::ScopedRepositoryCallbacks callbacks(cat().library(), std::move(options));
    auto rec = execute();
    ASSERT_TRUE(called);
    ASSERT_EQ(rec.state, contracts::JobState::paused) << rec.error_json.value_or("");
    auto cp = Json::parse(rec.result_json.value()).at("checkpoint");
    EXPECT_EQ(cp.at("next"), 0);
    EXPECT_TRUE(cp.at("rows").empty());
    EXPECT_FALSE(cp.at("pending").contains("post_commit"));
    operation = cp.at("pending").at("op_id").get<std::string>();
    EXPECT_EQ(take(repo().snapshot(w.asset.ref)).revision(), 1u);
    EXPECT_TRUE(fs::is_empty(w.root / ".am/.am-tmp"));
  }
  take(owner->control("resume", job));
  auto rec = execute();
  ASSERT_EQ(rec.state, contracts::JobState::succeeded) << rec.error_json.value_or("");
  auto result = Json::parse(rec.result_json.value());
  ASSERT_EQ(result.at("rows").size(), 1u);
  EXPECT_EQ(result.at("rows")[0]["outcome"], "changed");
  EXPECT_EQ(doc()["history"]["entries"].back()["operation_id"], operation);
  EXPECT_EQ(take(repo().snapshot(w.asset.ref)).revision(), 2u);
  verify();
}
TEST_F(MetadataBulk, MetadataEditCancelConfirmLeavesPlanUncommitted) {
  RecordProperty("req", "K-63|K-64|ADR-0035");
  open();
  suggest(1, standard("tags"), {"Pending"});
  enqueue({{"action", "suggestion.confirm"}, {"suggestion_ids", Json::array({1})}});
  repository::RepositoryOptions options;
  bool called = false;
  options.test_hooks.edit_checkpoint = [&](const auto&, std::uint64_t done) -> Result<void> {
    if (done && !called) {
      called = true;
      take(owner->control("cancel", job));
    }
    return {};
  };
  am::test::ScopedRepositoryCallbacks callbacks(cat().library(), std::move(options));
  const auto rec = execute();
  ASSERT_TRUE(called);
  ASSERT_EQ(rec.state, contracts::JobState::cancelled);
  const auto cp = Json::parse(rec.result_json.value()).at("checkpoint");
  EXPECT_EQ(cp.at("next"), 0);
  EXPECT_TRUE(cp.at("rows").empty());
  EXPECT_TRUE(cp.at("pending").contains("op_id"));
  EXPECT_TRUE(cp.at("pending").contains("plan"));
  EXPECT_FALSE(cp.at("pending").contains("post_commit"));
  EXPECT_EQ(take(repo().snapshot(w.asset.ref)).revision(), 1u);
  EXPECT_EQ(take(metadata::suggestions(cat(), id))["items"].size(), 1u);
  EXPECT_TRUE(fs::is_empty(w.root / ".am/.am-tmp"));
}
TEST_F(MetadataBulk, MetadataEditCancellationAfterReplacementKeepsRow) {
  RecordProperty("req", "K-64|ADR-0035");
  open([&](std::string_view point, size_t) {
    if (point == "committed") take(owner->control("cancel", job));
  });
  enqueue({{"action", "tag.add"}, {"args", {{"value", "Committed"}}}});
  auto rec = execute();
  auto result = Json::parse(rec.result_json.value());
  auto cp = result.contains("checkpoint") ? result.at("checkpoint") : result;
  EXPECT_EQ(cp.at("next"), 1);
  ASSERT_EQ(cp.at("rows").size(), 1u);
  EXPECT_EQ(cp.at("rows")[0]["outcome"], "changed");
  EXPECT_FALSE(cp.contains("pending"));
  EXPECT_EQ(take(repo().snapshot(w.asset.ref)).revision(), 2u);
}
TEST_F(MetadataBulk, TrashRestoreAndConfirmedPurge) {
  RecordProperty("req", "K-65");
  open();
  EXPECT_EQ(action("trash", Json::object())["outcome"], "changed");
  EXPECT_EQ(action("restore", Json::object())["outcome"], "changed");
  action("trash", Json::object());
  EXPECT_FALSE(metadata::prepare_bulk(cat(), {{"action", "purge"}, {"ids", {id}}}));
  EXPECT_TRUE(take(repo().snapshot(w.asset.ref, true)).in_trash());
  EXPECT_EQ(run({{"action", "purge"}, {"yes", true}})["rows"][0]["outcome"], "changed");
  EXPECT_FALSE(repo().snapshot(w.asset.ref, true));
}
TEST_F(MetadataBulk, GroupedConfirmAndDrop) {
  RecordProperty("req", "K-63");
  open();
  suggest(1, standard("tags"), {"PETG", "PETG"});
  suggest(2, standard("tags"), {"petg"});
  suggest(3, standard("title"), "Title");
  auto r = review("confirm", {1, 2});
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0]["revision"], 2) << r;
  EXPECT_EQ(r[1]["revision"], 2);
  EXPECT_FALSE(r[1]["warnings"].empty());
  verify();
  EXPECT_EQ(take(metadata::suggestions(cat(), id))["items"].size(), 1u);
  auto c = doc()["asset"]["metadata"]["claims"][0];
  EXPECT_EQ(c["method"], "content_analysis");
  EXPECT_EQ(c["evidence"][0]["note"], "test");
  EXPECT_EQ(c["confidence"], "0.7");
  EXPECT_FALSE(c.contains("value"));
  suggest(4, standard("tags"), {"PETG"});
  EXPECT_EQ(take(metadata::suggestions(cat(), id))["items"][1]["applied"], true);
  EXPECT_EQ(review("confirm", {4})[0]["outcome"], "no_op");
  EXPECT_EQ(review("confirm", {3})[0]["outcome"], "changed");
  verify();
  auto clear = metadata::Request{"meta", "clear", id, {{"field", "title"}}, {}, {}};
  metadata::Service editor(cat());
  auto blocked = editor.execute(clear);
  ASSERT_FALSE(blocked);
  EXPECT_EQ(blocked.error().message_id, "am.metadata.value_referenced");
  clear.drop_supporting_claims = true;
  take(editor.execute(clear));
  verify();
  EXPECT_EQ(doc()["history"]["entries"].back()["changes"][0]["kind"], "claim_remove");
  action("tag.replace", {{"value", Json::array()}});
  EXPECT_EQ(doc()["asset"]["metadata"]["tags"], Json::array());
  verify();
}
TEST_F(MetadataBulk, RejectDismissAndCustom) {
  RecordProperty("req", "K-63|K-66");
  open();
  suggest(1, standard("title"), "Rejected", "key");
  auto before = bytes(w.zip());
  EXPECT_EQ(review("dismiss", {1})[0]["outcome"], "changed");
  EXPECT_EQ(bytes(w.zip()), before);
  take(cat().indexer().rebuild());
  suggest(2, standard("title"), "Rejected", "key");
  EXPECT_EQ(take(metadata::suggestions(cat(), id))["items"][0]["state"], "dismissed");
  EXPECT_EQ(review("reject", {2})[0]["revision"], 2);
  verify();
  auto c = doc()["asset"]["metadata"]["claims"][0];
  EXPECT_EQ(c["relation"], "rejected");
  EXPECT_TRUE(c["review"].contains("at"));
  EXPECT_EQ(review("reject", {2})[0]["outcome"], "no_op");
  action("meta.set", {{"field", "title"}, {"value", "Allowed"}});
  auto def = Json{{"name", "Flag"}, {"type", "boolean"}, {"scopes", {"asset"}}};
  std::string field =
      take(metadata::Service(cat()).execute({"field", "define", "", {{"value", def}}, {}, {}}))["object"]["id"];
  suggest(3, {{"kind", "custom"}, {"field_id", field}}, {{"value", false}});
  auto r = review("confirm", {3});
  EXPECT_EQ(r[0]["outcome"], "changed") << r;
  EXPECT_EQ(doc()["asset"]["metadata"]["custom_values"][0]["value"], false);
  verify();
}
TEST_F(MetadataBulk, UnitsAndReplacementSupport) {
  RecordProperty("req", "K-63");
  open();
  auto def = Json{{"name", "Length"}, {"type", "decimal"}, {"dimension", "length"}, {"scopes", {"asset"}}};
  std::string field =
      take(metadata::Service(cat()).execute({"field", "define", "", {{"value", def}}, {}, {}}))["object"]["id"];
  Json target = {{"kind", "custom"}, {"field_id", field}};
  suggest(1, target, {{"value", "2"}});
  EXPECT_EQ(review("confirm", {1})[0]["message_id"], "am.suggestion.unit_required");
  suggest(2, target, {{"value", "2"}, {"unit", "mm"}});
  auto rejected = review("reject", {2});
  ASSERT_EQ(rejected[0]["outcome"], "changed") << rejected;
  EXPECT_EQ(doc()["asset"]["metadata"]["claims"][0]["unit"], "mm");
  verify();
  EXPECT_EQ(review("confirm", {2})[0]["outcome"], "changed");
  verify();
  suggest(3, target, {{"value", "4"}, {"unit", "mm"}});
  EXPECT_EQ(review("confirm", {3})[0]["message_id"], "am.metadata.value_referenced");
  auto result = run({{"action", "suggestion.confirm"}, {"suggestion_ids", {3}}, {"drop_supporting_claims", true}});
  EXPECT_EQ(result["rows"][0]["outcome"], "changed") << result;
  auto m = doc()["asset"]["metadata"];
  EXPECT_EQ(m["custom_values"][0]["value"], "4");
  EXPECT_EQ(m["claims"].size(), 2u);
  EXPECT_EQ(m["claims"][1]["relation"], "supports_selected");
  verify();
}

TEST_F(MetadataBulk, AlternativeAndArrayReferences) {
  RecordProperty("req", "K-63|K-64");
  open();
  repository::ChangeRequest change;
  change.ref = w.asset.ref;
  change.expected_rev = 1;
  change.ops.emplace_back(repository::AddClaim{Json{{"id", Uuid::v4().to_string()},
                                                    {"target", standard("title")},
                                                    {"value", "Alternative"},
                                                    {"relation", "alternative"},
                                                    {"method", "unknown"},
                                                    {"created_at", "2026-12-21T00:00:00Z"}}});
  take(cat().change(change));
  action("meta.set", {{"field", "title"}, {"value", "Edited"}});
  auto stale = cat().change(change);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.repo.revision_conflict");
  suggest(1, standard("links"), Json::array({Json{{"rel", "source"}, {"url", "https://example.org/"}}}));
  suggest(2, standard("categories"), Json::array({Json{{"path", {"A", "B"}}}}));
  suggest(3, standard("authors"), Json::array({Json{{"name", "Alice"}}}));
  take(index().exec(R"sql(UPDATE suggestions SET basis='{"method":"bad","evidence":[{"file_id":"missing"}]}')sql"));
  auto result = review("confirm", {1, 2, 3});
  ASSERT_EQ(result[0]["outcome"], "changed") << result;
  auto claims = doc()["asset"]["metadata"]["claims"];
  EXPECT_EQ(claims.back()["method"], "unknown");
  EXPECT_FALSE(claims.back().contains("evidence"));
  action("meta.clear", {{"field", "links"}});
  EXPECT_EQ(doc()["asset"]["metadata"]["links"], Json::array());
  action("category.remove", {{"value", {"A", "B"}}});
  EXPECT_EQ(doc()["asset"]["metadata"]["categories"], Json::array());
  verify();
}

TEST_F(MetadataBulk, ImportedFieldIsRegisteredOnConfirm) {
  RecordProperty("req", "K-63|K-66");
  open();
  auto field = "user:" + Uuid::v4().to_string();
  repository::ChangeRequest edit;
  edit.ref = w.asset.ref;
  edit.expected_rev = 1;
  edit.ops.emplace_back(repository::SetFieldDefinition{
      Json{{"id", field}, {"name", "Flag"}, {"scopes", {"asset"}}, {"schema_revision", 1}, {"type", "boolean"}}});
  take(cat().change(edit));
  suggest(1, {{"kind", "custom"}, {"field_id", field}}, {{"value", true}});
  EXPECT_EQ(review("confirm", {1})[0]["outcome"], "changed");
  auto fields = take(metadata::Service(cat()).execute({"field", "list", "", Json::object(), {}, {}}));
  ASSERT_EQ(fields["items"].size(), 1u);
  EXPECT_EQ(fields["items"][0]["id"], field);
  verify();
}

TEST_F(MetadataBulk, ConcurrentDismissInvalidatesOpenSelection) {
  RecordProperty("req", "K-63");
  open();
  suggest(1, standard("title"), "Proposed");
  enqueue({{"action", "suggestion.confirm"}, {"all", true}});
  auto earlier = job;
  EXPECT_EQ(review("dismiss", {1})[0]["outcome"], "changed");
  job = earlier;
  auto result = Json::parse(execute().result_json.value());
  EXPECT_EQ(result["rows"][0]["message_id"], "am.suggestion.changed");
  EXPECT_EQ(doc()["asset"]["revision"], 1);
  EXPECT_EQ(review("confirm", {1})[0]["outcome"], "changed");
  EXPECT_TRUE(take(metadata::dismissed(cat(), id, "1", "basis")));
  verify();
}

TEST_F(MetadataBulk, ChangedMissingUnsupportedAndAmbiguous) {
  RecordProperty("req", "K-63");
  open();
  suggest(1, standard("title"), "A");
  suggest(2, standard("title"), "B");
  auto r = review("confirm", {1, 2});
  EXPECT_EQ(r[0]["outcome"], "conflict");
  EXPECT_EQ(r[1]["outcome"], "conflict");
  suggest(3, standard("publisher"), "unsupported");
  enqueue({{"action", "suggestion.confirm"}, {"all", true}});
  take(index().exec("UPDATE suggestions SET handler='other' WHERE id=1; DELETE FROM suggestions WHERE id=2"));
  r = Json::parse(execute().result_json.value()).at("rows");
  EXPECT_EQ(r[0]["message_id"], "am.suggestion.changed");
  EXPECT_EQ(r[1]["message_id"], "am.suggestion.not_found");
  EXPECT_EQ(r[2]["message_id"], "am.suggestion.unsupported_target");
  EXPECT_EQ(doc()["asset"]["revision"], 1);
}
}  // namespace
