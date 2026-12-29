#include <gtest/gtest.h>

#include <fstream>

#include "../support/scratch.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/repository/repository.hpp"
#include "zip_builder.hpp"

namespace {
using namespace am;
using namespace am::repository;

template <class T>
T checked(Result<T> result) {
  if (!result) throw std::runtime_error(to_log_string(result.error()));
  return std::move(result).value();
}

class MetadataRepository : public ::testing::Test {
 protected:
  const std::filesystem::path root = test_scratch::directory(AM_REPO_TEST_ROOT) / Uuid::v4().to_string();
  const std::string field_id = "user:" + Uuid::v4().to_string();
  std::optional<AssetRepository> repo;
  AssetRef ref;

  void SetUp() override {
    RecordProperty("req", "K-15|K-66|ADR-0035");
    std::filesystem::create_directories(root);
    RepositoryOptions options;
    options.library_id = Uuid::v7().to_string();
    options.application_version = "metadata-unit-test";
    options.capabilities.emplace();
    options.capabilities->mode = StorageMode::full;
    options.capabilities->filesystem = "synthetic unit-test capabilities";
    repo.emplace(checked(AssetRepository::open_isolated(root, options)));
    ref = checked(repo->create(CreateRequest{})).ref;
  }
  Json definition(std::string type = "boolean") const {
    return {{"id", field_id}, {"schema_revision", 1}, {"name", "Printable"}, {"type", type}, {"scopes", {"asset"}}};
  }
  SetCustomValue set(Json value) const {
    return {field_id, std::make_optional(Json{{"field_id", field_id}, {"value", std::move(value)}})};
  }
  Result<ChangeResult> edit(std::uint64_t rev, std::vector<ChangeOperation> ops,
                            std::optional<std::string> operation_id = {}) {
    ChangeRequest request;
    request.ref = ref;
    request.expected_rev = rev;
    request.ops = std::move(ops);
    request.op_id = std::move(operation_id);
    return repo->change(request);
  }
  Json manifest() const {
    auto snap = checked(repo->snapshot(ref));
    return Json::parse(snap.manifest_text());
  }
  std::filesystem::path zip_path() const {
    return root / "assets" / ref.asset_id.substr(ref.asset_id.size() - 2) / (ref.asset_id + ".zip");
  }
  void install_fixture(const Json& document) { install_text(document.dump()); }
  void install_text(const std::string& text) {
    // This synthetic asset has no file payloads.
    zip_test::Entry manifest_entry;
    manifest_entry.name = "manifest.json";
    manifest_entry.data = text;
    const auto zip = zip_test::build({manifest_entry});
    std::ofstream out(zip_path(), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(zip.bytes.data()), static_cast<std::streamsize>(zip.bytes.size()));
    ASSERT_TRUE(out);
  }
  void expect_refused(const ChangeOperation& operation, std::string_view reason) {
    const auto before = checked(repo->snapshot(ref)).base();
    auto refused = edit(static_cast<std::uint64_t>(before.revision.value()), {operation});
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().message_id, reason);
    EXPECT_EQ(checked(repo->snapshot(ref)).base().manifest_sha256, before.manifest_sha256);
  }
};

TEST_F(MetadataRepository, FirstValueSharesVerifiedCommitAndDefinitionSurvivesClear) {
  EXPECT_TRUE(checked(edit(1, {SetCustomValue{field_id, {}}})).no_op);
  const auto original = checked(repo->snapshot(ref)).base().manifest_sha256;
  auto invalid = edit(1, {SetFieldDefinition{definition()}, set("false")});
  ASSERT_FALSE(invalid);
  EXPECT_EQ(invalid.error().message_id, "am.manifest.value_representation");
  EXPECT_EQ(checked(repo->snapshot(ref)).base().manifest_sha256, original);
  EXPECT_FALSE(manifest().contains("field_definitions"));
  const auto id = Uuid::v4().to_string();
  const auto write = checked(edit(1, {SetFieldDefinition{definition()}, set(false)}, id));
  EXPECT_EQ(write.op_id, id);
  ASSERT_TRUE(write.commit);
  EXPECT_EQ(write.commit->op_id, id);
  EXPECT_EQ(write.verification.v3, CheckStatus::passed);
  EXPECT_EQ(write.verification.container_verification, ContainerVerification::full);
  const auto doc = manifest();
  const auto& entry = doc.at("history").at("entries").back();
  EXPECT_EQ(entry.at("operation"), "session_committed");
  EXPECT_EQ(entry.at("operation_id"), id);
  EXPECT_EQ(entry.at("changes"),
            Json::array({Json{{"kind", "field_definition_change"}, {"target", field_id}},
                         Json{{"kind", "metadata_set"}, {"target", "asset"}, {"field", field_id}}}));
  EXPECT_EQ(doc.at("asset").at("metadata").at("custom_values").at(0).at("value"), false);
  EXPECT_TRUE(checked(edit(2, {set(false)})).no_op);
  expect_refused(set("false"), "am.manifest.value_representation");
  const auto cleared = checked(edit(2, {SetCustomValue{field_id, {}}}));
  EXPECT_EQ(cleared.revision, 3u);
  EXPECT_EQ(cleared.verification.container_verification, ContainerVerification::full);
  EXPECT_EQ(manifest().at("field_definitions").at(0), definition());
  EXPECT_TRUE(checked(edit(3, {SetCustomValue{field_id, {}}})).no_op);
}

TEST_F(MetadataRepository, RebaseUsesOwnerFieldAndDefinitionRevision) {
  const auto first = checked(edit(1, {SetFieldDefinition{definition()}}));
  EXPECT_EQ(manifest().at("history").at("entries").back().at("operation"), "field_definitions_changed");
  auto stale_value = edit(1, {set(false)});
  ASSERT_FALSE(stale_value);
  EXPECT_EQ(stale_value.error().message_id, "am.repo.revision_conflict");
  checked(edit(first.revision, {SetMetadata{"asset", "title", "Edited", true}}));
  const auto rebased = checked(edit(first.revision, {set(false)}));
  EXPECT_EQ(rebased.rebased_from, first.revision);
  auto stale_definition = definition();
  stale_definition["schema_revision"] = 2;
  stale_definition["name"] = "Exportable";
  for (const ChangeOperation& op : std::vector<ChangeOperation>{SetFieldDefinition{stale_definition}, set(true)}) {
    auto refused = edit(first.revision, {op});
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().message_id, "am.repo.revision_conflict");
  }
}

TEST_F(MetadataRepository, ComparesObjectMembersAndMultiEnumOptionsByValue) {
  auto def = definition("multi_enum");
  def["options"] = Json::array({Json{{"id", "x"}, {"label", "X"}}, Json{{"id", "y"}, {"label", "Y"}}});
  checked(edit(1, {SetFieldDefinition{def}, set(Json::array({"x", "y"}))}));
  auto reordered = Json{{"value", {"y", "x"}}, {"field_id", field_id}};
  const auto same = checked(edit(2, {SetCustomValue{field_id, std::make_optional(std::move(reordered))}}));
  EXPECT_TRUE(same.no_op);
  EXPECT_EQ(manifest().at("asset").at("metadata").at("custom_values").at(0).at("value"), Json::array({"x", "y"}));
}

TEST_F(MetadataRepository, BlocksChangingTheReferencedAuthorButAllowsUnrelatedAuthors) {
  const auto author_id = Uuid::v4().to_string();
  const Json author{{"name", "Referenced"}, {"id", author_id}};
  auto doc = manifest();
  auto& metadata = doc["asset"]["metadata"];
  metadata["authors"] = Json::array({author});
  metadata["claims"] =
      Json::array({Json{{"id", Uuid::v4().to_string()},
                        {"relation", "supports_selected"},
                        {"target", {{"kind", "standard_item"}, {"field", "authors"}, {"item_id", author_id}}},
                        {"method", "user_input"},
                        {"created_at", doc.at("asset").at("created_at")}}});
  install_fixture(doc);
  expect_refused(SetMetadata{"asset", "authors", std::nullopt, true}, "am.metadata.value_referenced");
  auto authors = Json::array({Json{{"id", author_id}, {"name", "Referenced"}}, Json{{"name", "Another"}}});
  const auto added = checked(edit(1, {SetMetadata{"asset", "authors", std::make_optional(std::move(authors)), true}}));
  EXPECT_EQ(added.revision, 2u);
}

TEST_F(MetadataRepository, ChecksDependenciesOfExtensionsAndPluginValuesOnOtherOwners) {
  checked(edit(1, {SetFieldDefinition{definition()}, set(false)}));
  const auto clean = manifest();
  const auto plugin = "plugin:org.test.editor:opaque";
  for (bool extension : {false, true}) {
    for (const auto& state : {"absent", "unknown", "declared", "none"}) {
      SCOPED_TRACE(extension);
      SCOPED_TRACE(state);
      auto doc = clean;
      Json dependency_owner;
      if (state == std::string_view("declared"))
        dependency_owner["dependencies"] = {{"state", state},
                                            {"refs", Json::array({Json{{"kind", "field_value"},
                                                                       {"owner_scope", "asset"},
                                                                       {"owner_id", ref.asset_id},
                                                                       {"field_id", field_id}}})}};
      else if (state != std::string_view("absent"))
        dependency_owner["dependencies"] = {{"state", state}};
      if (extension) {
        dependency_owner["schema_version"] = "1";
        dependency_owner["data"] = Json::object();
        doc["extensions"]["org.test.editor"] = dependency_owner;
      } else {
        doc["field_definitions"].push_back(
            {{"id", plugin}, {"schema_revision", 1}, {"name", "Plugin"}, {"type", plugin}, {"scopes", {"group"}}});
        dependency_owner["field_id"] = plugin;
        dependency_owner["value"] = Json::object();
        doc["groups"] = Json::array({Json{{"id", Uuid::v4().to_string()},
                                          {"name", "Group"},
                                          {"type", "group"},
                                          {"file_refs", Json::array()},
                                          {"metadata", {{"custom_values", Json::array({dependency_owner})}}}}});
      }
      install_fixture(doc);
      EXPECT_TRUE(checked(edit(2, {set(false)})).no_op);
      if (state == std::string_view("none"))
        EXPECT_EQ(checked(edit(2, {set(true)})).revision, 3u);
      else
        expect_refused(set(true), "am.metadata.value_referenced");
      if (!extension) expect_refused(SetCustomValue{plugin, {}}, "am.metadata.unsupported_type");
    }
  }
}

using Action = EditSource::Action;
TEST_F(MetadataRepository, SourceEditPreservesOpaqueLexemesAndForeignClaims) {
  RecordProperty("req","ADR-0037|ADR-0056");
  auto doc = manifest();
  const auto a = Uuid::v4().to_string(), b = Uuid::v4().to_string();
  Json foreign{{"id",Uuid::v4().to_string()},{"target",{{"kind","self"}}},{"method","vendor_rule"},
               {"relation","supports_selected"},{"created_at",doc["asset"]["created_at"]}};
  Json untouched{{"id",b},{"kind","vendor_kind"},{"claims",Json::array({foreign})}};
  doc["origin"]["sources"] = Json::array({Json{{"id",a},{"kind","site"},{"name","Old"}},untouched});
  doc["history"]["entries"][0]["details"]["opaque"] = "marker";
  auto raw = doc.dump();
  const std::string number = "123456789012345678901234567890.000000123";
  raw.replace(raw.find("\"marker\""),8,number);
  install_text(raw);
  const auto url = "https://example.org/" + std::string(4096,'a');
  checked(edit(1,{EditSource{Action::set,a,"other","New",url}}));
  auto snap = checked(repo->snapshot(ref));
  EXPECT_NE(snap.manifest_text().find(number),std::string_view::npos);
  const auto& rows = snap.manifest().known().at("origin").at("sources");
  EXPECT_EQ(rows[1],untouched);
  EXPECT_EQ(rows[0].at("url"),url);
  checked(edit(2,{EditSource{Action::remove,b}}));
  EXPECT_EQ(manifest()["origin"]["sources"].size(),1u);
}

TEST_F(MetadataRepository, SourceFieldsAndNetHistory) {
  RecordProperty("req", "ADR-0056|ADR-0052|ADR-0025");
  const auto a = Uuid::v4().to_string(), b = Uuid::v4().to_string();
  const EditSource add{Action::add, a, "custom", "　Straße  X ", "https://example.org"};
  expect_refused(EditSource{Action::add, a, "custom", "   "}, "am.metadata.invalid_argument");
  expect_refused(EditSource{Action::add, a, "", "A"}, "am.metadata.invalid_argument");
  expect_refused(EditSource{Action::add, a, "site", {}, "https://x/%ZZ"}, "am.metadata.invalid_argument");
  EXPECT_TRUE(checked(edit(1, {add, EditSource{Action::remove, a}})).no_op);
  EXPECT_FALSE(manifest().contains("origin"));
  checked(edit(1, {add}));
  auto doc = manifest();
  const auto history = [&](const std::string& field) {
    return Json{{"kind","metadata_set"},{"target","source:" + a},{"field",field}};
  };
  EXPECT_EQ(doc["history"]["entries"].back()["operation"], "provenance_changed");
  EXPECT_EQ(doc["history"]["entries"].back()["changes"],
            Json::array({history("self"),history("kind"),history("name"),history("url")}));
  EXPECT_EQ(doc["origin"]["sources"][0]["name"], "Straße  X");
  EXPECT_EQ(doc["origin"]["sources"][0]["claims"][0]["review"]["at"], doc["asset"]["modified_at"]);
  EXPECT_TRUE(checked(edit(2,{EditSource{Action::add,b,"custom","STRASSE X","https://example.org"}})).no_op);
  EXPECT_TRUE(checked(edit(2,{EditSource{Action::set,a,{},"Straße  X"}})).no_op);
  checked(edit(2,{EditSource{Action::add,b,"custom",{},"https://example.org"}}));
  expect_refused(EditSource{Action::set,a,{},""}, "am.metadata.source_duplicate");
  expect_refused(EditSource{Action::set,b,{},{},""}, "am.metadata.invalid_argument");
  const auto changed = checked(edit(2, {EditSource{Action::set,a,{},"middle"},
                                        EditSource{Action::set,a,{},"STRASSE  X"}}));
  EXPECT_EQ(changed.rebased_from,2u);
  const auto stale = edit(3,{EditSource{Action::remove,a}});
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id,"am.repo.revision_conflict");
  doc = manifest();
  EXPECT_EQ(doc["history"]["entries"].back()["changes"],Json::array({history("name")}));
  const auto first = doc["origin"]["sources"][0];
  std::vector<ChangeOperation> ops;
  for (int i = 2; i < 20; ++i)
    ops.emplace_back(EditSource{Action::add, Uuid::v4().to_string(), "other", std::string(2048,'x')+std::to_string(i)});
  EXPECT_EQ(checked(edit(4,std::move(ops))).verification.container_verification,ContainerVerification::full);
  doc = manifest();
  EXPECT_EQ(doc["origin"]["sources"].size(),20u);
  EXPECT_EQ(doc["origin"]["sources"][0],first);
}

TEST_F(MetadataRepository, SourceClaimsAndExternalEvidenceUseFinalOwners) {
  RecordProperty("req","ADR-0056|ADR-0037");
  const auto a = Uuid::v4().to_string(), b = Uuid::v4().to_string(), cid = Uuid::v4().to_string();
  auto doc = manifest();
  const auto now = doc["asset"]["created_at"];
  Json claim{{"id",cid},{"target",{{"kind","self"}}},{"method","directory_inference"},
             {"relation","supports_selected"},{"created_at",now},{"evidence",Json::array({Json{{"source_id",a}}})}};
  Json other{{"id",b},{"kind","vendor"},{"retrieved_at",now},{"name","Other"}};
  auto alt = claim;
  alt["id"] = Uuid::v4().to_string();
  alt["method"] = "external_method";
  alt["target"] = {{"kind","standard"},{"field","name"}};
  alt["relation"] = "alternative";
  alt["value"] = "Previous";
  auto name = alt;
  name["id"] = Uuid::v4().to_string();
  name["relation"] = "supports_selected";
  name.erase("value");
  Json source{{"id",a},{"kind","website"},{"name","Guess"},{"published_at",now},
              {"claims",Json::array({claim,alt,name})}};
  doc["origin"]["sources"] = Json::array({source,other});
  Json input{{"mode","strict"},{"imported_at",now},{"completeness","complete"},
             {"objects",Json::array()},{"entries",Json::array()}};
  for (int i=0;i<3;++i) {
    input["id"] = Uuid::v4().to_string();
    doc["inputs"].push_back(input);
  }
  doc["inputs"][0]["source_refs"] = {a,b};
  doc["inputs"][1]["source_refs"] = {a};
  install_fixture(doc);
  checked(edit(1,{EditSource{Action::confirm,a}}));
  EXPECT_TRUE(checked(edit(2,{EditSource{Action::confirm,a}})).no_op);
  auto confirmed = manifest();
  EXPECT_EQ(confirmed["history"]["entries"].back()["changes"][0]["field"],"claims");
  EXPECT_EQ(confirmed["origin"]["sources"][0]["claims"][0],claim);
  EXPECT_EQ(confirmed["origin"]["sources"][0]["claims"].back()["method"],"user_input");
  checked(edit(2,{EditSource{Action::set,a,{},"","https://example.org"}}));
  auto updated = manifest();
  const auto& item = updated.at("origin").at("sources")[0];
  EXPECT_EQ(item.at("published_at"),now);
  EXPECT_FALSE(item.contains("name"));
  ASSERT_EQ(item.at("claims").size(),3u);
  EXPECT_EQ(item.at("claims")[0],alt);
  EXPECT_EQ(item.at("claims")[1]["target"]["kind"],"self");
  EXPECT_EQ(item.at("claims")[2]["target"]["field"],"url");
  EXPECT_EQ(updated["origin"]["sources"][1],other);
  const auto remove = EditSource{Action::remove,a};
  claim["id"] = Uuid::v4().to_string();
  for (bool first : {false,true}) {
    auto blocked = first ? edit(3,{remove,AddClaim{claim}}) : edit(3,{AddClaim{claim},remove});
    ASSERT_FALSE(blocked);
    EXPECT_EQ(blocked.error().code,Errc::needs_decision);
    EXPECT_EQ(blocked.error().ctx.detail,"asset:"+ref.asset_id+"/self");
    EXPECT_EQ(manifest(),updated);
  }
  for (bool group : {false,true}) {
    auto fixture = updated;
    if (group) fixture["groups"] = Json::array({Json{{"id",Uuid::v4().to_string()},{"type","group"},{"name","G"},
                                                    {"metadata",{{"claims",Json::array({claim})}}}}});
    else fixture["origin"]["sources"][1]["claims"] = Json::array({claim});
    install_fixture(fixture);
    expect_refused(remove,"am.metadata.source_referenced");
  }
  updated["asset"]["metadata"]["claims"] = Json::array({claim});
  for (bool first : {false,true}) {
    install_fixture(updated);
    const RemoveClaim drop{claim["id"].get<std::string>()};
    auto changed = first ? edit(3,{remove,drop}) : edit(3,{drop,remove});
    ASSERT_TRUE(changed) << to_log_string(changed.error());
    auto result = manifest();
    EXPECT_EQ(result["history"]["entries"].back()["operation"],"session_committed");
    EXPECT_EQ(result["origin"]["sources"],Json::array({other}));
    auto inputs = doc.at("inputs");
    inputs[0]["source_refs"] = Json::array({b});
    inputs[1]["source_refs"] = Json::array();
    EXPECT_EQ(result["inputs"],inputs);
  }
}
}  // namespace
