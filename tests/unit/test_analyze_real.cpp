#include <gtest/gtest.h>

#include <map>
#include <fstream>
#include "am/storage/archive/host_input.hpp"

#include "../support/scratch.hpp"
#include "am/application/import_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/services/analyze/analyze.hpp"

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
bool same_volume(const fs::path& file, const J& volume) {
  return fs::file_size(am::paths::native(file)) == volume.at("size_bytes").get<std::uint64_t>() &&
         take(am::archive::hash_archive_file(file)) == volume.at("sha256").get<std::string>();
}

// A8-013: never rely on length alone. This test uses no private sources.
TEST(AnalyzeIdentity, SameSizeReplacement) {
  RecordProperty("req", "ADR-0029|SC-4");
  const auto file = test_scratch::directory(AM_ANALYSIS_ROOT) / "volume";
  std::ofstream(am::paths::native(file), std::ios::binary) << "abc";
  const J volume{{"size_bytes", 3}, {"sha256", take(am::archive::hash_archive_file(file))}};
  ASSERT_TRUE(same_volume(file, volume));
  std::ofstream(am::paths::native(file), std::ios::binary) << "abd";
  EXPECT_FALSE(same_volume(file, volume));
}

void real(std::string_view id) {
  std::ifstream in(AM_ARCHIVE_REAL_REGISTRY);
  const auto registry = J::parse(in);
  const auto at = std::find_if(registry.at("entries").begin(), registry.at("entries").end(),
                               [&](const auto& entry) { return entry.at("id").template get<std::string>() == id; });
  ASSERT_NE(at, registry.at("entries").end());
  const auto& entry = *at;
  EXPECT_NE(entry.at("purpose").get<std::string>().find("analyze"), std::string::npos);
  auto path = registry.at("roots").at(entry.at("root").get<std::string>()).get<std::string>();
#ifndef _WIN32
  if (path.starts_with("D:/")) {
    path = "/mnt/d/" + path.substr(3);
  }
#endif
  const auto root = fs::path(std::u8string(path.begin(), path.end()));
  if (!fs::is_directory(root)) {
    GTEST_SKIP() << "Registered private collection is absent; originals are never copied";
  }
  am::analyze::Request request;
  request.scan.profile = take(am::application::load_import_profile());
  request.level = am::import::ResearchLevel::structure;
  const auto work = test_scratch::directory(AM_ANALYSIS_ROOT);
  request.output = work / "report";
  std::vector<fs::file_time_type> times;
  for (const auto& volume : entry.at("volumes")) {
    const auto name = volume.at("path").get<std::string>();
    const auto file = root / fs::path(std::u8string(name.begin(), name.end()));
    if (!fs::is_regular_file(am::paths::native(file))) {
      GTEST_SKIP() << "Registered archive is absent";
    }
    if (!same_volume(file, volume)) {
      GTEST_SKIP() << "Registered source identity changed";
    }
    request.scan.roots.push_back(file);
    times.push_back(fs::last_write_time(am::paths::native(file)));
  }
  request.scan.hooks.on_open = [](auto, bool writable) { EXPECT_FALSE(writable); };
  const auto result = am::analyze::run(request);
  ASSERT_TRUE(result) << am::to_log_string(result.error());
  std::ifstream report_file(am::paths::native(request.output / "report.json"), std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(report_file), {}};
  ASSERT_TRUE(am::analyze::validate_report(bytes));
  const auto report = J::parse(bytes);
  std::map<std::string, std::string> sources;
  for (const auto& o : report.at("objects")) {
    sources[o.at("id").get<std::string>()] = o.at("source");
  }
  std::size_t entries = 0, files = 0;
  std::uint64_t declared = 0;
  for (const auto& o : report.at("objects")) {
    if (o.at("source") == "archive" && sources.at(o.at("parent").get<std::string>()) == "filesystem") {
      ++entries;
      if (o.at("kind") == "file") {
        ++files;
      }
      declared += std::stoull(o.value("size", std::string("0")));
    }
  }
  EXPECT_EQ(entries, entry.at("expected").at("entries").get<std::size_t>());
  EXPECT_EQ(files, entry.at("expected").at("files").get<std::size_t>());
  EXPECT_EQ(declared, entry.at("expected").at("declared_bytes").get<std::uint64_t>());
  if (request.scan.roots.size() > 1) {
    ASSERT_EQ(report.at("volume_sets").size(), 1);
    EXPECT_TRUE(report.at("volume_sets")[0].at("confirmed").get<bool>());
    EXPECT_EQ(report.at("volume_sets")[0].at("members").size(), request.scan.roots.size());
  }
  for (std::size_t i = 0; i < times.size(); ++i) {
    EXPECT_EQ(fs::last_write_time(am::paths::native(request.scan.roots[i])), times[i]);
  }
  const auto artifact = test_scratch::artifact(AM_ANALYSIS_REPORTS);
  std::ofstream(artifact / "real.json", std::ios::binary) << bytes;
}
TEST(AnalyzeReal, Rar5ElevenVolumes) {
  RecordProperty("req", "ADR-0029|SC-6|ADR-0040");
  real("s1-rar5-eleven-volumes");
}
TEST(AnalyzeReal, Rar5ZipTail) {
  RecordProperty("req", "ADR-0029|SC-4|SC-5|ADR-0040");
  real("s1-rar5-zip-tail");
}
TEST(AnalyzeReal, SevenZipSplit) {
  RecordProperty("req", "ADR-0029|SC-6|ADR-0040");
  real("s1-sevenzip-split");
}
TEST(AnalyzeReal, Rar4) {
  RecordProperty("req", "ADR-0029|SC-4|ADR-0040");
  real("s1-rar4");
}
}  // namespace
