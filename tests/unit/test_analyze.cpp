#include <gtest/gtest.h>

#include "../support/scratch.hpp"
#include "am/application/import_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/services/analyze/analyze.hpp"
#include "am/storage/archive/host_input.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "zip_builder.hpp"

namespace {
namespace fs = std::filesystem;
using J = am::analyze::Json;
template <class T>
T take(am::Result<T> r) {
  if (!r) {
    throw std::runtime_error(am::to_log_string(r.error()));
  }
  return std::move(*r);
}
std::string text(const fs::path& p) {
  std::ifstream in(am::paths::native(p), std::ios::binary);
  if (!in) {
    throw std::runtime_error("Fixture or report is unavailable");
  }
  return {std::istreambuf_iterator<char>(in), {}};
}
void write(const fs::path& p, std::string_view bytes) {
  fs::create_directories(am::paths::native(p.parent_path()));
  std::ofstream out(am::paths::native(p), std::ios::binary);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    throw std::runtime_error("Fixture write failed");
  }
}
void write_zip(const fs::path& p, const std::vector<zip_test::Entry>& entries) {
  const auto built = zip_test::build(entries);
  write(p, {reinterpret_cast<const char*>(built.bytes.data()), built.bytes.size()});
}
const J& find(const J& report, std::string_view path) {
  for (const auto& o : report.at("objects")) {
    if (o.at("path").get_ref<const std::string&>() == path) {
      return o;
    }
  }
  throw std::runtime_error("Missing analysis object: " + std::string(path));
}
class Analyze : public testing::Test {
 protected:
  fs::path work, source;
  am::analyze::Request request;
  unsigned sequence = 0;
  void SetUp() override {
    work = test_scratch::directory(AM_ANALYSIS_ROOT);
    source = work / "source";
    fs::create_directories(source);
    request.scan.roots = {source};
    request.scan.profile = take(am::application::load_import_profile());
  }
  J run(am::import::ResearchLevel level = am::import::ResearchLevel::structure) {
    request.level = level;
    request.output = work / ("out-" + std::to_string(++sequence));
    const auto summary = take(am::analyze::run(request));
    const auto bytes = text(request.output / "report.json");
    const auto valid = am::analyze::validate_report(bytes);
    if (!valid) {
      throw std::runtime_error("Report schema: " + am::to_log_string(valid.error()) + "\n" + bytes);
    }
    const auto artifact = test_scratch::artifact(AM_ANALYSIS_REPORTS);
    write(artifact / (std::to_string(sequence) + ".json"), bytes);
    EXPECT_FALSE(fs::exists(request.output / ".am-analyze-tmp"));
    EXPECT_FALSE(fs::exists(request.output / ".am-analyze-lock"));
    EXPECT_EQ(summary.at("objects"), J::parse(bytes).at("objects").size());
    return J::parse(bytes);
  }
  J snapshot() {
    J out = J::object();
    for (const auto& p : fs::recursive_directory_iterator(am::paths::native(source))) {
      const auto raw = p.path().lexically_relative(am::paths::native(source)).generic_u8string();
      const std::string path(raw.begin(), raw.end());
      const auto time = fs::last_write_time(p.path()).time_since_epoch().count();
      if (p.is_regular_file()) {
        out[path] = {
            {"size", p.file_size()}, {"mtime", time}, {"sha256", take(am::archive::hash_archive_file(p.path()))}};
      } else {
        out[path] = {{"mtime", time}, {"directory", p.is_directory()}};
      }
    }
    return out;
  }
};
// A8-001: the same application operation is available without a CLI parser.
TEST_F(Analyze, ApplicationAnalysisAndCancellation) {
  RecordProperty("req", "K-15|ADR-0029");
  write(source / "example.obj", "o example");
  am::application::AnalyzeOptions options;
  options.roots = {source};
  options.output = work / "analysis";
  options.level = am::import::ResearchLevel::inventory;
  auto summary = take(am::application::analyze_sources(options));
  const auto report = text(options.output / "report.json");
  ASSERT_TRUE(am::analyze::validate_report(report));
  EXPECT_EQ(summary.value.at("objects"), J::parse(report).at("objects").size());
  options.reuse = options.output / "report.json";
  options.output = work / "cancelled";
  std::stop_source stop;
  stop.request_stop();
  auto cancelled = am::application::analyze_sources(options, stop.get_token());
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  EXPECT_FALSE(fs::exists(options.output / "report.json"));
}

TEST_F(Analyze, LevelsUseSharedReadersAndLeaveEverySourceByteAndTimestampUnchanged) {
  RecordProperty("req", "ADR-0029|SC-1|SC-4|SC-5|SC-8|SC-10|SC-13|SC-14");
  write(source / "part.stl", "solid part\nfacet normal 0 0 1\nendfacet\nendsolid\n");
  write(source / "origin.url", "[InternetShortcut]\nURL=https://example.invalid/private\n");
  write(source / "signature-only.gz", std::string("\x1f\x8b\x08", 3));
  write(source / "__MACOSX" / "._fake.zip", std::string("\0\5\26\7", 4) + std::string(24, '\0'));
  zip_test::Entry part;
  part.name = "model.bin";
  part.data = "abc";
  part.method = 8;
  zip_test::Entry unsafe;
  unsafe.name = "../escape";
  unsafe.data = "unsafe";
  zip_test::Entry cp;
  cp.name = "\x8c\xae\xa4\xa5\xab\xec.stl";
  cp.flags = 0;
  cp.data = "abc";
  zip_test::Entry unsupported;
  unsupported.name = "payload.gz";
  unsupported.data = std::string("\x1f\x8b\x08\x00", 4);
  std::vector<zip_test::Entry> entries{part, unsafe, cp, unsupported};
#ifdef AM_ARCHIVE_FIXTURES
  zip_test::Entry nested;
  nested.name = "nested.7z";
  nested.data = text(fs::path(AM_ARCHIVE_FIXTURES) / "7z-solid" / "set.7z");
  entries.push_back(nested);
#endif
  write_zip(source / "outer.zip", entries);
  zip_test::Entry model;
  model.name = "3D/3dmodel.model";
  model.data = "model";
  write_zip(source / "project.3mf", {model});
  write(source / fs::path(std::string(90, 'a')) / fs::path(std::string(90, 'b')) / "long-model-name-for-analysis.stl",
        "abc");
  const auto before = snapshot();
  unsigned opens = 0;
  request.scan.hooks.on_open = [&](const auto&, bool writable) {
    EXPECT_FALSE(writable);
    ++opens;
  };
  const auto inventory = run(am::import::ResearchLevel::inventory);
  EXPECT_EQ(opens, 0);
  for (const auto& o : inventory.at("objects")) {
    EXPECT_FALSE(o.contains("detected"));
    EXPECT_FALSE(o.contains("sha256"));
  }
  EXPECT_TRUE(inventory.at("candidates").empty());
  EXPECT_EQ(snapshot(), before);
  const auto structure = run();
  EXPECT_EQ(find(structure, "signature-only.gz").at("status"), "unsupported");
  EXPECT_EQ(find(structure, "signature-only.gz").at("reason"), "no_handler");
  EXPECT_GT(opens, 0);
  EXPECT_EQ(snapshot(), before);
  EXPECT_EQ(find(structure, "outer.zip!/model.bin").at("status"), "analyzed");
  EXPECT_EQ(find(structure, "outer.zip!/model.bin").at("level"), "structure");
  EXPECT_FALSE(find(structure, "outer.zip!/model.bin").contains("sha256"));
  EXPECT_EQ(find(structure, "outer.zip!/payload.gz").at("status"), "unsupported");
  EXPECT_EQ(find(structure, "outer.zip!/payload.gz").at("reason"), "no_handler");
  EXPECT_FALSE(find(structure, "outer.zip!/payload.gz").contains("container"));
  EXPECT_EQ(find(structure, "outer.zip!/../escape").at("reason"), "unsafe_path");
  EXPECT_TRUE(find(structure, "outer.zip!/../escape").contains("name_raw_b64"));
  EXPECT_EQ(find(structure, "project.3mf").at("detected"), "project.3mf");
  const auto deep = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(snapshot(), before);
  EXPECT_EQ(find(deep, "outer.zip!/model.bin").at("sha256"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(find(deep, "outer.zip!/payload.gz").at("sha256"),
            "fd72d30440b0bae1b1c6db6c8ad807f238ef3ca613aa7e8d5329e1e8ddf7da72");
  EXPECT_EQ(find(deep, "part.stl").at("status"), "unsupported");
  EXPECT_EQ(find(deep, "part.stl").at("reason"), "no_handler");
  EXPECT_EQ(find(deep, "part.stl").at("sha256"), take(am::archive::hash_archive_file(source / "part.stl")));
  EXPECT_EQ(find(deep, "__MACOSX/._fake.zip").at("reason"), "excluded_by_rule");
  EXPECT_FALSE(fs::exists(work / "escape"));
}
TEST_F(Analyze, ReuseDoesNotOpenFilesAndMarksOldHashesWithoutClaimingIdentity) {
  RecordProperty("req", "ADR-0029|SC-4|SC-13");
  write(source / "part.stl", "abc");
  zip_test::Entry e;
  e.name = "data.bin";
  e.data = "abc";
  write_zip(source / "outer.zip", {e});
  const auto first = run(am::import::ResearchLevel::deep);
  const auto previous = request.output / "report.json";
  unsigned opens = 0;
  request.scan.hooks.on_open = [&](auto, bool) { ++opens; };
  request.reuse = previous;
  const auto second = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(opens, 0);
  for (const auto& o : first.at("objects")) {
    if (o.at("kind") == "file") {
      const auto& reused = find(second, o.at("path").get<std::string>());
      EXPECT_EQ(reused.at("status"), o.at("status"));
      EXPECT_EQ(reused.at("reused"), true);
      if (reused.contains("sha256")) {
        EXPECT_EQ(reused.at("sha256_source"), "reused_stat");
      }
    }
  }
  EXPECT_GT(second.at("reuse").at("reused").get<unsigned>(), 0);
}
TEST_F(Analyze, UnsupportedCompressionIsUnavailableAndOnlyFailedIntegrityIsCorrupt) {
  RecordProperty("req", "ADR-0029|SC-4|SC-14|K-37");
  zip_test::Entry method, corrupt;
  method.name = "unsupported.bin";
  method.data = "abc";
  method.method = 12;
  corrupt.name = "bad-crc.bin";
  corrupt.data = "abc";
  corrupt.declared_crc = 0;
  write_zip(source / "outer.zip", {method, corrupt});
  const auto report = run(am::import::ResearchLevel::deep);
  const auto& unsupported = find(report, "outer.zip!/unsupported.bin");
  const auto& damaged = find(report, "outer.zip!/bad-crc.bin");
  EXPECT_EQ(unsupported.at("reason"), "method_unsupported");
  EXPECT_EQ(damaged.at("reason"), "entry_corrupt");
  std::set<std::string> corrupt_ids, unavailable_ids;
  for (const auto& p : report.at("problems")) {
    for (const auto& id : p.at("objects")) {
      if (p.at("category") == "corrupt") {
        corrupt_ids.insert(id.get<std::string>());
      } else if (p.at("category") == "unavailable") {
        unavailable_ids.insert(id.get<std::string>());
      }
    }
  }
  EXPECT_TRUE(corrupt_ids.contains(damaged.at("id").get<std::string>()));
  EXPECT_FALSE(corrupt_ids.contains(unsupported.at("id").get<std::string>()));
  EXPECT_TRUE(unavailable_ids.contains(unsupported.at("id").get<std::string>()));
}
// T-080 / A3-002, A3-014, A3-015, B3-005: a pre-audit report cannot supply these observations.
TEST_F(Analyze, AuditHandlerVersionsInvalidatePreAuditInventory) {
  RecordProperty("req","ADR-0029|SC-4|SC-13");
  write(source/"plain.bin","regular");
  zip_test::Entry entry;
  entry.name="inside.bin";
  write_zip(source/"outer.zip",{entry});
  request.handler_versions["filesystem"]="1";
  request.handler_versions["zip"]="3";
  request.handler_versions["archive_host"]="3/1/unavailable";
  run();
  request.reuse=request.output/"report.json";
  request.handler_versions.clear();
  const auto updated=run();
  EXPECT_FALSE(find(updated,"plain.bin").at("reused").get<bool>());
  EXPECT_FALSE(find(updated,"outer.zip!/inside.bin").at("reused").get<bool>());
  std::map<std::string,std::string> versions;
  for (const auto& h:updated.at("handlers")) versions.emplace(h.at("id").get<std::string>(),h.at("version").get<std::string>());
  EXPECT_EQ(versions.at("filesystem"),"2");
  EXPECT_EQ(versions.at("zip"),"4");
  EXPECT_TRUE(versions.at("archive_host").starts_with("4/1/"));
}
TEST_F(Analyze, ReuseInvalidatesOnlyChangedFilesContainersAndAffectedHandlerVersions) {
  RecordProperty("req", "ADR-0029|SC-4|SC-5|SC-13");
  write(source / "part.stl", "abc");
  write(source / "unchanged.bin", "abc");
  zip_test::Entry e;
  e.name = "inside.bin";
  e.data = "abc";
  write_zip(source / "outer.zip", {e});
  run();
  request.reuse = request.output / "report.json";
  auto stamp = fs::last_write_time(source / "part.stl");
  fs::last_write_time(source / "part.stl", stamp + std::chrono::seconds(1));
  std::set<fs::path> opened;
  request.scan.hooks.on_open = [&](const auto& p, bool) { opened.insert(p.filename()); };
  const auto changed = run();
  EXPECT_EQ(opened, std::set<fs::path>{"part.stl"});
  EXPECT_FALSE(find(changed, "part.stl").at("reused").get<bool>());
  EXPECT_TRUE(find(changed, "outer.zip").at("reused").get<bool>());
  request.reuse = request.output / "report.json";
  opened.clear();
  request.handler_versions["zip"] = "test-version";
  const auto upgraded = run();
  EXPECT_EQ(opened, std::set<fs::path>{"outer.zip"});
  EXPECT_FALSE(find(upgraded, "outer.zip!/inside.bin").at("reused").get<bool>());
  EXPECT_TRUE(find(upgraded, "unchanged.bin").at("reused").get<bool>());
  request.reuse = request.output / "report.json";
  opened.clear();
  request.scan.profile.sha256 = std::string(64, 'a');
  run();
  EXPECT_EQ(opened.size(), 3);
}
TEST_F(Analyze, ReusedSignatureExclusionsKeepCandidateBoundariesAndNeedNoContentReads) {
  RecordProperty("req", "ADR-0029|SC-8|SC-13");
  write(source / "Channel" / "Model" / "__MACOSX" / "._fake.zip", std::string("\0\5\26\7", 4) + std::string(24, '\0'));
  request.scan.profile = take(am::application::load_import_profile("telegram"));
  const auto first = run();
  request.reuse = request.output / "report.json";
  unsigned opens = 0;
  request.scan.hooks.on_open = [&](auto, bool) { ++opens; };
  const auto second = run();
  EXPECT_EQ(opens, 0);
  EXPECT_EQ(first.at("candidates"), second.at("candidates"));
  EXPECT_EQ(find(second, "Channel/Model/__MACOSX/._fake.zip").at("reason"), "excluded_by_rule");
}
TEST_F(Analyze, ProbableExclusionsDoNotHideNestedContainersWithSupportedSignatures) {
  RecordProperty("req", "ADR-0029|SC-4|SC-5|SC-8|SC-13");
  zip_test::Entry model;
  model.name = "model.bin";
  model.data = "abc";
  const auto plain = zip_test::build({model});
  model.name = "3D/3dmodel.model";
  const auto project = zip_test::build({model});
  zip_test::Entry hidden, three_mf;
  hidden.name = ".DS_Store";
  hidden.data.assign(reinterpret_cast<const char*>(plain.bytes.data()), plain.bytes.size());
  three_mf.name = "__MACOSX/._project.3mf";
  three_mf.data.assign(reinterpret_cast<const char*>(project.bytes.data()), project.bytes.size());
  write_zip(source / "outer.zip", {hidden, three_mf});
  const auto structure = run();
  EXPECT_EQ(find(structure, "outer.zip!/.DS_Store").at("exclusion").at("confirmed"), false);
  EXPECT_EQ(find(structure, "outer.zip!/.DS_Store!/model.bin").at("status"), "analyzed");
  EXPECT_EQ(find(structure, "outer.zip!/__MACOSX/._project.3mf").at("handler"), "3mf");
  EXPECT_EQ(find(structure, "outer.zip!/__MACOSX/._project.3mf!/3D/3dmodel.model").at("status"), "analyzed");
  const auto deep = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(find(deep, "outer.zip!/.DS_Store!/model.bin").at("sha256"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(find(deep, "outer.zip!/__MACOSX/._project.3mf!/3D/3dmodel.model").at("sha256"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}
TEST_F(Analyze, ReadyAssetRecognitionIsSeparateFromPayloadAnalysisAndCanBeReused) {
  RecordProperty("req", "ADR-0029|SC-3|SC-4|SC-13");
  write(source / "ready.zip", text(fs::path(AM_GOLDEN_FIXTURES) / "pos-descriptor" / "asset.zip"));
  const auto first = run();
  EXPECT_EQ(find(first, "ready.zip").at("handler"), "ready_asset");
  EXPECT_EQ(find(first, "ready.zip").at("basis"), "manifest");
  EXPECT_FALSE(find(first, "ready.zip").contains("asset"));
  request.reuse = request.output / "report.json";
  unsigned opens = 0;
  request.scan.hooks.on_open = [&](auto, bool) { ++opens; };
  const auto second = run();
  EXPECT_EQ(opens, 0);
  EXPECT_EQ(find(second, "ready.zip").at("handler"), "ready_asset");
}
TEST_F(Analyze, LowerLevelReportIsAcceptedButAdditionalContentIsReadWhenUpgrading) {
  RecordProperty("req", "ADR-0029|SC-1");
  write(source / "part.stl", "abc");
  run(am::import::ResearchLevel::inventory);
  request.reuse = request.output / "report.json";
  unsigned opens = 0;
  request.scan.hooks.on_open = [&](auto, bool) { ++opens; };
  const auto upgraded = run(am::import::ResearchLevel::deep);
  EXPECT_GT(opens, 0);
  EXPECT_TRUE(find(upgraded, "part.stl").contains("sha256"));
}
TEST_F(Analyze, RedactionRemovesRootEnvironmentAndUrlsAndRefusesReuse) {
  RecordProperty("req", "ADR-0029|NFR-14.4.9|SC-13");
  write(source / "origin.url", "[InternetShortcut]\nURL=https://example.invalid/private\n");
  zip_test::Entry legacy;  // Undecodable names normally keep their original bytes in Base64.
  legacy.name = "\x8c\xae\xa4\xa5\xab\xec.stl";
  legacy.flags = 0;
  legacy.data = "abc";
  zip_test::Entry unsafe;
  unsafe.name = "../escape";
  zip_test::Entry link;
  link.name = "file://private-server/share.stl";
  write_zip(source / "names.zip", {legacy, unsafe, link});
  EXPECT_TRUE(find(run(), "names.zip!/../escape").contains("name_raw_b64"));
  request.redact = true;
  const auto report = run();
  const auto bytes = text(request.output / "report.json"), md = text(request.output / "report.md");
  EXPECT_EQ(report.at("redacted"), true);
  for (const auto& root : report.at("roots")) {
    EXPECT_FALSE(root.contains("path"));
  }
  EXPECT_EQ(bytes.find("http"), std::string::npos);
  EXPECT_EQ(md.find("http"), std::string::npos);
  EXPECT_EQ(bytes.find("name_raw_b64"), std::string::npos);
  EXPECT_EQ(bytes.find("private-server"), std::string::npos);
  const auto absolute = source.u8string();
  EXPECT_EQ(bytes.find(std::string(absolute.begin(), absolute.end())), std::string::npos);
  request.reuse = request.output / "report.json";
  request.output = work / "invalid-redacted-reuse";
  const auto refused = am::analyze::run(request);
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().message_id, "am.analyze.reuse_invalid");
  EXPECT_TRUE(fs::is_empty(request.output));
}
TEST_F(Analyze, InvalidReuseAndOutputPathsCannotWriteIntoAnInputOrReplaceOwnerFiles) {
  RecordProperty("req", "ADR-0029|SC-1|SC-14");
  write(source / "owner.bin", "unchanged");
  const auto before = snapshot();
  request.output = source / "out";
  auto result = am::analyze::run(request);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.analyze.out_inside_input");
  EXPECT_FALSE(fs::exists(request.output));
  request.output = work / "owner-output";
  write(request.output / "owner.txt", "owner");
  result = am::analyze::run(request);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.analyze.out_not_empty");
  EXPECT_EQ(text(request.output / "owner.txt"), "owner");
  request.output = work / "owner-reserved-lock";
  write(request.output / ".am-analyze-lock", "owner");
  result = am::analyze::run(request);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.analyze.out_not_empty");
  EXPECT_EQ(text(request.output / ".am-analyze-lock"), "owner");
  const auto bad = work / "bad.json";
  write(bad, "{\"format\":\"am-analysis\",\"version\":2}");
  request.output = work / "invalid-reuse";
  request.reuse = bad;
  result = am::analyze::run(request);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.analyze.reuse_invalid");
  EXPECT_EQ(snapshot(), before);
  EXPECT_FALSE(fs::exists(request.output / "report.json"));
  EXPECT_FALSE(fs::exists(request.output / ".am-analyze-tmp"));
}
TEST_F(Analyze, CancellationAndOrphanRecoveryAlwaysRemoveManagedTemporaryFiles) {
  RecordProperty("req", "ADR-0029|NFR-14.4.3|SC-5|SC-14");
  write(source / "part.stl", "abc");
  bool cancelled = false;
  request.scan.cancelled = [&] { return cancelled; };
  request.scan.hooks.on_open = [&](auto, bool) { cancelled = true; };
  request.output = work / "cancelled";
  const auto result = am::analyze::run(request);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, am::Errc::cancelled);
  EXPECT_TRUE(fs::is_empty(request.output));
  cancelled = false;
  request.scan.hooks.on_open = {};
  request.output = work / "orphan";
  write(request.output / ".am-analyze-tmp" / "old-run" / "123.bin", "orphan");
  const auto success = am::analyze::run(request);
  ASSERT_TRUE(success);
  EXPECT_FALSE(fs::exists(request.output / ".am-analyze-tmp"));
  write(test_scratch::artifact(AM_ANALYSIS_REPORTS) / "orphan.json", text(request.output / "report.json"));
}
TEST_F(Analyze, EveryLimitIsExplicitAndUnrelatedFilesAreStillExamined) {
  RecordProperty("req", "ADR-0029|SC-4|SC-5|SC-14|K-37");
  zip_test::Entry a;
  a.name = "a.bin";
  a.data = "abc";
  std::vector<zip_test::Entry> entries;
  for (unsigned i = 0; i < 5; ++i) {
    auto e = a;
    e.name = std::to_string(i) + ".bin";
    entries.push_back(e);
  }
  write_zip(source / "archive.zip", entries);
  write(source / "z.stl", "abc");
  const auto profile = request.scan.profile;
  for (const auto& [field, value] : std::vector<std::pair<std::string, J>>{
           {"max_entries", 4}, {"max_unpacked_bytes", 1}, {"max_seconds_per_container", 1}}) {
    request.scan.profile = profile;
    request.scan.profile.settings["limits"][field] = value;
    if (field == "max_seconds_per_container") {
      const auto ticks = std::make_shared<unsigned>(0);
      request.scan.hooks.archive_clock = [ticks] {
        return std::chrono::steady_clock::time_point(std::chrono::seconds((*ticks)++));
      };
    }
    const auto report = run();
    EXPECT_EQ(report.at("completeness"), "incomplete");
    EXPECT_FALSE(report.at("limits_hit").empty());
    EXPECT_EQ(find(report, "z.stl").at("status"), "analyzed");
    request.scan.hooks.archive_clock = {};
  }
}
TEST_F(Analyze, NestedDepthAndTemporarySpaceAreLimitsAndDoNotChangeSources) {
  RecordProperty("req", "ADR-0029|SC-5|SC-14|K-37");
  zip_test::Entry model;
  model.name = "model.bin";
  model.data = "abc";
  const auto nested = zip_test::build({model});
  zip_test::Entry e;
  e.name = "nested.zip";
  e.method = 8;
  e.data.assign(reinterpret_cast<const char*>(nested.bytes.data()), nested.bytes.size());
  write_zip(source / "outer.zip", {e});
  request.scan.profile.settings["nested"]["action"] = "preserve";
  request.scan.profile.settings["nested"]["max_depth"] = 1;
  const auto depth = run();
  EXPECT_EQ(depth.at("completeness"), "incomplete");
  EXPECT_EQ(find(depth, "outer.zip!/nested.zip").at("limit"), "max_depth");
  request.scan.profile.settings["nested"]["max_depth"] = 3;
  request.scan.profile.settings["limits"]["max_temp_bytes"] = 1;
  const auto temp = run();
  EXPECT_EQ(temp.at("completeness"), "incomplete");
  EXPECT_TRUE(std::find(temp["limits_hit"].begin(), temp["limits_hit"].end(), J("max_temp_bytes")) !=
              temp["limits_hit"].end());
  request.scan.profile = take(am::application::load_import_profile());
  request.free_space = [](auto) -> am::Result<std::uint64_t> { return std::uint64_t{0}; };
  const auto space = run();
  EXPECT_EQ(find(space, "outer.zip!/nested.zip").at("limit"), "insufficient_space");
  e.name = "payload.gz";
  e.method = 0;
  e.data = std::string("\x1f\x8b\x08\x00", 4);
  write_zip(source / "outer.zip", {e});
  request.scan.profile.settings["nested"]["max_depth"] = 1;
  const auto unsupported = run();
  EXPECT_EQ(find(unsupported, "outer.zip!/payload.gz").at("status"), "unsupported");
  EXPECT_TRUE(unsupported.at("limits_hit").empty());
}
TEST_F(Analyze, RatioLimitIsLocalAndTheActualByteBudgetSkipsRemainingContainers) {
  RecordProperty("req", "ADR-0029|SC-4|SC-14|K-37");
  zip_test::Entry bomb;
  bomb.name = "zeros.bin";
  bomb.method = 8;
  bomb.data = std::string(2 * 1024 * 1024, '\0');
  zip_test::Entry small;
  small.name = "small.bin";
  small.data = "abc";
  write_zip(source / "a.zip", {bomb});
  write_zip(source / "b.zip", {small});
  request.scan.profile.settings["limits"]["max_ratio"] = 1;
  const auto ratio = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(find(ratio, "a.zip").at("limit"), "max_ratio");
  EXPECT_EQ(find(ratio, "b.zip!/small.bin").at("sha256"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  request.scan.profile = take(am::application::load_import_profile());
  request.scan.profile.settings["limits"]["max_unpacked_bytes"] = 3;
  write_zip(source / "a.zip", {small});
  const auto budget = run();
  EXPECT_EQ(find(budget, "b.zip").at("status"), "skipped");
  EXPECT_EQ(find(budget, "b.zip").at("reason"), "budget_exhausted");
  EXPECT_EQ(budget.at("completeness"), "incomplete");
}
TEST_F(Analyze, CloudLinksAndUnreadableObjectsHaveDistinctStatusesWithoutContentReads) {
  RecordProperty("req", "ADR-0029|SC-8|SC-14");
  for (const auto name : {"cloud.bin", "link.bin", "unavailable.bin", "ordinary.bin"}) {
    write(source / name, "abc");
  }
  request.scan.hooks.node_data = [](const fs::path& p) -> am::Result<am::paths::WindowsNodeData> {
    auto info = am::paths::node_info(p);
    if (!info) {
      return info.error();
    }
    am::paths::WindowsNodeData out;
    out.attributes = info->kind == am::paths::NodeKind::directory ? 0x10u : 0u;
    out.size = info->size;
    out.mtime_ns = info->mtime_ns;
    if (p.filename() == "cloud.bin") {
      out.attributes |= 0x1000u;
    }
    if (p.filename() == "link.bin") {
      out.attributes |= 0x400u;
      out.reparse_tag = 0xa000000cu;
    }
    return out;
  };
  std::set<fs::path> opened;
  request.scan.hooks.on_open = [&](const auto& p, bool) { opened.insert(p.filename()); };
  request.scan.hooks.before_io = [](const fs::path& p, am::import::ScanIo io) -> am::Result<void> {
    if (p.filename() == "unavailable.bin" && io == am::import::ScanIo::open) {
      return am::Error::make(am::Errc::io_error, "Injected read error").id("am.io_error");
    }
    return {};
  };
  const auto report = run();
  EXPECT_EQ(find(report, "cloud.bin").at("reason"), "cloud_placeholder");
  EXPECT_EQ(find(report, "link.bin").at("reason"), "link_not_followed");
  EXPECT_EQ(find(report, "unavailable.bin").at("status"), "unavailable");
  EXPECT_EQ(find(report, "ordinary.bin").at("status"), "analyzed");
  EXPECT_EQ(opened, std::set<fs::path>{"ordinary.bin"});
}
TEST_F(Analyze, NamingOnlyVolumesStayUnconfirmedAndAreNeverPresentedToTheHost) {
  RecordProperty("req", "ADR-0029|SC-6|SC-14");
  write(source / "set.001", "abc");
  write(source / "set.002", "def");
  unsigned opens = 0;
  request.scan.hooks.on_archive_open = [&](auto) { ++opens; };
  const auto inventory = run(am::import::ResearchLevel::inventory);
  for (const auto& o : inventory.at("objects")) {
    EXPECT_EQ(o.at("status"), "analyzed");
  }
  const auto report = run();
  EXPECT_EQ(opens, 0);
  ASSERT_EQ(report.at("volume_sets").size(), 1);
  EXPECT_EQ(report.at("volume_sets")[0].at("confirmed"), false);
  for (const auto& o : report.at("objects")) {
    if (o.at("kind") == "file") {
      EXPECT_FALSE(o.contains("container"));
    }
  }
}
TEST_F(Analyze, MarkdownBoundsExamplesAndSchemaRejectsMissingReasonsAndVersions) {
  RecordProperty("req", "ADR-0029|SC-8|SC-13|SC-14");
  std::vector<zip_test::Entry> entries;
  for (unsigned i = 0; i < 31; ++i) {
    zip_test::Entry e;
    e.name = "../escape-" + std::to_string(i);
    entries.push_back(e);
  }
  write_zip(source / "unsafe.zip", entries);
  auto report = run();
  const auto md = text(request.output / "report.md");
  const auto begin = md.find("### unsafe_paths");
  ASSERT_NE(begin, std::string::npos);
  const auto end = md.find("\n## ", begin);
  const auto section = md.substr(begin, end - begin);
  std::size_t count = 0, p = 0;
  while ((p = section.find("\n- ", p)) != std::string::npos) {
    ++count;
    ++p;
  }
  EXPECT_EQ(count, 20);
  EXPECT_EQ(J::parse(text(AM_ANALYSIS_SCHEMA)), J::parse(am::analyze::schema_text()));
  auto self_cycle = report;
  self_cycle["objects"][1]["parent"] = self_cycle["objects"][1]["id"];
  EXPECT_FALSE(am::analyze::validate_report(self_cycle.dump()));
  auto two_cycle = report;
  two_cycle["objects"][0]["parent"] = two_cycle["objects"][1]["id"];
  two_cycle["objects"][1]["parent"] = two_cycle["objects"][0]["id"];
  EXPECT_FALSE(am::analyze::validate_report(two_cycle.dump()));
  report["version"] = 2;
  EXPECT_FALSE(am::analyze::validate_report(report.dump()));
  report["version"] = 1;
  for (auto& o : report["objects"]) {
    if (o.at("status") == "partial") {
      o.erase("reason");
    }
  }
  EXPECT_FALSE(am::analyze::validate_report(report.dump()));
}
#ifdef AM_ARCHIVE_FIXTURES
TEST_F(Analyze, HostUnavailableDoesNotPreventOtherFilesFromBeingAnalyzed) {
  RecordProperty("req", "ADR-0029|ADR-0040|SC-4|SC-14");
  write(source / "input.rar", text(fs::path(AM_ARCHIVE_FIXTURES) / "rar5" / "set.rar"));
  write(source / "z.bin", "abc");
  request.scan.hooks.archive_host.executable = work / "missing-host";
  const auto report = run();
  EXPECT_EQ(find(report, "input.rar").at("status"), "unavailable");
  EXPECT_EQ(find(report, "input.rar").at("reason"), "archive_host_unavailable");
  EXPECT_EQ(find(report, "z.bin").at("status"), "analyzed");
}
TEST_F(Analyze, CopySuffixFollowsTheProfileAndReusesEachSuccessfulOpening) {
  RecordProperty("req", "ADR-0029|SC-6|SC-13");
  const auto fixtures = fs::path(AM_ARCHIVE_FIXTURES) / "t044-copy-duplicates";
  write(source / "X.rar", text(fixtures / "X.rar"));
  write(source / "X (2).rar", text(fixtures / "X (2).rar"));
  const auto ordinary = run();
  EXPECT_TRUE(ordinary.at("volume_hypotheses").empty());
  request.scan.profile = take(am::application::load_import_profile("telegram"));
  unsigned opens = 0;
  request.scan.hooks.on_archive_open = [&](auto) { ++opens; };
  const auto telegram = run();
  EXPECT_EQ(opens, 2);
  ASSERT_EQ(telegram.at("volume_hypotheses").size(), 1);
  EXPECT_EQ(telegram.at("volume_hypotheses")[0].at("parts").size(), 2);
  bool found = false;
  for (const auto& p : telegram.at("problems")) {
    if (p.at("category") == "volume_hint_rejected") {
      found = true;
      EXPECT_EQ(p.at("needs_decision"), false);
    }
  }
  EXPECT_TRUE(found);
}
TEST_F(Analyze, NestedHostEntryHashesComeFromTheFixtureAndInvalidateTheirParentCache) {
  RecordProperty("req", "ADR-0029|SC-4|SC-5|SC-13");
  zip_test::Entry nested;
  nested.name = "nested.7z";
  nested.data = text(fs::path(AM_ARCHIVE_FIXTURES) / "7z-solid" / "set.7z");
  write_zip(source / "outer.zip", {nested});
  write(source / "unchanged.bin", "abc");
  const auto report = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(find(report, "outer.zip!/nested.7z").at("handler"), "archive_host");
  const auto cases = J::parse(text(fs::path(AM_ARCHIVE_FIXTURES) / "cases.json"));
  for (const auto& c : cases.at("cases")) {
    if (c.at("name") == "7z-solid") {
      for (const auto& [path, expected] : c.at("files").items()) {
        EXPECT_EQ(find(report, "outer.zip!/nested.7z!/" + path).at("sha256"), expected.at("sha256"));
      }
    }
  }
  request.reuse = request.output / "report.json";
  request.handler_versions["archive_host"] = "test-change";
  std::set<fs::path> opened;
  request.scan.hooks.on_open = [&](const auto& p, bool) { opened.insert(p.filename()); };
  const auto changed = run(am::import::ResearchLevel::deep);
  EXPECT_TRUE(opened.contains("outer.zip"));
  EXPECT_FALSE(opened.contains("unchanged.bin"));
  EXPECT_FALSE(find(changed, "outer.zip").at("reused").get<bool>());
}
TEST_F(Analyze, HostCrashRemovesTemporaryFilesAndPreservesUnrelatedAnalysis) {
  RecordProperty("req", "ADR-0029|SC-4|SC-14|NFR-14.4.3");
  write(source / "input.7z", text(fs::path(AM_ARCHIVE_FIXTURES) / "7z-solid" / "set.7z"));
  write(source / "ordinary.bin", "abc");
  const auto executable = work / ("crash" + fs::path(AM_ARCHIVE_FAKE_PATH).extension().string());
  fs::copy_file(AM_ARCHIVE_FAKE_PATH, executable);
  request.scan.hooks.archive_host.executable = executable;
  const auto report = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(find(report, "input.7z").at("status"), "unavailable");
  EXPECT_EQ(find(report, "ordinary.bin").at("sha256"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}
TEST_F(Analyze, SampleReadFailureMarksTheContainerAndContinuesWithOtherSources) {
  RecordProperty("req", "ADR-0029|SC-4|SC-14|NFR-14.4.3");
  write(source / "input.7z", text(fs::path(AM_ARCHIVE_FIXTURES) / "t043-zip-in-7z" / "set.7z"));
  write(source / "ordinary.bin", "abc");
  request.scan.hooks.on_archive_read = [](const auto&, auto) {
    throw am::Error::make(am::Errc::io_error, "Injected sample read failure").id("am.archive.host_failed");
  };
  const auto report = run();
  EXPECT_EQ(find(report, "input.7z").at("status"), "unavailable");
  EXPECT_EQ(find(report, "ordinary.bin").at("status"), "analyzed");
  EXPECT_EQ(report.at("completeness"), "incomplete");
}
TEST_F(Analyze, SampleReadLimitMakesTheHostContainerIncompleteWithoutClaimingExtractionSuccess) {
  RecordProperty("req", "ADR-0029|SC-4|SC-14|K-37");
  write(source / "input.7z", text(fs::path(AM_ARCHIVE_FIXTURES) / "t043-zip-in-7z" / "set.7z"));
  request.scan.profile.settings["limits"]["max_unpacked_bytes"] = 1;
  const auto report = run();
  EXPECT_EQ(find(report, "input.7z").at("status"), "incomplete");
  EXPECT_EQ(find(report, "input.7z").at("limit"), "max_unpacked_bytes");
  EXPECT_EQ(report.at("completeness"), "incomplete");
}
#endif
TEST_F(Analyze, Nested3mfUsesTheOpenedZipReaderAndInvalidatesTheWholeContainer) {
  RecordProperty("req", "ADR-0029|SC-4|SC-5|SC-13");
  zip_test::Entry model;
  model.name = "3D/3dmodel.model";
  model.data = "abc";
  const auto project = zip_test::build({model});
  zip_test::Entry nested;
  nested.name = "project.3mf";
  nested.data.assign(reinterpret_cast<const char*>(project.bytes.data()), project.bytes.size());
  write_zip(source / "outer.zip", {nested});
  write(source / "unchanged.bin", "abc");
  const auto report = run(am::import::ResearchLevel::deep);
  EXPECT_EQ(find(report, "outer.zip!/project.3mf").at("handler"), "3mf");
  EXPECT_EQ(find(report, "outer.zip!/project.3mf").at("basis"), "signature");
  EXPECT_EQ(find(report, "outer.zip!/project.3mf!/3D/3dmodel.model").at("sha256"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  request.reuse = request.output / "report.json";
  unsigned opens = 0;
  request.scan.hooks.on_open = [&](auto, bool) { ++opens; };
  run(am::import::ResearchLevel::deep);
  EXPECT_EQ(opens, 0);
  request.reuse = request.output / "report.json";
  request.handler_versions["3mf"] = "test-change";
  const auto changed = run(am::import::ResearchLevel::deep);
  EXPECT_FALSE(find(changed, "outer.zip").at("reused").get<bool>());
  EXPECT_TRUE(find(changed, "unchanged.bin").at("reused").get<bool>());
}
}  // namespace
