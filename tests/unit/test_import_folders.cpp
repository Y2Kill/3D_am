#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>

#include "am/application/import_service.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/import/run.hpp"
#include "am/services/import/plan_view.hpp"
#include "zip_builder.hpp"

namespace {
namespace fs = std::filesystem;
namespace imp = am::import;
using J = imp::PlanJson;
template <class T>
T take(am::Result<T> result) {
  if (!result) throw std::runtime_error(am::to_log_string(result.error()));
  return std::move(*result);
}
void take(am::Result<void> result) {
  if (!result) throw std::runtime_error(am::to_log_string(result.error()));
}
void write(const fs::path& file, std::string_view bytes = "v 1 2 3\n") {
  fs::create_directories(file.parent_path());
  std::ofstream out(file, std::ios::binary);
  out << bytes;
  if (!out) throw std::runtime_error("Fixture write failed");
}
std::string zip(const std::vector<zip_test::Entry>& entries = {{"model.obj", "v 1 2 3\n"}}) {
  const auto data = zip_test::build(entries).bytes;
  return {reinterpret_cast<const char*>(data.data()), data.size()};
}
class ImportFolders : public testing::Test {
 protected:
  fs::path work = test_scratch::directory(test_scratch::project() / ".cache/t111/tests") / am::Uuid::v4().to_string();
  fs::path root = work / "source";
  imp::ScanRequest request;
  static J execute(const fs::path& file, const fs::path& library) {
    am::library::OpenOptions open;
    open.capabilities.emplace();
    open.capabilities->mode = am::repository::StorageMode::full;
    auto service = take(am::application::JobService::open(library, {}, open));
    auto queued = take(imp::enqueue_run(service.catalog(), file));
    take(service.run());
    return take(imp::run_summary(service.catalog(), queued));
  }
  void SetUp() override {
    RecordProperty("req", "ADR-0055");
    fs::create_directories(root);
    request.roots = {root};
    request.profile = take(am::application::load_import_profile("folders"));
  }
};

TEST_F(ImportFolders, ProfileTable) {
  for (const auto* name : {"own", "parts", "mixed", "archives", "context", "loose"}) {
    SCOPED_TRACE(name);
    const auto path = test_scratch::project() / "tests/fixtures/import-folders" / (std::string(name) + ".json");
    const auto fixture = J::parse(std::ifstream(path));
    auto folder = root / name;
    request.roots = {folder};
    for (const auto* kind : {"models", "archives", "other"})
      for (const auto& item : fixture.value(kind, std::vector<std::string>{})) {
        const auto file = folder / fs::path(std::u8string(item.begin(), item.end()));
        if (std::string_view(kind) == "models") write(file);
        else if (std::string_view(kind) == "archives") write(file, zip());
        else write(file, file.extension() == ".pdf" ? "%PDF-1.7" : "\x89PNG\r\n\x1a\n");
      }
    auto inventory = take(imp::scan_sources(request));
    std::size_t outside = 0;
    for (const auto& detail : inventory.boundaries) outside += detail.outside_files;
    EXPECT_EQ(outside, fixture.value("outside", 0u));
    auto plan = take(imp::scan(request));
    take(imp::validate_plan(plan));
    const auto& candidates = plan.value.at("candidates");
    ASSERT_EQ(candidates.size(), fixture.at("expect").size());
    for (const auto& c : candidates) {
      EXPECT_EQ(c.at("confidence"), fixture.at("expect").at(c.at("base_path").get<std::string>()));
      const auto it = std::find_if(inventory.boundaries.begin(), inventory.boundaries.end(),
                                   [&](const auto& d) { return c.at("id") == d.candidate; });
      ASSERT_NE(it, inventory.boundaries.end());
      if (std::string_view(name) == "archives") {
        EXPECT_EQ(it->reason, imp::BoundaryReason::multiple_archives);
        EXPECT_EQ(it->archive_bases, 2u);
      }
      if (c.at("base_path") == "category/sub/C") {
        const auto& sources = c.at("context").at("sources");
        ASSERT_EQ(sources.size(), 2u);
        EXPECT_EQ(sources[0]["name"], "category");
        EXPECT_EQ(sources[1]["name"], "sub");
        EXPECT_EQ(sources[1]["confirmed"], false);
      }
      if (std::string_view(name) == "own") EXPECT_EQ(c.at("entries").size(), 4u);
    }
  }
}

TEST_F(ImportFolders, MixedDepthAndLooseArchives) {
  for (int i = 0; i < 10; ++i) write(root / std::to_string(i) / "model.obj");
  for (int i = 0; i < 19; ++i) write(root / ("archive" + std::to_string(i) + ".zip"), zip());
  auto plan = take(imp::scan(request));
  take(imp::validate_plan(plan));
  const auto& candidates = plan.value.at("candidates");
  ASSERT_EQ(candidates.size(), 29u);
  EXPECT_EQ(std::count_if(candidates.begin(), candidates.end(), [](const auto& c) { return c.at("confidence") == "low"; }), 19);
}

TEST_F(ImportFolders, EmptyUnavailableAndNonPayload) {
  fs::create_directories(root / "empty");
  write(root / "closed/a.obj");
  write(root / "fake.stl", "%PDF-1.7");
  request.hooks.before_io = [](const auto& p, imp::ScanIo io) -> am::Result<void> {
    if (p.filename() == "closed" && io == imp::ScanIo::enumerate)
      return am::Error::make(am::Errc::io_error, "Injected failure");
    return {};
  };
  auto plan = take(imp::scan(request));
  take(imp::validate_plan(plan));
  EXPECT_TRUE(plan.value.at("candidates").empty());
  EXPECT_EQ(plan.value.at("scan").at("counts").at("unavailable"), 1);
  EXPECT_EQ(plan.value.at("scan").at("completeness"), "incomplete");
}

TEST_F(ImportFolders, ReadyAndVolumesStayWhole) {
  write(root / "A/a.obj");
  write(root / "B/b.obj");
  write(root / "set.7z.001", "part1");
  write(root / "set.7z.002", "part2");
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-minimal/asset.zip", root / "ready.zip");
  auto plan = take(imp::scan(request));
  take(imp::validate_plan(plan));
  const auto& candidates = plan.value.at("candidates");
  ASSERT_EQ(candidates.size(), 4u);
  EXPECT_EQ(candidates[2].at("kind"), "ready_asset");
  EXPECT_EQ(candidates[3].at("volume_sets").at(0).at("members").size(), 2u);
}

TEST_F(ImportFolders, LooseRequiresIndependentConfirmation) {
  write(root / "A/model.obj");
  write(root / "B/model.obj");
  write(root / "loose.obj");
  auto plan = take(imp::scan(request));
  auto& candidates = plan.value.at("candidates");
  ASSERT_EQ(candidates.size(), 3u);
  EXPECT_EQ(candidates[0]["action"], "import");
  EXPECT_EQ(candidates[1]["action"], "import");
  EXPECT_EQ(candidates[2]["action"], "ask");
  const auto file = work / "plan.json";
  write(file, imp::serialize_plan(plan));
  const auto library = work / "library";
  take(am::library::Library::init(library));
  const auto outcome = execute(file, library);
  const auto& rows = outcome.at("candidates");
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[0].at("status"), "created") << rows.dump();
  EXPECT_EQ(rows[1].at("status"), "created") << rows.dump();
  EXPECT_EQ(rows[2].at("status"), "deferred") << rows.dump();

  // Resolving the last encoding question must never implicitly confirm a loose boundary.
  candidates[2]["reasons"].push_back("name_encoding_ambiguous");
  auto view = take(imp::parse_plan_view(imp::serialize_plan(plan)));
  EXPECT_EQ(view.candidates()[2].action, imp::CandidateAction::ask);
  request.profile = take(am::application::load_import_profile("telegram"));
  const auto old = take(imp::scan(request));
  for (const auto& c : old.value.at("candidates")) EXPECT_EQ(c.at("action"), "import");
}
}  // namespace
