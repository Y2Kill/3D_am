#include <gtest/gtest.h>

#include <algorithm>
#include <barrier>
#include <fstream>
#include <future>

#include "../support/scratch.hpp"
#include "am/foundation/uuid.hpp"
#include "am/application/edit_draft.hpp"
#include "am/application/user_config.hpp"
#include "am/services/metadata/service.hpp"
#include "am/services/catalog/query.hpp"
#include "zip_builder.hpp"

namespace {
using namespace am;
using Json = metadata::Json;
namespace fs = std::filesystem;

template <class T>
T checked(Result<T> result) {
  if (!result) throw std::runtime_error(to_log_string(result.error()));
  return std::move(result).value();
}

class MetadataService : public ::testing::Test {
 protected:
  const fs::path root = test_scratch::directory(AM_LIBRARY_TEST_ROOT) / Uuid::v4().to_string();
  std::optional<catalog::Catalog> catalog;
  std::optional<metadata::Service> service;
  repository::AssetRef ref;

  void SetUp() override {
    RecordProperty("req", "K-15|K-66");
    checked(library::Library::init(root));
    library::OpenOptions options;
    options.application_version = "metadata-unit-test";
    options.capabilities.emplace();
    options.capabilities->mode = repository::StorageMode::full;
    catalog.emplace(checked(catalog::Catalog::open(root, options)));
    service.emplace(*catalog);
    ref = checked(catalog->create(repository::CreateRequest{})).change.ref;
  }
  metadata::Request request(const char* group, const char* action, Json args) const {
    return {group, action, ref.asset_id, std::move(args), {}, {}};
  }
  metadata::Request tag(const char* action, Json value) const {
    return request("tag", action, {{"value", std::move(value)}});
  }
  repository::AssetSnapshot snapshot() { return checked(catalog->library().assets().snapshot(ref)); }
  Json manifest() { return Json::parse(snapshot().manifest_text()); }
  fs::path path(bool trash = false) const {
    const auto name = ref.asset_id + ".zip";
    return trash ? root / "trash" / name : root / "assets" / ref.asset_id.substr(ref.asset_id.size() - 2) / name;
  }
  std::string bytes(bool trash = false) const {
    std::ifstream in(path(trash), std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open synthetic asset");
    return {std::istreambuf_iterator<char>(in), {}};
  }
  void replace_fixture(const Json& document) {
    zip_test::Entry member;
    member.name = "manifest.json";
    member.data = document.dump();
    const auto archive = zip_test::build({member});
    // Publish a different file so previously retained handles keep their bytes.
    const auto temporary = root / (Uuid::v4().to_string() + ".zip");
    {
      std::ofstream out(temporary, std::ios::binary);
      out.write(reinterpret_cast<const char*>(archive.bytes.data()),
                static_cast<std::streamsize>(archive.bytes.size()));
      ASSERT_TRUE(out);
    }
    // Unlink the name first so a retained Windows reader can finish with the old file.
    ASSERT_TRUE(fs::remove(path()));
    fs::rename(temporary, path());
  }
  void verify_full() {
    const auto r = checked(catalog->library().assets().verify(ref, repository::VerifyLevel::full));
    ASSERT_FALSE(r.error);
    EXPECT_EQ(r.v1, repository::CheckStatus::passed);
    EXPECT_EQ(r.v2, repository::CheckStatus::passed);
    EXPECT_EQ(r.v3, repository::CheckStatus::passed);
    EXPECT_EQ(r.container_verification, repository::ContainerVerification::full);
  }
  std::vector<db::LogEntry> metadata_log() {
    auto entries = checked(catalog->operation_log().query());
    std::erase_if(entries, [](const db::LogEntry& e) { return !e.code.starts_with("metadata."); });
    return entries;
  }
  static std::string op_id(const Json& result, int expected_version) {
    const auto id = result.at("op_id").get<std::string>();
    const auto parsed = Uuid::parse_canonical(id);
    EXPECT_TRUE(parsed);
    if (parsed) {
      EXPECT_EQ(parsed->version(), expected_version);
    }
    return id;
  }
  static bool has_warning(const Json& result, std::string_view id) {
    const auto& warnings = result.at("warnings");
    return std::any_of(warnings.begin(), warnings.end(),
                       [&](const Json& w) { return w.at("message_id").get_ref<const std::string&>() == id; });
  }
};

TEST_F(MetadataService, SourceDraftRetainsIdentityAndWritesOneRevision) {
  RecordProperty("req", "ADR-0049|ADR-0056");
  application::EditDraft d{{ref.asset_id, 1, snapshot().base().manifest_sha256, {}}, Json::object()};
  const auto add = request("source", "add", {{"kind","channel"},{"name"," Test "}});
  d = checked(application::fold(d, add));
  ASSERT_EQ(d.batch.actions.size(), 1u);
  const auto id = d.batch.actions[0].args.at("source_id").get<std::string>();
  EXPECT_EQ(Uuid::parse_canonical(id).value().version(), 4);
  EXPECT_EQ(checked(application::fold(d, add)).batch.actions.size(), 1u);
  auto set = request("source", "set", {{"source_id",id},{"url","https://example.org"}});
  auto remove = request("source", "remove", {{"source_id",id}});
  d = checked(application::fold(d, set));
  EXPECT_TRUE(checked(application::fold(d, remove)).batch.actions.empty());
  EXPECT_EQ(checked(application::fold(d, remove, 1)).batch.actions.size(), 2u);
  d = checked(application::fold(d, tag("add", "New")));
  application::DraftStore store(root, ref.library_id);
  ASSERT_TRUE(store.save(d));
  auto restored = checked(store.load()).at(0);
  auto row = checked(application::projected(restored)).at("origin").at("sources").front();
  EXPECT_EQ(row.at("id"), id);
  EXPECT_EQ(row.at("name"), "Test");
  EXPECT_EQ(row.at("url"), "https://example.org");
  EXPECT_EQ(snapshot().revision(), 1u);
  std::vector<metadata::Outcome> outcomes;
  EXPECT_EQ(checked(service->apply(restored.batch, outcomes)).at("revision"), 2);
  auto doc = manifest();
  EXPECT_EQ(doc["history"]["entries"].back()["operation"], "session_committed");
  EXPECT_EQ(doc["origin"]["sources"][0]["id"], id);
  verify_full();

  auto base = snapshot();
  metadata::Batch batch{ref.asset_id, 2, base.base().manifest_sha256, {remove}};
  checked(service->execute(request("source","add",{{"kind","site"},{"name","Other"}})));
  auto mixed = batch;
  mixed.actions.push_back(tag("add", "Mixed"));
  EXPECT_FALSE(service->apply(mixed, outcomes));
  EXPECT_EQ(checked(service->apply(batch, outcomes)).at("revision"), 4);
  batch.actions = {set};
  auto conflict = service->apply(batch, outcomes);
  ASSERT_FALSE(conflict);
  EXPECT_EQ(conflict.error().message_id, "am.repo.revision_conflict");
  EXPECT_EQ(outcomes.at(0).state, "conflict");
  auto missing = service->execute(set);
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().message_id, "am.metadata.value_not_found");
  verify_full();
}

TEST_F(MetadataService, SourceConcurrentEditsCompareIdentityAndRespectReadOnly) {
  RecordProperty("req", "ADR-0056|ADR-0025");
  for (const auto* name : {"One", "Two"})
    checked(service->execute(request("source","add",{{"kind","channel"},{"name",name}})));
  auto rows = manifest().at("origin").at("sources");
  auto edit = [&](size_t row, std::string name) {
    return request("source","set",{{"source_id",rows.at(row).at("id")},{"name",name}});
  };
  auto race = [&](metadata::Request left, metadata::Request right, bool same) {
    std::barrier start(2);
    auto worker = [&](metadata::Request op, repository::AssetSnapshot snap) {
      start.arrive_and_wait();
      return service->edit_snapshot(op, std::move(snap));
    };
    auto a = std::async(std::launch::async, worker, left, snapshot());
    auto b = std::async(std::launch::async, worker, right, snapshot());
    auto first = a.get(), second = b.get();
    if (!same) {
      EXPECT_TRUE(first);
      EXPECT_TRUE(second);
    } else {
      ASSERT_NE(bool(first), bool(second));
      EXPECT_EQ((first ? second : first).error().message_id, "am.repo.revision_conflict");
    }
  };
  race(edit(0,"First"), edit(1,"Second"), false);
  EXPECT_EQ(snapshot().revision(), 5u);
  auto remove = request("source","remove",{{"source_id",rows[0].at("id")}});
  auto old = snapshot();
  race(edit(0,"Shared"), edit(0,"Other"), true);
  Json current;
  auto stale = service->edit_snapshot(remove, std::move(old), &current);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.repo.revision_conflict");
  EXPECT_EQ(current["value"]["id"],rows[0]["id"]);
  EXPECT_EQ(current["revision"],6);
  verify_full();
  const auto before = bytes();
  checked(catalog->trash(ref));
  auto trashed = service->execute(remove);
  ASSERT_FALSE(trashed);
  EXPECT_EQ(trashed.error().message_id, "am.metadata.in_trash");
  checked(catalog->restore(ref));
  service.reset();
  catalog.reset();
  library::OpenOptions options;
  options.mode = library::Mode::read_only;
  auto reader = checked(catalog::Catalog::open(root, options));
  auto denied = metadata::Service(reader).execute(remove);
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().code, Errc::read_only);
  EXPECT_EQ(bytes(),before);
}

TEST_F(MetadataService, SourceRemovalChecksFinalDraftReferences) {
  RecordProperty("req","ADR-0056");
  auto doc = manifest();
  const auto id = Uuid::v4().to_string();
  doc["origin"]["sources"] = Json::array({Json{{"kind","old"},{"id",id}}});
  doc["asset"]["metadata"]["title"] = "Title";
  doc["asset"]["metadata"]["claims"] = Json::array({Json{
      {"id",Uuid::v4().to_string()},{"method","directory_inference"},{"created_at",doc["asset"]["created_at"]},
      {"target",{{"kind","standard"},{"field","title"}}},{"relation","supports_selected"},
      {"evidence",Json::array({Json{{"source_id",id}}})}}});
  replace_fixture(doc);
  auto remove = request("source","remove",{{"source_id",id}});
  metadata::Batch batch{ref.asset_id,1,snapshot().base().manifest_sha256,{remove}};
  std::vector<metadata::Outcome> outcomes;
  auto blocked = service->apply(batch, outcomes);
  ASSERT_FALSE(blocked);
  EXPECT_EQ(blocked.error().ctx.detail,"asset:"+ref.asset_id+"/title");
  EXPECT_EQ(outcomes.at(0).state,"needs_decision");
  auto title = request("meta","set",{{"field","title"},{"value","New"}});
  title.drop_supporting_claims = true;
  batch.actions.push_back(title);
  EXPECT_EQ(checked(service->apply(batch,outcomes)).at("revision"),2);
  EXPECT_TRUE(manifest()["origin"]["sources"].empty());
  verify_full();
}

TEST_F(MetadataService, SourceIndexMatchesSyncAndRebuild) {
  RecordProperty("req","ADR-0052|ADR-0056|K-15");
  namespace q = catalog::query;
  checked(catalog->indexer().rebuild());
  auto add = [&](const char* name) {
    checked(service->execute(request("source","add",{{"kind","channel"},{"name",name}})));
  };
  add("OldChannel");
  auto reader = checked(q::Service::open(catalog->library()));
  auto count = [&](const char* term) {
    return checked(reader.count(checked(q::parse(term)))).at("count").get<int>();
  };
  EXPECT_EQ(count("OldChannel"),1);
  EXPECT_EQ(count("source:OldChannel"),1);
  auto id = manifest()["origin"]["sources"][0]["id"];
  checked(service->execute(request("source","set",{{"source_id",id},{"name","NewChannel"}})));
  checked(service->execute(request("source","add",{{"kind","site"},{"url","https://example.org"}})));
  auto indexed = [&] {
    Json result = Json::array();
    auto db = db::Connection::borrow(catalog->library().database(library::DatabaseKind::index));
    auto rows = checked(db.prepare("SELECT source_id,kind,coalesce(name,''),coalesce(url,'') FROM sources "
                                   "ORDER BY source_id"));
    while (checked(rows.step()) == db::Step::row)
      result.push_back({checked(rows.text(0)),checked(rows.text(1)),checked(rows.text(2)),checked(rows.text(3))});
    EXPECT_EQ(count("OldChannel"),0);
    EXPECT_EQ(count("source:oldchannel"),0);
    EXPECT_EQ(count("source:newchannel"),1);
    EXPECT_EQ(count("NewChannel"),1);
    auto facets = checked(reader.facets(checked(q::parse("")),{"source"})).at("facets").at("source");
    EXPECT_EQ(facets,q::Json::array({q::Json{{"value","NewChannel"},{"count",1}}}));
    return result;
  };
  const auto before = indexed();
  ASSERT_EQ(before.size(),2u);
  checked(catalog->sync({true}));
  EXPECT_EQ(indexed(),before);
  checked(catalog->indexer().rebuild());
  EXPECT_EQ(indexed(),before);
  checked(service->execute(request("source","remove",{{"source_id",id}})));
  EXPECT_EQ(count("NewChannel"),0);
  EXPECT_EQ(count("source:newchannel"),0);
  EXPECT_TRUE(checked(reader.facets(checked(q::parse("")),{"source"})).at("facets").at("source").empty());
  auto page = checked(reader.source_hints(1,0));
  ASSERT_EQ(page.rows.size(),1u);
  EXPECT_EQ(page.rows.front().url,"https://example.org");
  EXPECT_TRUE(page.rows.front().name.empty());
  EXPECT_FALSE(page.more);
}

TEST_F(MetadataService, SourceHintsPageCountsSpellingTiesAndCancellation) {
  RecordProperty("req","ADR-0052|ADR-0056");
  namespace q = catalog::query;
  checked(catalog->indexer().rebuild());
  auto create = [&](std::initializer_list<std::string> names) {
    repository::CreateRequest r;
    auto rows = Json::array();
    for (const auto& name : names)
      rows.push_back({{"id",Uuid::v4().to_string()},{"kind","channel"},{"name",name}});
    r.origin = Json{{"sources",rows}};
    return checked(catalog->create(r)).change.ref;
  };
  create({"Straße","STRASSE","STRASSE","Blue","blue"});
  create({"Straße"});
  auto trash = create({"STRASSE","blue","Hidden"});
  checked(catalog->trash(trash));
  auto reader = checked(q::Service::open(catalog->library()));
  auto first = checked(reader.source_hints(1,0));
  EXPECT_TRUE(first.more);
  EXPECT_EQ(first.rows,(std::vector<q::SourceHint>{{"channel","Straße","",2}}));
  q::Execution exec{};
  exec.expected = &first.stamp;
  auto last = checked(reader.source_hints(1,1,exec));
  EXPECT_FALSE(last.more);
  EXPECT_EQ(last.rows,(std::vector<q::SourceHint>{{"channel","Blue","",1}}));
  auto all = checked(reader.all_source_hints(exec));
  EXPECT_EQ(all.stamp, first.stamp);
  EXPECT_EQ(all.rows, (std::vector<q::SourceHint>{first.rows.front(), last.rows.front()}));
  EXPECT_FALSE(all.more);
  EXPECT_TRUE(checked(reader.source_hints(1, 10)).rows.empty());
  EXPECT_FALSE(reader.source_hints(0,0));
  EXPECT_FALSE(reader.source_hints(1,-1));
  checked(catalog->restore(trash));
  auto stale = reader.source_hints(1,1,exec);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id,"am.query.cursor_stale");
  std::stop_source stop;
  auto cancelled = reader.source_hints(1,0,{stop.get_token(),[&]{ stop.request_stop(); }});
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code,Errc::cancelled);
  EXPECT_EQ(checked(reader.source_hints(3,0)).rows.size(),3u);
}

TEST_F(MetadataService, DraftRemoveThenAddAnotherSpelling) {
  RecordProperty("req", "K-15|ADR-0049|ADR-0052");
  application::EditDraft draft{{ref.asset_id, 1, snapshot().base().manifest_sha256, {}},
                               {{"metadata", {{"tags", {"pla"}}}}}};
  auto edit = [&](const char* action, const char* spelling) {
    return request("tag", action, {{"value", spelling}, {"by_key", true}});
  };
  auto removed = checked(application::fold(draft, edit("remove", "pla")));
  auto restored = checked(application::fold(removed, edit("add", "pla")));
  EXPECT_TRUE(restored.batch.actions.empty());
  auto changed = checked(application::fold(removed, edit("add", "PLA")));
  ASSERT_EQ(changed.batch.actions.size(), 2u);
  EXPECT_EQ(checked(application::projected(changed)).at("metadata").at("tags"), Json::array({"PLA"}));
}

TEST_F(MetadataService, DraftFoldAndReopen) {
  RecordProperty("req", "K-15|ADR-0049");
  application::EditDraft d{{ref.asset_id, 1, snapshot().base().manifest_sha256, {}},
                           {{"metadata", {{"tags", {"old"}}, {"title", "A"}}}}};
  auto add = [&](metadata::Request r) { d = checked(application::fold(d, r)); };
  auto title = request("meta", "set", {{"field", "title"}, {"value", "B"}});
  add(tag("remove", "old"));
  add(tag("add", "new"));
  add(title);
  add(tag("add", "old"));
  add(tag("remove", "new"));
  ASSERT_EQ(d.batch.actions.size(), 1u);
  add(request("meta", "clear", {{"field", "title"}}));
  ASSERT_EQ(d.batch.actions.size(), 1u);
  EXPECT_EQ(d.batch.actions[0].action, "clear");
  add(request("meta", "set", {{"field", "title"}, {"value", "A"}}));
  EXPECT_TRUE(d.batch.actions.empty());
  add(tag("add", "new"));
  add(tag("replace", Json::array({"new", "red"})));
  add(tag("remove", "new"));
  add(request("category", "add", {{"value", {"A", "B"}}}));
  add(request("category", "remove", {{"value", {"A", "B"}}}));
  add(request("cover", "set", {{"value", "one"}}));
  add(request("cover", "set", {{"value", "two"}}));
  title.drop_supporting_claims = true;
  add(title);
  ASSERT_EQ(d.batch.actions.size(), 5u);
  auto state = checked(application::projected(d));
  EXPECT_EQ(state.at("metadata").at("tags"), Json::array({"red"}));
  EXPECT_EQ(state.at("primary_preview"), "two");
  const auto profile = root / "profile";
  fs::create_directory(profile);
  ASSERT_TRUE(application::DraftStore(profile, "library").save(d));
  EXPECT_TRUE(checked(application::DraftStore(profile, "other").load()).empty());
  auto rows = checked(application::DraftStore(profile, "library").load());
  ASSERT_EQ(rows.size(), 1u);
  EXPECT_EQ(checked(application::projected(rows.front())), state);
  EXPECT_TRUE(rows.front().batch.actions.back().drop_supporting_claims);
  EXPECT_EQ(rows.front().batch.manifest_sha256, d.batch.manifest_sha256);
  d.batch.actions.clear();
  ASSERT_TRUE(application::DraftStore(profile, "library").save(d));
  EXPECT_TRUE(checked(application::DraftStore(profile, "library").load()).empty());
  application::UserConfig config;
  config.write_changes = "manual";
  auto ui = checked(application::format_config(application::ConfigFile::ui, config));
  application::UserConfig restored;
  EXPECT_EQ(restored.write_changes, "on_leave");
  ASSERT_TRUE(application::parse_config(application::ConfigFile::ui, ui, restored));
  EXPECT_EQ(restored.write_changes, "manual");
}

TEST(UserConfig, LanguageIsOptionalAndIgnoredInSafeMode) {
  RecordProperty("req", "ADR-0048|K-134");
  const auto file = application::ConfigFile::ui;
  application::UserConfig config;
  config.language = "xx-YY";
  const auto encoded = checked(application::format_config(file, config));
  application::UserConfig restored;
  ASSERT_TRUE(application::parse_config(file, encoded, restored));
  EXPECT_EQ(restored.language, "xx-YY");
  ASSERT_TRUE(application::parse_config(file, encoded, restored, true));
  EXPECT_EQ(restored.language, "en");
  const std::string legacy = "version=1\ntheme='light'\nworkspace='Default'\nlibrary_id=''\n";
  for (const auto& ui : {legacy, legacy + "language=''\n"}) {
    restored.language = "xx";
    ASSERT_TRUE(application::parse_config(file, ui, restored));
    EXPECT_EQ(restored.language, "en");
  }
}

TEST_F(MetadataService, DraftAtomicHistoryAndConflict) {
  RecordProperty("req", "K-15|ADR-0049");
  auto title = request("meta", "set", {{"field", "title"}, {"value", "Chair"}});
  metadata::Batch batch{ref.asset_id, 1, snapshot().base().manifest_sha256,
                        {tag("add", "one"), tag("add", "two"), title}};
  std::vector<metadata::Outcome> outcomes;
  auto result = checked(service->apply(batch, outcomes));
  const auto doc = manifest();
  ASSERT_EQ(doc.at("history").at("entries").size(), 2u);
  const auto& entry = doc.at("history").at("entries").back();
  EXPECT_EQ(entry.at("operation"), "metadata_changed");
  EXPECT_EQ(entry.at("operation_id"), result.at("op_id"));
  EXPECT_EQ(entry.at("changes").size(), 3u);
  EXPECT_EQ(doc.at("asset").at("metadata").at("tags"), Json::array({"one", "two"}));
  const auto before = bytes();
  batch.actions.front() = tag("add", "three");
  auto stale = service->apply(batch, outcomes);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.repo.revision_conflict");
  EXPECT_EQ(outcomes.back().state, "conflict");
  EXPECT_EQ(bytes(), before);
  batch.actions.pop_back();
  EXPECT_EQ(checked(service->apply(batch, outcomes)).at("revision"), 3);
  EXPECT_EQ(outcomes.front().state, "applied");
  EXPECT_EQ(outcomes.back().state, "no_op");
  const auto after = bytes();
  EXPECT_TRUE(checked(service->apply(batch, outcomes)).at("no_op").get<bool>());
  EXPECT_EQ(bytes(), after);
  batch.actions.push_back(tag("remove", "one"));
  std::stop_source cancel;
  cancel.request_stop();
  batch.stop = cancel.get_token();
  auto stopped = service->apply(batch, outcomes);
  ASSERT_FALSE(stopped);
  EXPECT_EQ(stopped.error().code, Errc::cancelled);
  EXPECT_EQ(bytes(), after);
  verify_full();
}

TEST_F(MetadataService, DraftCoverReusesPreviewAndRejectsMissingImages) {
  RecordProperty("req", "K-15|ADR-0049");
  repository::AddFiles add;
  add.input = {{"id", Uuid::v4().to_string()}, {"imported_at", "2026-11-12T00:00:00.000Z"},
               {"mode", "strict"}, {"completeness", "complete"}, {"objects", Json::array()}, {"entries", Json::array()}};
  for (const auto* name : {"one.png", "two.jpg", "mesh.obj", "gone.png"}) {
    repository::FileInput file;
    file.path = name;
    file.source = root / name;
    std::ofstream(file.source) << name;
    file.file_id = Uuid::v4().to_string();
    add.files.push_back(file);
  }
  repository::ChangeRequest change;
  change.ref = ref;
  change.expected_rev = 1;
  change.ops.emplace_back(add);
  checked(catalog->change(change));
  change.expected_rev = 2;
  change.ops = {repository::RemoveFile{*add.files.back().file_id}};
  checked(catalog->change(change));
  auto cover = [&](size_t i) { return request("cover", "set", {{"value", *add.files[i].file_id}}); };
  std::vector<metadata::Outcome> outcomes;
  metadata::Batch b{ref.asset_id, 3, snapshot().base().manifest_sha256, {tag("add", "chair"), cover(2)}};
  const auto before = bytes();
  for (auto i : {2, 3}) {
    b.actions.back() = cover(i);
    auto refused = service->apply(b, outcomes);
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().message_id, i == 2 ? "am.metadata.cover_not_image" : "am.metadata.cover_missing");
    EXPECT_EQ(bytes(), before);
  }
  b.actions.back() = cover(0);
  EXPECT_EQ(checked(service->apply(b, outcomes)).at("revision"), 4);
  auto doc = manifest();
  const auto& mixed = doc.at("history").at("entries").back();
  EXPECT_EQ(mixed.at("operation"), "session_committed");
  ASSERT_EQ(mixed.at("changes").size(), 3u);
  EXPECT_EQ(mixed.at("changes").at(1).at("kind"), "preview_add");
  auto primary = doc.at("previews").at("primary_id");
  checked(service->execute(cover(1)));
  checked(service->execute(cover(0)));
  EXPECT_TRUE(checked(service->execute(cover(0))).at("no_op").get<bool>());
  doc = manifest();
  EXPECT_EQ(doc.at("asset").at("revision"), 6);
  EXPECT_EQ(doc.at("previews").at("items").size(), 2u);
  EXPECT_EQ(doc.at("previews").at("primary_id"), primary);
  EXPECT_EQ(doc.at("history").at("entries").back().at("operation"), "previews_changed");
  verify_full();
}

TEST_F(MetadataService, EmptyTagsAndCategoriesRespectRepresentationAndClaims) {
  const auto original = manifest();
  for (bool category : {false, true})
    for (bool claim : {false, true})
      for (int initial : {0, 1, 2}) {
        const auto field = category ? "categories" : "tags";
        const Json argument = category ? Json::array({"Figures", "A/B"}) : Json("PETG");
        const auto item = category ? Json{{"path", argument}} : argument;
        for (const auto* action : {"replace", "remove"}) {
          SCOPED_TRACE(::testing::Message()
                       << field << ", claim=" << claim << ", initial=" << initial << ", " << action);
          auto doc = original;
          auto& m = doc["asset"]["metadata"] = Json::object();
          if (initial) m[field] = initial == 1 ? Json::array() : Json::array({item});
          if (claim)
            m["claims"] = Json::array({Json{{"id", Uuid::v4().to_string()},
                                            {"relation", "supports_selected"},
                                            {"target", {{"kind", "standard"}, {"field", field}}},
                                            {"method", "user_input"},
                                            {"created_at", doc.at("asset").at("created_at")}}});
          replace_fixture(doc);
          const auto before = bytes();
          const auto input = std::string_view(action) == "replace" ? Json::array() : argument;
          auto result = service->execute(request(category ? "category" : "tag", action, {{"value", input}}));
          if (claim && initial == 0) {
            ASSERT_FALSE(result);
            EXPECT_EQ(result.error().message_id,
                      "am.manifest.claim_target_standard");
            EXPECT_EQ(bytes(), before);
            continue;
          }
          ASSERT_TRUE(result) << to_log_string(result.error());
          EXPECT_EQ(result->at("no_op"), initial != 2);
          EXPECT_EQ(result->contains("op_id"), initial == 2);
          EXPECT_EQ(result->at("revision"), initial == 2 ? 2 : 1);
          const auto updated = manifest();
          EXPECT_EQ(updated.at("asset").at("metadata").contains(field), initial == 1 || claim);
          if (initial == 1 || claim) {
            EXPECT_EQ(updated.at("asset").at("metadata").at(field), Json::array());
          }
          if (initial != 2) {
            EXPECT_EQ(bytes(), before);
          }
          verify_full();
        }
      }
}

TEST_F(MetadataService, SameRevisionHashMismatchRetriesFromReplacement) {
  auto retained = snapshot();
  auto explicit_snapshot = snapshot();
  const auto old_hash = retained.base().manifest_sha256;
  auto replacement = manifest();
  replacement["asset"]["metadata"]["tags"] = {"other"};
  replace_fixture(replacement);
  const auto after_replacement = bytes();
  auto add = tag("add", "mine");
  add.expected_rev = 1;
  add.expected_manifest_sha256 = old_hash;
  Json current;
  auto refused = service->edit_snapshot(add, std::move(explicit_snapshot), &current);
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().message_id, "am.repo.revision_conflict");
  EXPECT_EQ(current.at("revision"), 1);
  EXPECT_EQ(current.at("manifest_sha256"), snapshot().base().manifest_sha256);
  EXPECT_EQ(current.at("value"), Json::array({"other"}));
  EXPECT_EQ(bytes(), after_replacement);
  auto result = checked(service->edit_snapshot(tag("add", "mine"), std::move(retained)));
  EXPECT_EQ(result.at("revision"), 2);
  EXPECT_EQ(manifest().at("asset").at("metadata").at("tags"), Json::array({"other", "mine"}));
  const auto log = metadata_log();
  ASSERT_EQ(log.size(), 1u);
  EXPECT_EQ(Json::parse(*log.front().detail_json).at("op_id"), op_id(result, 4));
  verify_full();
}

TEST_F(MetadataService, ThreadsSharingTheOwnerRetainIndependentAdditions) {
  std::barrier start(2);
  auto worker = [&](const char* label, repository::AssetSnapshot retained) {
    start.arrive_and_wait();
    return service->edit_snapshot(tag("add", label), std::move(retained));
  };
  auto first_snapshot = snapshot(), second_snapshot = snapshot();
  auto a = std::async(std::launch::async, worker, "PLA", std::move(first_snapshot));
  auto b = std::async(std::launch::async, worker, "PETG", std::move(second_snapshot));
  const auto first = checked(a.get()), second = checked(b.get());
  EXPECT_NE(op_id(first, 4), op_id(second, 4));
  const auto doc = manifest();
  const auto& tags = doc.at("asset").at("metadata").at("tags");
  EXPECT_EQ(tags.size(), 2u);
  EXPECT_NE(std::find(tags.begin(), tags.end(), "PLA"), tags.end());
  EXPECT_NE(std::find(tags.begin(), tags.end(), "PETG"), tags.end());
  EXPECT_EQ(doc.at("asset").at("revision"), 3);
  EXPECT_EQ(doc.at("history").at("entries").size(), 3u);
  EXPECT_EQ(metadata_log().size(), 2u);
  verify_full();
}

TEST_F(MetadataService, ExplicitReplaceReturnsCurrentAndIndependentFieldsRebase) {
  const auto base = snapshot().base();
  checked(service->execute(tag("add", "current")));
  auto replacement = tag("replace", Json::array({"stale"}));
  replacement.expected_rev = 1;
  replacement.expected_manifest_sha256 = base.manifest_sha256;
  Json current;
  const auto before = bytes();
  auto result = service->execute(replacement, &current);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.repo.revision_conflict");
  EXPECT_EQ(current.at("value"), Json::array({"current"}));
  EXPECT_EQ(current.at("revision"), 2);
  EXPECT_EQ(current.at("manifest_sha256"), snapshot().base().manifest_sha256);
  EXPECT_EQ(bytes(), before);
  auto title = request("meta", "set", {{"field", "title"}, {"value", "New title"}});
  title.expected_rev = 1;
  title.expected_manifest_sha256 = base.manifest_sha256;
  EXPECT_EQ(checked(service->execute(title)).at("revision"), 3);
  const auto rename_base = snapshot().base();
  auto rename = request("tag", "rename", {{"value", "current"}, {"to", "renamed"}});
  rename.expected_rev = 3;
  rename.expected_manifest_sha256 = rename_base.manifest_sha256;
  EXPECT_EQ(checked(service->execute(rename)).at("revision"), 4);
  rename.args["to"] = "stale";
  const auto stale_rename = service->execute(rename, &current);
  ASSERT_FALSE(stale_rename);
  EXPECT_EQ(stale_rename.error().message_id, "am.repo.revision_conflict");
  EXPECT_EQ(current.at("value"), Json::array({"renamed"}));
  verify_full();
}

TEST_F(MetadataService, EvenEmptyEditsRejectTrashAndNewerVersions) {
  const auto original = manifest();
  const auto clear = tag("replace", Json::array());
  const auto before = bytes();
  const auto noop = checked(service->execute(clear));
  EXPECT_TRUE(noop.at("no_op"));
  EXPECT_FALSE(noop.contains("op_id"));
  EXPECT_TRUE(metadata_log().empty());
  checked(catalog->trash(ref));
  auto trashed = service->execute(clear);
  ASSERT_FALSE(trashed);
  EXPECT_EQ(trashed.error().message_id, "am.metadata.in_trash");
  EXPECT_EQ(bytes(true), before);
  checked(catalog->restore(ref));
  auto next_minor = original;
  next_minor["format"]["version"]["minor"] = 1;
  replace_fixture(next_minor);
  const auto newer_bytes = bytes();
  auto newer = service->execute(clear);
  ASSERT_FALSE(newer);
  EXPECT_EQ(newer.error().message_id, "am.repo.write_unsupported_version");
  EXPECT_EQ(bytes(), newer_bytes);
}

TEST_F(MetadataService, LibraryAndPortableFieldsUseLocalSchemaAndStableOperationIds) {
  Json def{{"name", "Supports printing"}, {"type", "boolean"}, {"scopes", {"asset"}}};
  const auto created = checked(service->execute({"field", "define", "", {{"value", def}}, {}, {}}));
  EXPECT_FALSE(op_id(created, 7).empty());
  const auto field = created.at("object").at("id").get<std::string>();
  auto set = request("field", "set", {{"field", field}, {"value", false}});
  const auto written = checked(service->execute(set));
  const auto id = op_id(written, 4);
  const auto doc = manifest();
  EXPECT_EQ(doc.at("history").at("entries").back().at("operation_id"), id);
  EXPECT_EQ(doc.at("history").at("entries").back().at("operation"), "session_committed");
  EXPECT_EQ(doc.at("asset").at("metadata").at("custom_values").at(0).at("value"), false);
  EXPECT_EQ(metadata_log().size(), 2u);
  verify_full();
  def["type"] = "string";
  checked(service->execute({"field", "update", field, {{"value", def}}, {}, {}}));
  set.args["value"] = true;
  const auto changed = checked(service->execute(set));
  EXPECT_TRUE(has_warning(changed, "metadata.definition_differs"));
  EXPECT_EQ(manifest().at("field_definitions").at(0).at("type"), "boolean");
  EXPECT_EQ(manifest().at("field_definitions").at(0).at("schema_revision"), 1);
  verify_full();
  auto db = db::Connection::borrow(catalog->library().database(library::DatabaseKind::state));
  ASSERT_TRUE(
      db.exec("CREATE TEMP TRIGGER reject_metadata BEFORE INSERT ON op_log WHEN NEW.code LIKE 'metadata.%' "
              "BEGIN SELECT RAISE(FAIL,'test metadata log failure'); END"));
  const auto cleared = checked(service->execute(request("field", "clear", {{"field", field}})));
  EXPECT_TRUE(has_warning(cleared, "metadata.op_log_failed"));
  EXPECT_EQ(manifest().at("history").at("entries").back().at("operation_id"), op_id(cleared, 4));
  def["name"] = "Updated while logging fails";
  const auto updated = checked(service->execute({"field", "update", field, {{"value", def}}, {}, {}}));
  EXPECT_TRUE(has_warning(updated, "metadata.op_log_failed"));
  EXPECT_FALSE(op_id(updated, 7).empty());
  const auto noop = checked(service->execute(request("field", "clear", {{"field", field}})));
  EXPECT_TRUE(noop.at("no_op"));
  EXPECT_FALSE(noop.contains("op_id"));
  verify_full();
}

TEST_F(MetadataService, FirstEditRegistersAnImportedDefinitionAndReturnsPartialValidation) {
  const auto field = "user:" + Uuid::v4().to_string();
  auto imported = manifest();
  const Json def{{"id", field},
                 {"schema_revision", 3},
                 {"name", "Length"},
                 {"type", "decimal"},
                 {"scopes", {"asset"}},
                 {"dimension", "length"},
                 {"constraints", {{"minimum", {{"value", "1"}, {"unit", "cm"}}}}}};
  imported["field_definitions"] = Json::array({def});
  replace_fixture(imported);
  const auto saved =
      checked(service->execute(request("field", "set", {{"field", field}, {"value", "20"}, {"unit", "mm"}})));
  EXPECT_TRUE(has_warning(saved, "metadata.validation_partial"));
  const auto portable = manifest();
  EXPECT_EQ(portable.at("field_definitions").at(0), def);
  EXPECT_EQ(portable.at("asset").at("metadata").at("custom_values").at(0).at("unit"), "mm");
  auto registered = checked(service->execute({"field", "list", "", Json::object(), {}, {}}));
  ASSERT_EQ(registered.at("items").size(), 1u);
  EXPECT_EQ(registered.at("items").at(0), def);
  const auto verification = checked(catalog->library().assets().verify(ref));
  EXPECT_EQ(verification.v3, repository::CheckStatus::partial);
  EXPECT_FALSE(verification.error);
}
}  // namespace
