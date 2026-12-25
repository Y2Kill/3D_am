#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>

#include "am/application/import_service.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/import/draft.hpp"
#include "am/services/import/plan_view.hpp"
#include "am/services/import/run.hpp"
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

std::string node_id(const imp::ImportDraft& draft, std::string_view path) {
  for (const auto& n : draft.inventory().value.at("nodes"))
    if (n.at("path").get_ref<const std::string&>() == path) return n.at("id");
  throw std::runtime_error("Missing fixture node");
}
const J& by_base(const imp::ImportDraft& draft, std::string_view path) {
  for (const auto& c : draft.inventory().value.at("candidates"))
    if (c.at("base_path").get_ref<const std::string&>() == path) return c;
  throw std::runtime_error("Missing fixture candidate");
}
J saved(const imp::ImportDraft& draft) { return take(draft.plan()).value; }

TEST_F(ImportFolders, PayloadTypesAndRegroup) {
  write(root / "A/a.fbx", "Kaydara FBX Binary");
  write(root / "B/b.step", "ISO-10303-21;");
  write(root / "C/c.lys", "slicer");
  write(root / "D/d.obj");
  const auto plan = take(imp::scan(request));
  take(imp::validate_plan(plan));
  EXPECT_EQ(plan.value.at("scan").at("completeness"), "complete");
  const auto& initial = plan.value.at("candidates");
  ASSERT_EQ(initial.size(), 4u);
  for (std::size_t i = 0; i < initial.size(); ++i)
    EXPECT_EQ(initial[i].at("base_path"), std::string(1, "ABCD"[i]));

  write(root / "E/ole.LYS", "\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1");
  write(root / "F/model.GLB", "glTF");
  write(root / "G/alias.StP", "ISO-10303-21;");
  write(root / "H/file.PLY", "ply");
  write(root / "docs/fake.stl", "%PDF-1.7");
  write(root / "docs/image.jpg", "unknown");
  write(root / "junk/desktop.ini");  // Recognized OBJ text, excluded by the desktop.ini rule.
  write(root / "junk/._part.fbx", std::string_view("\x00\x05\x16\x07", 4));
  auto draft = take(imp::ImportDraft::create(request));
  fs::rename(root, work / "offline");
  auto check = [&] {
    ASSERT_EQ(saved(draft).at("candidates").size(), 8u);
    for (const auto* base : {"A", "B", "C", "D", "E", "F", "G", "H"})
      EXPECT_EQ(by_base(draft, base).at("entries").size(), 1u);
    std::size_t outside = 0;
    for (const auto& d : draft.inventory().boundaries) outside += d.outside_files;
    EXPECT_EQ(outside, 4u);
  };
  check();
  using B = imp::BoundaryEdit;
  const std::array dirs{node_id(draft, "")};
  EXPECT_FALSE(draft.change_boundaries(B::merge, std::array{node_id(draft, "junk")}));
  take(draft.change_boundaries(B::merge, dirs));
  EXPECT_EQ(by_base(draft, "").at("entries").size(), 12u);
  take(draft.change_boundaries(B::split, dirs));
  check();
  take(draft.change_boundaries(B::attach_to_parent, std::array{node_id(draft, "E")}));
  ASSERT_EQ(saved(draft).at("candidates").size(), 1u);
  EXPECT_EQ(by_base(draft, "").at("entries").size(), 12u);
  take(draft.undo());
  check();
}

TEST_F(ImportFolders, PayloadExtensionsAreProfileSettings) {
  write(root / "custom/item.custom", "unknown");
  EXPECT_TRUE(take(imp::scan(request)).value.at("candidates").empty());
  auto& extensions = request.profile.settings["boundaries"]["payload_extensions"];
  extensions = J::array({"CUSTOM", "txt"});
  write(root / "text/one.txt", "unknown");
  write(root / "model/two.glb", "unknown");
  const auto plan = take(imp::scan(request));
  ASSERT_EQ(plan.value.at("candidates").size(), 1u);
  EXPECT_EQ(plan.value.at("candidates")[0].at("base_path"), "custom");
  extensions = "custom";
  EXPECT_FALSE(imp::validate_profile(request.profile));
}

TEST_F(ImportFolders, CustomPayloadStrategyKeepsLooseQuestionsIndependent) {
  const auto profile = work / "studio.toml";
  write(profile, "id = \"studio\"\nversion = 1\n[boundaries]\ncandidate = \"payload_dir\"\n");
  const auto path = profile.u8string();
  request.profile = take(am::application::load_import_profile(std::string(path.begin(), path.end())));
  request.hash_inputs = true;
  write(root / "A/a.fbx", "unknown FBX");
  write(root / "B/b.step", "unknown STEP");
  zip_test::Entry legacy{"\xe9.stl", "encoded payload"};
  legacy.flags = 0;
  write(root / "loose.zip", zip({legacy}));
  auto review = take(imp::ImportDraft::create(request));
  ASSERT_EQ(review.inventory().value.at("candidates").size(), 3u);
  EXPECT_EQ(by_base(review, "")["confidence"], "low");
  take(review.choose_encoding(node_id(review, "loose.zip"), "cp437"));
  EXPECT_EQ(by_base(review, "")["action"], "ask");
  const auto pending = take(review.plan());
  const auto parsed = take(imp::parse_plan_view(imp::serialize_plan(pending)));
  EXPECT_EQ(parsed.candidates().back().action, imp::CandidateAction::ask);
  auto legacy_request = request;
  legacy_request.profile = take(am::application::load_import_profile("telegram"));
  auto old = take(imp::scan(legacy_request));
  auto& encoding = old.value.at("archives").at(0).at("name_encoding");
  encoding["basis"] = "user";
  encoding["chosen"] = "cp437";
  const auto legacy_view = take(imp::parse_plan_view(imp::serialize_plan(old)));
  EXPECT_EQ(legacy_view.candidates().back().action, imp::CandidateAction::import);

  const std::array dirs{node_id(review, "")};
  take(review.change_boundaries(imp::BoundaryEdit::merge, dirs));
  take(review.change_boundaries(imp::BoundaryEdit::split, dirs));
  ASSERT_EQ(review.inventory().value.at("candidates").size(), 3u);
  EXPECT_EQ(by_base(review, "")["action"], "ask");
  const std::string id = by_base(review, "").at("id");
  EXPECT_FALSE(review.set_action(id, imp::DraftAction::import));
  take(review.confirm_boundary(id));
  EXPECT_EQ(by_base(review, "")["action"], "import");

  const auto library = work / "library", file = work / "plan.json";
  take(am::library::Library::init(library));
  write(file, imp::serialize_plan(take(review.plan())));
  const auto rows = execute(file, library).at("candidates");
  ASSERT_EQ(rows.back().at("status"), "created") << rows.dump();
  request.library = library;
  request.skip_identical = true;
  auto matched = take(imp::ImportDraft::create(request));
  const auto& loose = by_base(matched, "");
  ASSERT_NE(loose.at("matches").dump().find("sha256_input"), std::string::npos);
  EXPECT_EQ(loose.at("action"), "ask");
  take(matched.rematch());
  EXPECT_EQ(by_base(matched, "")["action"], "ask");
}

TEST_F(ImportFolders, ExcludedVolumeFollowsItsSet) {
  write(root / "A/a.obj");
  write(root / "B/b.obj");
  write(root / "set.7z.001", "part1");
  write(root / "set.7z.002", std::string_view("\x00\x05\x16\x07", 4));
  auto draft = take(imp::ImportDraft::create(request));
  auto check = [&] {
    const auto& loose = by_base(draft, "");
    ASSERT_EQ(loose.at("entries").size(), 2u);
    EXPECT_EQ(loose.at("entries")[1].at("decision"), "exclude");
    EXPECT_EQ(loose.at("volume_sets")[0].at("members").size(), 2u);
    for (const auto& detail : draft.inventory().boundaries) EXPECT_EQ(detail.outside_files, 0u);
    EXPECT_EQ(saved(draft).at("candidates").size(), 3u);
  };
  check();
  const std::array dirs{node_id(draft, "")};
  take(draft.change_boundaries(imp::BoundaryEdit::merge, dirs));
  take(draft.change_boundaries(imp::BoundaryEdit::split, dirs));
  check();
}

TEST_F(ImportFolders, DraftCandidateAndEntryUndo) {
  write(root / "A/a.obj");
  write(root / "B/b.obj");
  write(root / "loose.obj");
  auto draft = take(imp::ImportDraft::create(request));
  const auto original = saved(draft);
  EXPECT_FALSE(draft.undo());
  const std::string key = by_base(draft, "").at("id");
  const auto file = node_id(draft, "loose.obj");
  EXPECT_FALSE(draft.rename(key, "   "));
  EXPECT_FALSE(draft.set_action(key, imp::DraftAction::import));
  EXPECT_FALSE(draft.set_entry(key, file, imp::EntryEdit::expand));
  EXPECT_FALSE(draft.set_entry(key, node_id(draft, "A/a.obj"), imp::EntryEdit::include));
  EXPECT_EQ(saved(draft), original);
  auto revert = [&] {
    take(draft.undo());
    EXPECT_EQ(saved(draft), original);
  };
  take(draft.rename(key, "Custom"));
  EXPECT_EQ(by_base(draft, "")["title_hint"], "Custom");
  revert();
  take(draft.set_action(key, imp::DraftAction::skip));
  EXPECT_EQ(by_base(draft, "")["action"], "skip");
  revert();
  take(draft.confirm_boundary(key));
  EXPECT_EQ(by_base(draft, "")["action"], "import");
  revert();
  take(draft.set_entry(key, file, imp::EntryEdit::exclude));
  EXPECT_EQ(by_base(draft, "")["entries"][0]["decision"], "exclude");
  revert();
  take(draft.set_entry(key, file, imp::EntryEdit::exclude));
  take(draft.set_entry(key, file, imp::EntryEdit::include));
  EXPECT_EQ(by_base(draft, "")["entries"][0]["decision"], "include");
  take(draft.undo());
  EXPECT_EQ(by_base(draft, "")["entries"][0]["decision"], "exclude");
  take(draft.set_action(key, imp::DraftAction::skip));
  take(draft.confirm_boundary(key));
  take(draft.set_action(key, imp::DraftAction::import));
  EXPECT_EQ(by_base(draft, "")["action"], "import");
  take(draft.undo());
  EXPECT_EQ(by_base(draft, "")["action"], "skip");
}

TEST_F(ImportFolders, DraftGroupDecisionsAreAtomic) {
  write(root / "A/a.obj");
  write(root / "B/b.obj");
  for (int i = 0; i < 19; ++i) write(root / ("loose" + std::to_string(i) + ".zip"), zip());
  auto draft = take(imp::ImportDraft::create(request));
  fs::rename(root, work / "offline");
  std::vector<std::string> ids;
  for (const auto& c : draft.inventory().value.at("candidates"))
    if (c.at("confidence") == "low") ids.push_back(c.at("id"));
  ASSERT_EQ(ids.size(), 19u);
  const auto initial = saved(draft);
  const std::string neighbor = by_base(draft, "A").at("id");
  auto check = [&](std::string_view action) {
    const auto plan = saved(draft);
    ASSERT_EQ(plan.at("candidates").size(), 21u);
    for (const auto& c : plan.at("candidates"))
      if (c.at("confidence") == "low") EXPECT_EQ(c.at("action").get<std::string>(), action);
    EXPECT_EQ(by_base(draft, "A"), initial.at("candidates")[0]);
    EXPECT_EQ(by_base(draft, "B"), initial.at("candidates")[1]);
  };
  using Action = imp::DraftAction;
  const std::array invalid{ids.front(), std::string("missing"), ids.back()};
  EXPECT_FALSE(draft.confirm_boundary(std::vector<std::string>{}));
  EXPECT_FALSE(draft.confirm_boundary(invalid));
  EXPECT_FALSE(draft.set_action(invalid, Action::skip));
  EXPECT_FALSE(draft.set_action(ids.front(), Action::import));
  take(draft.set_action(neighbor, Action::skip));
  EXPECT_FALSE(draft.set_action(std::array{neighbor, ids.front()}, Action::import));
  EXPECT_EQ(by_base(draft, "A").at("action"), "skip");
  take(draft.undo());
  EXPECT_EQ(saved(draft), initial);
  EXPECT_FALSE(draft.undo());

  take(draft.confirm_boundary(ids));
  check("import");
  EXPECT_FALSE(draft.set_action(invalid, Action::skip));
  check("import");
  take(draft.undo());
  EXPECT_EQ(saved(draft), initial);
  EXPECT_FALSE(draft.undo());
  EXPECT_FALSE(draft.set_action(ids, Action::import));

  take(draft.set_action(ids, Action::skip));
  check("skip");
  take(draft.undo());
  EXPECT_EQ(saved(draft), initial);
  take(draft.set_action(ids, Action::skip));
  take(draft.confirm_boundary(ids));
  check("skip");
  take(draft.set_action(ids, Action::import));
  check("import");
  EXPECT_FALSE(draft.confirm_boundary(invalid));
  take(draft.undo());
  check("skip");
}

TEST_F(ImportFolders, DraftAtomicBoundariesAndExecution) {
  for (const auto* group : {"group1", "group2"}) {
    write(root / group / "A/a.obj");
    write(root / group / "B/b.obj");
    write(root / group / "poster.png", "sidecar");
  }
  write(root / "other/unchanged.obj");
  auto draft = take(imp::ImportDraft::create(request));
  const auto one = node_id(draft, "group1"), two = node_id(draft, "group2");
  const auto a = node_id(draft, "group1/A"), obj = node_id(draft, "group1/A/a.obj");
  const std::string neighbor = by_base(draft, "other").at("id");
  const std::string old = by_base(draft, "group1/A").at("id");
  take(draft.rename(neighbor, "Unchanged"));
  take(draft.set_action(neighbor, imp::DraftAction::skip));
  take(draft.rename(old, "Reset me"));
  take(draft.set_entry(old, obj, imp::EntryEdit::exclude));
  const auto original = saved(draft);
  using B = imp::BoundaryEdit;
  EXPECT_FALSE(draft.change_boundaries(B::merge, std::array{one, obj}));
  EXPECT_FALSE(draft.change_boundaries(B::merge, std::array{one, a}));
  EXPECT_FALSE(draft.change_boundaries(B::split, std::array{one, node_id(draft, "other")}));
  EXPECT_FALSE(draft.change_boundaries(B::attach_to_parent, std::array{node_id(draft, "")}));
  EXPECT_EQ(saved(draft), original);
  take(draft.change_boundaries(B::attach_to_parent, std::array{a}));
  EXPECT_EQ(by_base(draft, "group1").at("entries").size(), 3u);
  take(draft.undo());
  EXPECT_EQ(saved(draft), original);
  const auto merged = take(draft.change_boundaries(B::merge, std::array{one, two}));
  EXPECT_EQ(merged.created.size(), 2u);
  EXPECT_EQ(merged.reset_candidates, std::vector<std::string>{old});
  EXPECT_EQ(by_base(draft, "group1")["entries"][0]["decision"], "exclude");
  EXPECT_EQ(by_base(draft, "other").at("id"), neighbor);
  EXPECT_EQ(by_base(draft, "other").at("title_hint"), "Unchanged");
  EXPECT_EQ(by_base(draft, "other").at("action"), "skip");
  take(draft.undo());
  EXPECT_EQ(saved(draft), original);
  take(draft.change_boundaries(B::merge, std::array{one, two}));
  const std::string key = by_base(draft, "group1").at("id");
  take(draft.rename(key, "Combined"));
  const auto before = saved(draft);
  const auto split = take(draft.change_boundaries(B::split, std::array{one, two}));
  EXPECT_EQ(split.created.size(), 4u);
  EXPECT_EQ(by_base(draft, "group1/A")["entries"][0]["decision"], "exclude");
  EXPECT_EQ(saved(draft)["candidates"].size(), 5u);
  take(draft.undo());
  EXPECT_EQ(saved(draft), before);
  const auto file = work / "plan.json", library = work / "library";
  write(file, imp::serialize_plan(take(draft.plan())));
  take(am::library::Library::init(library));
  const auto rows = execute(file, library).at("candidates");
  ASSERT_EQ(rows.size(), 3u);
  ASSERT_EQ(rows[0].at("status"), "created") << rows.dump();
  ASSERT_EQ(rows[1].at("status"), "created") << rows.dump();
  EXPECT_EQ(rows[2].at("status"), "skipped");
  am::library::OpenOptions reading;
  reading.mode = am::library::Mode::read_only;
  auto catalog = take(am::catalog::Catalog::open(library, reading));
  auto snap = take(catalog.library().assets().snapshot(
      {catalog.library().config().library_id, rows[0].at("asset_id").get<std::string>()}));
  const auto& manifest = snap.manifest().known();
  EXPECT_EQ(manifest["asset"]["metadata"]["title"], "Combined");
  EXPECT_EQ(manifest["files"].size(), 2u);
  EXPECT_FALSE(manifest.contains("origin"));
}

TEST_F(ImportFolders, DraftNestedAndEncodingNeedNoSource) {
  zip_test::Entry legacy{"\xe9.stl", "model"};
  legacy.flags = 0;
  write(root / "A/a.zip", zip({{"inner.zip", zip({legacy})}}));
  write(root / "B/model.obj");
  std::size_t opens = 0;
  request.hooks.on_open = [&](const auto&, bool) { ++opens; };
  request.hooks.on_archive_open = [&](const auto&) { ++opens; };
  auto draft = take(imp::ImportDraft::create(request));
  const auto before = opens;
  ASSERT_GT(before, 0u);
  fs::rename(root, work / "offline");
  const std::string owner = by_base(draft, "A").at("id");
  const auto& facts = draft.inventory().value;
  ASSERT_EQ(facts.at("archives").size(), 2u);
  const std::string inner = facts.at("archives")[1].at("entry");
  auto options = take(draft.encoding_options(inner));
  ASSERT_FALSE(options.empty());
  EXPECT_FALSE(options[0].at("sample").empty());
  const auto original = saved(draft);
  EXPECT_FALSE(draft.choose_encoding(inner, "invalid"));
  EXPECT_FALSE(draft.encoding_options("missing"));
  const auto choice = options[0].at("encoding").get<std::string>();
  take(draft.choose_encoding(inner, choice));
  EXPECT_EQ(saved(draft)["archives"][1]["name_encoding"]["basis"], "user");
  take(draft.undo());
  EXPECT_EQ(saved(draft), original);
  for (const auto op : {imp::EntryEdit::include, imp::EntryEdit::exclude, imp::EntryEdit::expand}) {
    take(draft.set_entry(owner, inner, op));
    EXPECT_EQ(saved(draft)["candidates"][0]["entries"][1]["decision"],
              op == imp::EntryEdit::include ? "include" : op == imp::EntryEdit::exclude ? "exclude" : "expand");
    take(draft.undo());
    EXPECT_EQ(saved(draft), original);
  }
  take(draft.choose_encoding(inner, choice));
  take(draft.set_entry(owner, inner, imp::EntryEdit::include));
  const std::array dirs{node_id(draft, "")};
  take(draft.change_boundaries(imp::BoundaryEdit::merge, dirs));
  auto merged = saved(draft);
  EXPECT_EQ(merged["archives"][1]["name_encoding"]["chosen"], choice);
  EXPECT_EQ(merged["candidates"][0]["entries"][2]["decision"], "include");
  take(draft.change_boundaries(imp::BoundaryEdit::split, dirs));
  EXPECT_EQ(saved(draft)["candidates"][0]["entries"][1]["decision"], "include");
  EXPECT_EQ(opens, before);
}

TEST_F(ImportFolders, RematchUsesCommittedGenerationAndCachedReadyManifest) {
  write(root / "A/one.obj");
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-minimal/asset.zip", root / "ready.zip");
  const auto library = work / "library", file = work / "plan.json";
  take(am::library::Library::init(library));
  request.library = library;
  request.hash_inputs = true;
  std::size_t opened = 0;
  request.hooks.on_open = [&](const auto&, bool) { ++opened; };
  auto draft = take(imp::ImportDraft::create(request));
  const auto before = opened;
  ASSERT_GT(before, 0u);
  ASSERT_TRUE(draft.matched_at());
  const auto stamp = *draft.matched_at();
  EXPECT_FALSE(stamp.library_id.empty());
  EXPECT_TRUE(take(draft.matches_current()));
  const auto initial = take(draft.plan());
  ASSERT_EQ(initial.value.at("candidates").size(), 2u);
  const std::string model = by_base(draft, "A").at("id"), ready = by_base(draft, "").at("id");
  take(draft.rename(model, "My decision"));
  take(draft.set_action(model, imp::DraftAction::import));
  take(draft.set_action(ready, imp::DraftAction::skip));
  EXPECT_TRUE(take(draft.matches_current()));
  write(file, imp::serialize_plan(initial));
  const auto rows = execute(file, library).at("candidates");
  ASSERT_EQ(rows.size(), 2u);
  ASSERT_EQ(rows[0].at("status"), "created") << rows.dump();
  ASSERT_EQ(rows[1].at("status"), "imported") << rows.dump();
  fs::rename(root, work / "offline");
  EXPECT_FALSE(take(draft.matches_current()));
  std::stop_source cancel;
  cancel.request_stop();
  auto old = saved(draft);
  EXPECT_FALSE(draft.rematch(cancel.get_token()));
  EXPECT_EQ(saved(draft), old);
  auto change = take(draft.rematch());
  EXPECT_EQ(change.new_matches, (std::vector<std::string>{model, ready}));
  EXPECT_EQ(change.exact_after_decision, change.new_matches);
  EXPECT_GT(draft.matched_at()->index_generation, stamp.index_generation);
  EXPECT_TRUE(take(draft.matches_current()));
  EXPECT_EQ(by_base(draft, "A").at("title_hint"), "My decision");
  EXPECT_EQ(by_base(draft, "A").at("action"), "import");
  const auto& asset = by_base(draft, "");
  EXPECT_EQ(asset.at("action"), "skip");
  EXPECT_NE(asset.at("matches").dump().find("same_revision_same_content"), std::string::npos);
  auto once = saved(draft);
  EXPECT_EQ(once.dump().find("_import_asset"), std::string::npos);
  const auto second = take(draft.rematch());
  EXPECT_TRUE(second.new_matches.empty());
  EXPECT_TRUE(second.exact_after_decision.empty());
  EXPECT_EQ(saved(draft), once);
  take(draft.set_entry(model, node_id(draft, "A/one.obj"), imp::EntryEdit::exclude));
  EXPECT_FALSE(take(draft.matches_current()));
  take(draft.undo());
  EXPECT_TRUE(take(draft.matches_current()));
  EXPECT_EQ(opened, before);
  fs::rename(library, work / "old-library");
  take(am::library::Library::init(library));
  EXPECT_FALSE(take(draft.matches_current()));
  EXPECT_TRUE(take(draft.rematch()).new_matches.empty());
  EXPECT_NE(draft.matched_at()->library_id, stamp.library_id);
  EXPECT_TRUE(by_base(draft, "A").at("matches").empty());
  EXPECT_EQ(opened, before);
}

TEST_F(ImportFolders, RematchIgnoresInactiveArchiveEntries) {
  const auto library = work / "library";
  take(am::library::Library::init(library));
  request.library = library;
  write(root / "model.obj");
  const auto file = work / "initial.json";
  write(file, imp::serialize_plan(take(imp::scan(request))));
  ASSERT_EQ(execute(file, library).at("candidates")[0]["status"], "created");
  const auto outer = work / "outer.zip";
  write(outer, zip({{"inner.zip", zip()}}));
  request.roots = {outer};
  auto draft = take(imp::ImportDraft::create(request));
  const auto& facts = draft.inventory().value;
  const std::string key = facts.at("candidates")[0]["id"];
  const std::string inner = facts.at("archives").at(1).at("entry");
  EXPECT_FALSE(facts.at("candidates")[0]["matches"].empty());
  take(draft.set_entry(key, inner, imp::EntryEdit::include));
  fs::rename(outer, work / "offline.zip");
  take(draft.rematch());
  EXPECT_TRUE(facts.at("candidates")[0]["matches"].empty());
  take(draft.set_entry(key, inner, imp::EntryEdit::expand));
  EXPECT_EQ(take(draft.rematch()).new_matches, std::vector<std::string>{key});
  EXPECT_TRUE(take(draft.matches_current()));
  EXPECT_EQ(saved(draft)["candidates"][0]["entries"][1]["decision"], "expand");
}

TEST(ImportAuditPeriodic, FolderBoundaries) {
  RecordProperty("req", "ADR-0055|NFR-14.4.3");
  const auto root = test_scratch::directory(test_scratch::project() / ".cache/t111/measure");
  for (int i = 0; i < 100; ++i) {
    const auto folder = root / std::to_string(i);
    fs::create_directories(folder);
    for (int j = 0; j < (i ? 999 : 998); ++j) {
      std::ofstream file(folder / (std::to_string(j) + ".obj"), std::ios::binary);
      file << "v 1 2 3\n";
      ASSERT_TRUE(file);
    }
  }
  imp::ScanRequest request;
  request.roots = {root};
  request.profile = take(am::application::load_import_profile("folders"));
  using Clock = std::chrono::steady_clock;
  auto start = Clock::now();
  auto draft = take(imp::ImportDraft::create(request));
  auto scanned = Clock::now();
  ASSERT_EQ(draft.inventory().value.at("nodes").size(), 100000u);
  ASSERT_EQ(draft.inventory().value.at("candidates").size(), 100u);
  const std::array dirs{node_id(draft, "")};
  const std::string candidate = by_base(draft, "0").at("id");
  const auto entry = node_id(draft, "0/0.obj");
  const auto rename_start = Clock::now();
  take(draft.rename(candidate, "Updated model"));
  const auto renamed = Clock::now();
  take(draft.set_entry(candidate, entry, imp::EntryEdit::exclude));
  const auto edited = Clock::now();
  EXPECT_EQ(by_base(draft, "0").at("title_hint"), "Updated model");
  EXPECT_EQ(by_base(draft, "0").at("entries")[0].at("decision"), "exclude");
  const auto merge_start = Clock::now();
  auto change = take(draft.change_boundaries(imp::BoundaryEdit::merge, dirs));
  const auto merged = Clock::now();
  EXPECT_EQ(change.created.size(), 1u);
  EXPECT_EQ(by_base(draft, "").at("entries").size(), 99899u);
  auto record = [&](const char* key, Clock::duration elapsed) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    RecordProperty(key, std::to_string(ms));
    std::cout << ' ' << key << '=' << ms;
  };
  std::cout << "100000 nodes:";
  record("scan_ms", scanned - start);
  record("rename_ms", renamed - rename_start);
  record("entry_ms", edited - renamed);
  record("merge_ms", merged - merge_start);
  std::cout << '\n';
}
}  // namespace
