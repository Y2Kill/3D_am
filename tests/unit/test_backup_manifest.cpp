#include <gtest/gtest.h>
#include <fstream>
#include <limits>
#include "am/services/backup/backup.hpp"

namespace {
using Json = am::backup::Json;
std::string bytes(const char* path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), {}};
}
Json example() { return Json::parse(bytes(AM_BACKUP_EXAMPLE)); }
void rejected(const Json& value) {
  auto result = am::backup::parse_manifest(value.dump());
  EXPECT_FALSE(result);
  if (!result) { EXPECT_EQ(result.error().message_id, "am.backup.manifest_invalid"); }
}
TEST(BackupManifest, EmbeddedSchemaMatchesItsSingleSourceAndExamplePasses) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  EXPECT_EQ(am::backup::schema_text(), bytes(AM_BACKUP_SCHEMA));
  const auto value = example();
  auto parsed = am::backup::parse_manifest(value.dump());
  ASSERT_TRUE(parsed) << am::to_log_string(parsed.error());
  EXPECT_EQ(*parsed, value);
}
TEST(BackupManifest, PartialCompletenessAndSourceDamageAreIndependent) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  auto value = example();
  for (const auto state : {"partial", "failed"}) {
    value["assets"][0]["source_check"] = state;
    rejected(value);
    value["assets"][0]["source_check_code"] = "am.corrupt_data";
    ASSERT_TRUE(am::backup::parse_manifest(value.dump()));
    EXPECT_EQ(value["completeness"], "complete");
    value["assets"][0].erase("source_check_code");
  }
  value = example();
  value["completeness"] = "partial";
  rejected(value);
  value["reason"] = "source_unavailable";
  value["failed"].push_back({{"asset_id", "20000000-0000-4000-8000-000000000002"}, {"placement", "trash"}, {"code", "am.io_error"}});
  ASSERT_TRUE(am::backup::parse_manifest(value.dump()));
  value["assets"][0]["source_check_code"] = "unexpected";
  rejected(value);
}
TEST(BackupManifest, PathsPlacementsDuplicatesAndUnknownFieldsAreRejected) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  for (const auto path : {"../asset.zip", "/asset.zip", "C:/asset.zip", "library/assets/../asset.zip",
                          "library/assets/00/10000000-0000-4000-8000-000000000001.zip",
                          "library/trash/10000000-0000-4000-8000-000000000001.zip"}) {
    auto value = example(); value["assets"][0]["path"] = path; rejected(value);
  }
  auto value = example(); value["assets"].push_back(value["assets"][0]); rejected(value);
  value = example(); value["unexpected"] = true; rejected(value);
  value = example(); value["assets"][0]["unexpected"] = true; rejected(value);
  value = example(); value["assets"][0]["asset_id"] = "10000000-0000-4000-8000-000000000001\nX"; rejected(value);
  value = example(); value["config"]["path"] = "library/../am-library.toml"; rejected(value);
  value = example(); value["failed"].push_back({{"asset_id", value["assets"][0]["asset_id"]}, {"placement", "assets"}, {"code", "am.io_error"}});
  value["reason"] = "source_unavailable"; value["completeness"] = "partial"; rejected(value);
}
TEST(BackupManifest, Uint64AndKnownIntegersNeverPassThroughFloatingPoint) {
  RecordProperty("req", "K-118|K-119|ADR-0030|ADR-0038");
  auto value = example();
  value["assets"][0]["size"] = "18446744073709551615";
  value["assets"][0]["revision"] = std::numeric_limits<std::uint64_t>::max();
  ASSERT_TRUE(am::backup::parse_manifest(value.dump()));
  for (const auto size : {"18446744073709551616", "00", "-1", "1e3", "", " 1"}) {
    auto changed = value; changed["assets"][0]["size"] = size; rejected(changed);
  }
  auto text = example().dump();
  const auto at = text.find("\"revision\":1"); ASSERT_NE(at, std::string::npos);
  text.replace(at, std::string("\"revision\":1").size(), "\"revision\":1.8446744073709551615e19");
  auto parsed = am::backup::parse_manifest(text);
  ASSERT_TRUE(parsed) << am::to_log_string(parsed.error());
  EXPECT_EQ((*parsed)["assets"][0]["revision"].get<std::uint64_t>(), std::numeric_limits<std::uint64_t>::max());
  text.replace(at, std::string("\"revision\":1.8446744073709551615e19").size(), "\"revision\":1.5");
  EXPECT_FALSE(am::backup::parse_manifest(text));
}
TEST(BackupManifest, LongUtcFractionsStayLinearAndInputIsUnchanged) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  auto value = example();
  value["created_at"] = "2026-11-29T00:00:00." + std::string(50000, '1') + "Z";
  const auto text = value.dump(); const auto original = text;
  auto parsed = am::backup::parse_manifest(text);
  ASSERT_TRUE(parsed) << am::to_log_string(parsed.error());
  EXPECT_EQ(*parsed, value); EXPECT_EQ(text, original);
  for (const auto timestamp : {"2026-02-30T00:00:00Z", "2026-11-29T25:00:00Z", "2026-11-29T00:00:00Z\n",
                               "2026-11-29T00:00:00+00:00", "2026-11-29T00:00:00.Z"}) {
    value["created_at"] = timestamp; rejected(value);
  }
}
TEST(BackupManifest, DuplicateKeysDeepInvalidInputAndByteLimitAreRejectedBeforeDom) {
  RecordProperty("req", "K-118|K-119|ADR-0030");
  EXPECT_FALSE(am::backup::parse_manifest("{\"format\":\"am-backup\",\"format\":\"am-backup\"}"));
  EXPECT_FALSE(am::backup::parse_manifest(std::string(10000, '[') + std::string(10000, ']')));
  const auto text = example().dump();
  EXPECT_FALSE(am::backup::parse_manifest(text, text.size() - 1));
  EXPECT_TRUE(am::backup::parse_manifest(text, text.size()));
}
} // namespace
