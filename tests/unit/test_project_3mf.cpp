#include <gtest/gtest.h>

#include <map>

#include "am/services/import/project_3mf.hpp"

namespace {
namespace imp = am::import;
using Files = std::vector<std::pair<std::string, std::string>>;
std::string rels(std::string_view target, std::string_view type = imp::project_3mf_model_type) {
  return R"(<?xml version="1.0" encoding="UTF-8"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
  <Relationship Target=")" + std::string(target) + R"(" Id="rel0" Type=")" + std::string(type) + R"("/>
</Relationships>)";
}
struct Package {
  Files files;
  unsigned reads = 0;
  std::optional<am::Error> failure;
  am::Result<imp::Project3mf> detect() {
    std::vector<imp::Project3mfEntry> entries;
    for (const auto& [name, data] : files) entries.push_back({name, data.size(), true});
    return imp::detect_project_3mf(entries, [&](std::size_t index, std::uint64_t limit) -> am::Result<std::string> {
      ++reads;
      if (failure) return *failure;
      const auto& data = files.at(index).second;
      if (data.size() > limit) return am::Error::make(am::Errc::resource_exhausted, "limit").id("am.import.project_3mf_rels_too_large");
      return data;
    });
  }
};
imp::Project3mf value(am::Result<imp::Project3mf> r) {
  if (!r) throw r.error();
  return *r;
}
}  // namespace

TEST(Project3mf, OpcRelationshipFindsTheModelPartWithoutAsciiCase) {
  RecordProperty("req", "SC-10|K-6");
  // T-054 item 2: part names compare without ASCII case; the target may be any part.
  Package cased{{{"_RELS/.RELS", rels("/3D/3dmodel.model")}, {"3d/3DModel.model", "<model/>"}}};
  auto found = value(cased.detect());
  EXPECT_EQ(found.basis, imp::Project3mfBasis::opc);
  EXPECT_TRUE(found.reason.empty());
  Package custom{{{"_rels/.rels", rels("/model/main.model")}, {"model/main.model", "<model/>"}}};
  EXPECT_EQ(value(custom.detect()).basis, imp::Project3mfBasis::opc);
  Package relative{{{"_rels/.rels", rels("model/main.model")}, {"model/main.model", "<model/>"}}};
  EXPECT_EQ(value(relative.detect()).basis, imp::Project3mfBasis::opc);
}
TEST(Project3mf, RelationshipFailuresFallBackToTheModelPartName) {
  RecordProperty("req", "SC-10|K-6");
  const std::string model = "3D/3dmodel.model";
  struct Case {
    const char* name;
    Files files;
    imp::Project3mfBasis basis;
    std::string reason;
  };
  const std::string large(imp::project_3mf_rels_limit + 1, ' ');
  const std::vector<Case> cases{
      {"NameOnly", {{model, "<model/>"}}, imp::Project3mfBasis::name, "no_rels"},
      {"NothingAtAll", {{"x.txt", "x"}}, imp::Project3mfBasis::none, "no_rels"},
      {"NoModelRelationship", {{"_rels/.rels", rels("/docProps/core.xml", "http://example.invalid/other")}, {"docProps/core.xml", "x"}},
       imp::Project3mfBasis::none, "no_model_relationship"},
      {"NoModelRelationshipButName", {{"_rels/.rels", rels("/x", "http://example.invalid/other")}, {model, "<model/>"}},
       imp::Project3mfBasis::name, "no_model_relationship"},
      {"MissingTarget", {{"_rels/.rels", rels("/model/absent.model")}}, imp::Project3mfBasis::none, "model_missing"},
      {"BrokenXml", {{"_rels/.rels", "<Relationships><Relationship"}, {model, "<model/>"}}, imp::Project3mfBasis::name, "rels_invalid"},
      {"BrokenXmlNoName", {{"_rels/.rels", "<Relationships><Relationship"}}, imp::Project3mfBasis::none, "rels_invalid"},
      {"WrongRoot", {{"_rels/.rels", "<Other/>"}}, imp::Project3mfBasis::none, "rels_invalid"},
      {"TooLarge", {{"_rels/.rels", large}}, imp::Project3mfBasis::none, "rels_too_large"},
      {"TooLargeWithName", {{"_rels/.rels", large}, {model, "<model/>"}}, imp::Project3mfBasis::name, "rels_too_large"},
  };
  for (auto c : cases) {
    SCOPED_TRACE(c.name);
    Package package{c.files};
    const auto found = value(package.detect());
    EXPECT_EQ(found.basis, c.basis);
    EXPECT_EQ(found.reason, c.reason);
    // A declared size above the limit is refused before any read.
    if (std::string(c.name).starts_with("TooLarge")) { EXPECT_EQ(package.reads, 0u); }
  }
}
TEST(Project3mf, ActualBytesAboveTheLimitAreRefusedAndCancellationPropagates) {
  RecordProperty("req", "SC-10|K-6");
  // A record that understates its size is still limited by the bytes read.
  std::vector<imp::Project3mfEntry> entries{{"_rels/.rels", 10, true}, {"3D/3dmodel.model", 8, true}};
  auto found = imp::detect_project_3mf(entries, [](std::size_t, std::uint64_t) -> am::Result<std::string> {
    return am::Error::make(am::Errc::resource_exhausted, "limit").id("am.import.project_3mf_rels_too_large");
  });
  ASSERT_TRUE(found);
  EXPECT_EQ(found->reason, "rels_too_large");
  EXPECT_EQ(found->basis, imp::Project3mfBasis::name);
  Package cancelled{{{"_rels/.rels", rels("/3D/3dmodel.model")}, {"3D/3dmodel.model", "<model/>"}}};
  cancelled.failure = am::Error::make(am::Errc::cancelled, "Cancelled").id("am.import.cancelled");
  const auto stopped = cancelled.detect();
  ASSERT_FALSE(stopped);
  EXPECT_EQ(stopped.error().code, am::Errc::cancelled);
  EXPECT_THROW((void)imp::project_3mf(stopped), am::Error);
  // A corrupt record (CRC) is not a budget failure: the name rule decides.
  Package corrupt{{{"_rels/.rels", rels("/3D/3dmodel.model")}, {"3D/3dmodel.model", "<model/>"}}};
  corrupt.failure = am::Error::make(am::Errc::corrupt_data, "CRC").id("am.archive.entry_corrupt");
  EXPECT_EQ(value(corrupt.detect()).basis, imp::Project3mfBasis::name);
  // Non-regular records never satisfy either rule.
  std::vector<imp::Project3mfEntry> links{{"3D/3dmodel.model", 0, false}};
  EXPECT_FALSE(value(imp::detect_project_3mf(links, {})).project());
}
TEST(Project3mf, ExternalEntitiesAndDoctypesAreNotLoaded) {
  RecordProperty("req", "SC-10|K-6");
  // pugixml ignores DOCTYPE declarations and never resolves external entities,
  // so an entity cannot inject a target part.
  const std::string hostile = R"(<?xml version="1.0"?>
<!DOCTYPE Relationships [<!ENTITY target SYSTEM "file:///etc/passwd">]>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
  <Relationship Target="&target;" Id="r" Type=")" + std::string(imp::project_3mf_model_type) + R"("/>
</Relationships>)";
  Package package{{{"_rels/.rels", hostile}, {"model.model", "<model/>"}}};
  const auto found = value(package.detect());
  EXPECT_FALSE(found.project());
}
