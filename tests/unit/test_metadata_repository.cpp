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
  void install_fixture(const Json& document) {
    // This synthetic asset has no file payloads.
    zip_test::Entry manifest_entry;
    manifest_entry.name = "manifest.json";
    manifest_entry.data = document.dump();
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
}  // namespace
