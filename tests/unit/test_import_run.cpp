#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <barrier>
#include <future>
#include <sqlite3.h>
#include "am/storage/db/commit_journal.hpp"
#include <fstream>
#include <condition_variable>
#include "../support/repository_callbacks.hpp"
#include <set>
#include <sstream>
#include <thread>

#include "../../src/services/import/detail.hpp"
#include "am/application/import_service.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/import/run.hpp"

namespace {
namespace fs = std::filesystem;
namespace imp = am::import;
namespace jc = am::contracts;
using J = imp::PlanJson;
template <class T>
T take(am::Result<T> r) {
  if (!r) throw std::runtime_error(r.error().message_id + ": " + am::to_log_string(r.error()));
  return std::move(*r);
}
void take(am::Result<void> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
}
void write(const fs::path& path, std::string_view bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream f(am::paths::native(path), std::ios::binary);
  f << bytes;
  if (!f) throw std::runtime_error("Fixture write failed");
}
std::string bytes(const fs::path& path) {
  std::ifstream f(am::paths::native(path), std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
class ImportResilience : public testing::Test {
 protected:
  fs::path work, source, library, plan_file;
  imp::ImportPlan plan;
  std::optional<am::catalog::Catalog> catalog;
  void SetUp() override {
    work = fs::path(test_scratch::directory(AM_IMPORT_SCAN_ROOT)) / "run" / am::Uuid::v4().to_string();
    source = work / "source";
    library = work / "library";
    plan_file = work / "plan.json";
    fs::create_directories(source);
    take(am::library::Library::init(library));
    open();
  }
  void open(std::chrono::milliseconds budget = am::db::default_busy_wait) {
    catalog.reset();
    am::library::OpenOptions options;
    options.capabilities.emplace().mode = am::repository::StorageMode::full;
    options.sqlite_busy_wait = budget;
    catalog.emplace(take(am::catalog::Catalog::open(library, options)));
  }
  void scan(std::vector<fs::path> roots = {}, bool single = false, bool hash = false,
            std::string_view profile = "default") {
    imp::ScanRequest r;
    r.roots = roots.empty() ? std::vector<fs::path>{source} : roots;
    r.single_candidate = single;
    r.hash_inputs = hash;
    r.profile = take(am::application::load_import_profile(profile));
    plan = take(imp::scan(r));
  }
  void save() { write(plan_file, imp::serialize_plan(plan)); }
  imp::QueuedRun enqueue() {
    save();
    return take(imp::enqueue_run(*catalog, plan_file));
  }
  am::jobs::RunSummary execute(imp::RunHooks hooks = {}, unsigned parallel = 2, am::jobs::JobObserver* observer = nullptr,
                               int retries = 0, std::stop_token stop = {}) {
    am::jobs::HandlerRegistry registry;
    take(imp::register_import_jobs(registry, *catalog, "test", std::move(hooks)));
    am::jobs::ExecutorOptions options;
    options.limits = {parallel, parallel, 1, parallel, parallel, parallel, parallel, parallel};
    options.auto_retries = retries;
    am::jobs::ResourceManager resources(options.limits);
    am::jobs::Executor executor(catalog->job_store(), resources, registry, options, observer);
    return take(executor.run_until_idle(stop));
  }
  std::vector<jc::JobRecord> children(const imp::QueuedRun& q) {
    jc::JobFilter f;
    f.parent_id = q.job_id;
    return take(catalog->job_store().list(f));
  }
  J result(const imp::QueuedRun& q) { return take(imp::run_summary(*catalog, q)); }
  am::repository::AssetRef ref(const J& row) {
    return {catalog->library().config().library_id, row.at("asset_id").get<std::string>()};
  }
  J manifest(const J& row) {
    auto snap = take(catalog->library().assets().snapshot(ref(row)));
    return J::parse(snap.manifest().known().dump());
  }
  void clean() {
    const auto tmp = library / ".am/.am-tmp";
    EXPECT_TRUE(!fs::exists(tmp) || fs::is_empty(tmp));
    am::catalog::LibraryVerifyOptions options;
    options.level = am::catalog::LibraryVerifyLevel::full;
    const auto report = take(catalog->verify(options));
    EXPECT_EQ(report.corrupt, 0u);
    EXPECT_EQ(report.unreadable, 0u);
    EXPECT_FALSE(report.database_failed);
  }
};
class ImportRun : public ImportResilience {
  void SetUp() override {
#ifndef _WIN32
    GTEST_SKIP() << "Import run writes require verified fixed NTFS; WSL/DrvFS remains read-only";
#endif
    ImportResilience::SetUp();
  }
};
}  // namespace
TEST(ImportPlanRead, StopsAtFirstExcessByteBeforeParsing) {
  RecordProperty("req", "NFR-14.6.3|ADR-0032");
  class CountingBuffer final : public std::stringbuf {
   public:
    using std::stringbuf::stringbuf;
    std::size_t requested = 0;
    std::size_t consumed() const { return static_cast<std::size_t>(gptr() - eback()); }
   private:
    std::streamsize xsgetn(char* destination, std::streamsize count) override {
      requested += static_cast<std::size_t>(count);
      return std::stringbuf::xsgetn(destination, count);
    }
  };
  const auto work = fs::path(test_scratch::directory(AM_IMPORT_SCAN_ROOT)) / am::Uuid::v4().to_string();
  write(work / "part.bin", "payload");
  imp::ScanRequest request;
  request.roots = {work};
  request.profile = take(am::application::load_import_profile());
  const auto plan = imp::serialize_plan(take(imp::scan(request)));
  ASSERT_FALSE(plan.empty());
  const auto limit = plan.size() + 128 * 1024;
  for (const auto size : {limit - 1, limit, limit + 1, limit * 4}) {
    SCOPED_TRACE(size);
    const auto content = plan + std::string(size - plan.size(), ' ');
    CountingBuffer buffer(content, std::ios::in);
    std::istream stream(&buffer);
    auto result = imp::detail::read_plan_bytes(stream, limit);
    EXPECT_EQ(buffer.consumed(), std::min(size, limit + 1));
    EXPECT_LE(buffer.requested, limit + 1);
    if (size <= limit) {
      ASSERT_TRUE(result);
      EXPECT_EQ(*result, content);
      EXPECT_TRUE(imp::parse_plan_view(*result));
    } else {
      ASSERT_FALSE(result);
      EXPECT_EQ(result.error().code, am::Errc::invalid_argument);
      EXPECT_EQ(result.error().message_id, "am.import.plan_invalid");
      ASSERT_TRUE(result.error().cause);
      EXPECT_EQ(result.error().cause->code, am::Errc::resource_exhausted);
      EXPECT_EQ(result.error().cause->message_id, "am.json.limit_exceeded");
    }
  }
}

TEST_F(ImportRun, SignatureWinsAndReportsOnlyKnownDisagreements) {
  RecordProperty("req", "SC-1|ADR-0039");
  write(source / "wrong.stl", "%PDF-1.4");
  write(source / "text.TXT", "sample");
  write(source / "unknown.bin", "bytes");
  write(source / "picture.bin", "GIF89a");
  scan({}, true);
  plan.value["candidates"][0]["action"] = "import";
  const auto q = enqueue();
  execute();
  const auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "created") << row.dump();
  ASSERT_EQ(row["warnings"].size(), 1u);
  const auto& warning = row["warnings"][0];
  EXPECT_EQ(warning["code"], "file_type_mismatch");
  EXPECT_EQ(warning["message_id"], "am.import.run.file_type_mismatch");
  EXPECT_EQ(warning["extension_id"], "stl");
  EXPECT_EQ(warning["signature_id"], "pdf");
  const auto m = manifest(row);
  ASSERT_EQ(m["files"].size(), 4u);
  for (const auto& file : m["files"]) {
    const auto path = file["storage_path"].get<std::string>();
    if (path.ends_with("unknown.bin")) {
      EXPECT_FALSE(file.contains("type"));
    } else {
      const bool text = path.ends_with("text.TXT");
      const bool pdf = path.ends_with("wrong.stl");
      EXPECT_EQ(file["type"]["by"], text ? "extension" : "signature");
      EXPECT_EQ(file["type"]["id"], text ? "txt" : pdf ? "pdf" : "gif");
      if (pdf) EXPECT_EQ(warning["file_id"], file["id"]);
    }
  }
}
TEST_F(ImportRun, DirectoryAccountsForEveryNodeAndPreservesBytes) {
  RecordProperty("req", "SC-1|K-5|ADR-0025");
  write(source / "nested" / "part.bin", "payload");
  write(source / ".DS_Store", "metadata");
  write(source / "link", "not opened");
  scan();
  auto& c = plan.value["candidates"][0];
  c["action"] = "import";
  for (auto& n : plan.value["nodes"])
    for (auto& e : c["entries"])
      if (e["node"] == n["id"]) {
        if (n["name"] == ".DS_Store") {
          e["decision"] = "exclude";
          e["rule_id"] = "macos.ds_store";
          e["confidence"] = "certain";
        }
        if (n["name"] == "link") {
          n["kind"] = "symlink";
          e["decision"] = "skip";
        }
      }
  const auto q = enqueue();
  const auto original = bytes(plan_file);
  std::set<fs::path> opened;
  imp::RunHooks hooks;
  hooks.on_open = [&](const auto& file) { opened.insert(file); };
  execute(hooks);
  const auto progress = children(q).at(0).progress;
  EXPECT_EQ(progress.total, 7u);  // Exclude metadata and the skipped link.
  EXPECT_EQ(progress.done, progress.total);
  const auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "created") << row.dump();
  const auto m = manifest(row);
  const auto& input = m["inputs"][0];
  ASSERT_EQ(input["objects"].size(), 1u);
  EXPECT_EQ(input["entries"].size(), plan.value["nodes"].size());
  EXPECT_EQ(input["completeness"], "complete");
  unsigned excluded = 0, links = 0, dirs = 0;
  for (const auto& e : input["entries"]) {
    if (e["result"] == "excluded") {
      ++excluded;
      EXPECT_EQ(e["exclusion"]["by"], "auto");
    }
    if (e["result"] == "not_processed") {
      ++links;
      EXPECT_EQ(e["problem"]["code"], "link_not_followed");
    }
    if (e["entry_kind"] == "directory") ++dirs;
  }
  EXPECT_EQ(excluded, 1u);
  EXPECT_EQ(links, 1u);
  EXPECT_EQ(dirs, 2u);
  EXPECT_FALSE(opened.contains(source / ".DS_Store"));
  EXPECT_FALSE(opened.contains(source / "link"));
  auto snapshot = take(catalog->library().assets().snapshot(ref(row)));
  am::asset_zip::ReadBudget budget(1000000);
  for (const auto& e : snapshot.archive().entries())
    if (e.raw_name != "manifest.json") {
      std::string payload;
      auto stream = take(snapshot.archive().open_entry(e.index, budget, true));
      std::array<std::byte, 1024> buffer{};
      for (;;) {
        const auto n = take(stream.read(buffer));
        if (!n) break;
        payload.append(reinterpret_cast<const char*>(buffer.data()), n);
      }
      EXPECT_EQ(payload, "payload");
      EXPECT_TRUE(e.raw_name.ends_with("/nested/part.bin"));
    }
  EXPECT_EQ(bytes(plan_file), original);
  clean();
}
TEST_F(ImportRun, UserExclusionAndOverrideOfRuleAreExplicit) {
  RecordProperty("req", "SC-1|K-5");
  write(source / "user.bin", "excluded");
  write(source / "desktop.ini", "included by user");
  scan();
  auto& c = plan.value["candidates"][0];
  c["action"] = "import";
  for (auto& e : c["entries"])
    for (const auto& n : plan.value["nodes"])
      if (e["node"] == n["id"]) e["decision"] = n["name"] == "user.bin" ? "exclude" : "include";
  const auto q = enqueue();
  execute();
  auto m = manifest(result(q)["candidates"][0]);
  unsigned excluded = 0, included = 0;
  for (const auto& e : m["inputs"][0]["entries"]) {
    if (e["result"] == "excluded") {
      ++excluded;
      EXPECT_EQ(e["exclusion"]["by"], "user");
    }
    if (e.contains("file_id")) ++included;
  }
  EXPECT_EQ(excluded, 1u);
  EXPECT_EQ(included, 1u);
  clean();
}
TEST_F(ImportRun, UnavailableAskStrictPartialAndExcludedHaveDistinctOutcomes) {
  RecordProperty("req", "SC-1|K-5|NFR-14.4.3");
  write(source / "part", "available");
  write(source / "cloud", "placeholder");
  scan();
  auto& c = plan.value["candidates"][0];
  std::string cloud;
  for (auto& n : plan.value["nodes"])
    if (n["name"] == "cloud") {
      cloud = n["id"];
      n["status"] = "unavailable";
      n["problem"] = {{"code", "cloud_placeholder"}, {"message_id", "am.import.cloud_placeholder"}};
    }
  for (auto& e : c["entries"])
    if (e["node"] == cloud) e["decision"] = "ask";
  c["action"] = "import";
  auto q = enqueue();
  EXPECT_TRUE(children(q).empty());
  EXPECT_EQ(result(q)["candidates"][0]["message_id"], "am.import.run.unresolved");
  EXPECT_TRUE(result(q)["candidates"][0]["has_unavailable"]);
  for (auto& e : c["entries"])
    if (e["node"] == cloud) e["decision"] = "include";
  q = enqueue();
  execute();
  EXPECT_EQ(result(q)["candidates"][0]["status"], "failed");
  EXPECT_EQ(result(q)["candidates"][0]["error"]["message_id"], "am.import.run.source_unavailable");
  plan.value["mode"] = "partial";
  q = enqueue();
  execute();
  auto m = manifest(result(q)["candidates"][0]);
  EXPECT_EQ(m["inputs"][0]["completeness"], "incomplete");
  bool unavailable = false;
  for (const auto& e : m["inputs"][0]["entries"])
    if (e["result"] == "unavailable") {
      unavailable = true;
      EXPECT_EQ(e["problem"]["code"], "cloud_placeholder");
    }
  EXPECT_TRUE(unavailable);
  plan.value["mode"] = "strict";
  for (auto& e : c["entries"])
    if (e["node"] == cloud) e["decision"] = "exclude";
  q = enqueue();
  imp::RunHooks hooks;
  hooks.on_open = [&](const auto& f) { EXPECT_NE(f, source / "cloud"); };
  execute(hooks);
  m = manifest(result(q)["candidates"][0]);
  EXPECT_EQ(m["inputs"][0]["completeness"], "complete");
  clean();
}
TEST_F(ImportRun, SourceChangeBeforeAndAfterCommitNeverSilentlySucceeds) {
  RecordProperty("req", "SC-1|NFR-14.4.3");
  write(source / "part", "before");
  scan();
  const auto q = enqueue();
  write(source / "part", "changed size");
  execute();
  EXPECT_EQ(result(q)["candidates"][0]["error"]["message_id"], "am.import.source_changed");
  scan();
  const auto next = enqueue();
  imp::RunHooks hooks;
  hooks.after_created = [&](auto) -> am::Result<void> {
    write(source / "part", "changed during import");
    return {};
  };
  execute(hooks);
  const auto row = result(next)["candidates"][0];
  EXPECT_EQ(row["error"]["message_id"], "am.import.source_changed_during_import");
  EXPECT_TRUE(row["in_trash"]);
  EXPECT_TRUE(fs::exists(library / "trash" / (row["asset_id"].get<std::string>() + ".zip")));
  const auto parent = take(catalog->job_store().get(next.job_id));
  ASSERT_TRUE(parent->result_json);
  EXPECT_NE(parent->result_json->find("source_changed_during_import"), std::string::npos);
  clean();
}
// A large plan takes seconds to check; one run must not repeat it per asset.
TEST_F(ImportRun, OneRunParsesItsPlanOnce) {
  RecordProperty("req", "SC-1|K-121");
  std::vector<fs::path> roots;
  for (const auto* name : {"one", "two", "three", "four"}) {
    roots.push_back(source / name);
    write(roots.back() / (std::string(name) + ".stl"), name);
  }
  // A folder with several files is shown by the title of its asset, not by its first file.
  write(source / "four" / "a photo.jpg", "photo");
  scan(roots);
  const auto q = enqueue();
  std::set<std::string> names;
  for (const auto& [id, name] : take(imp::job_source_names(fs::absolute(plan_file), q.plan_sha256))) names.insert(name);
  EXPECT_EQ(names, (std::set<std::string>{"four", "one", "three", "two"}));
  std::atomic_int parsed = 0;
  imp::RunHooks hooks;
  hooks.on_plan_parsed = [&] { ++parsed; };
  execute(hooks);
  EXPECT_EQ(parsed, 1);
  EXPECT_EQ(take(catalog->indexer().count()), 4);
  clean();
}
TEST(ImportPlanRead, NamesFollowPlanBoundaries) {
  RecordProperty("req", "SC-1|K-68");
  const imp::ImportPlan source_plan{J::parse(R"({
    "nodes":[{"id":"a","name":"pack.zip"},{"id":"b","name":"part.obj"}],
    "candidates":[
      {"id":"folder","directories":["d"],"title_hint":"Folder A","inputs":[{"objects":[{"node":"a"}]}]},
      {"id":"volume","title_hint":"Set B","inputs":[{"objects":[{"volume_set":"set"}]}]},
      {"id":"archive","title_hint":"Edited","inputs":[{"objects":[{"node":"a"}]}]},
      {"id":"single","title_hint":"Edited","inputs":[{"objects":[{"node":"b"}]}]}
    ]})")};
  const auto names = take(imp::job_source_names(source_plan));
  EXPECT_EQ(names.at("folder"), "Folder A");
  EXPECT_EQ(names.at("volume"), "Set B");
  EXPECT_EQ(names.at("archive"), "pack.zip");
  EXPECT_EQ(names.at("single"), "part.obj");
}

TEST_F(ImportRun, PlanShaProtectsQueuedWorkAndRepeatUsesPersistedIds) {
  RecordProperty("req", "SC-1|K-121|NFR-14.4.3");
  write(source / "part", "payload");
  scan();
  const auto q = enqueue();
  auto names = take(imp::job_source_names(std::filesystem::absolute(plan_file), q.plan_sha256));
  ASSERT_FALSE(names.empty());
  EXPECT_FALSE(names.begin()->second.empty());
  execute();
  const auto row = result(q)["candidates"][0];
  const auto original = manifest(row);
  EXPECT_EQ(take(catalog->job_store().remove_finished("9999-12-31T23:59:59Z", jc::HistoryPolicy::clean)), 0u);
  const auto again = take(imp::enqueue_run(*catalog, plan_file));
  EXPECT_TRUE(again.reused);
  EXPECT_EQ(result(again)["candidates"][0]["status"], "already_imported");
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  EXPECT_EQ(manifest(row), original);
  scan();
  plan.value["candidates"][0]["title_hint"] = "Changed plan";
  const auto changed = enqueue();
  write(plan_file, bytes(plan_file) + " ");
  EXPECT_FALSE(imp::job_source_names(std::filesystem::absolute(plan_file), changed.plan_sha256));
  execute();
  const auto child = children(changed).at(0);
  EXPECT_EQ(child.state, jc::JobState::failed);
  ASSERT_TRUE(child.error_json);
  EXPECT_NE(child.error_json->find("plan_changed"), std::string::npos);
  clean();
}
TEST_F(ImportRun, RecoveryAfterCommitFindsInputAndDoesNotRewriteAsset) {
  RecordProperty("req", "SC-1|K-121|NFR-14.4.3");
  write(source / "part", "payload");
  scan();
  const auto q = enqueue();
  imp::RunHooks hooks;
  hooks.after_created = [](auto) -> am::Result<void> {
    return am::Error::make(am::Errc::io_error, "Injected post-commit failure").id("test.after_commit");
  };
  execute(hooks);
  auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "failed");
  const auto before = manifest(row);
  const auto child = children(q)[0];
  const auto child_params = J::parse(child.params_json);
  take(catalog->job_store().transition(q.job_id, jc::JobState::failed, jc::JobState::queued));
  take(catalog->job_store().transition(child.job_id, jc::JobState::failed, jc::JobState::queued));
  execute();
  row = result(q)["candidates"][0];
  EXPECT_EQ(row["status"], "created");
  EXPECT_EQ(manifest(row), before);
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  EXPECT_EQ(J::parse(children(q)[0].params_json), child_params);
  clean();
}
class ImportRunTrashRetry : public ImportRun, public testing::WithParamInterface<std::string> {};
TEST_P(ImportRunTrashRetry, RetryNeverDuplicatesTrashedIdentity) {
  RecordProperty("req", "SC-1|K-121|ADR-0025|NFR-14.4.3");
  const auto path = source / "part";
  write(path, "before");
  const auto mtime = fs::last_write_time(path);
  scan();
  const auto q = enqueue();
  const auto params = J::parse(children(q)[0].params_json);
  imp::RunHooks hooks;
  hooks.after_created = [&](auto) -> am::Result<void> {
    write(path, "changed during import");
    return {};
  };
  execute(hooks);
  auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["error"]["message_id"], "am.import.source_changed_during_import");
  const auto asset = ref(row);
  const auto active = library / "assets" / asset.asset_id.substr(asset.asset_id.size()-2) / (asset.asset_id + ".zip");
  const auto trash = library / "trash" / (asset.asset_id + ".zip");
  const auto before = bytes(trash);
  J original;
  {
    const auto snapshot = take(catalog->library().assets().snapshot(asset, true));
    ASSERT_TRUE(snapshot.in_trash());
    original = J::parse(snapshot.manifest_text());
  }
  write(path, "before");
  fs::last_write_time(path, mtime);
  auto child = children(q)[0];
  take(catalog->job_store().transition(q.job_id, jc::JobState::failed, jc::JobState::queued));
  take(catalog->job_store().transition(child.job_id, jc::JobState::failed, jc::JobState::queued));
  execute();
  child = children(q)[0];
  ASSERT_EQ(child.state, jc::JobState::needs_decision);
  ASSERT_TRUE(child.result_json);
  row = result(q)["candidates"][0];
  EXPECT_EQ(row["status"], "deferred");
  EXPECT_EQ(row["asset_id"], asset.asset_id);
  EXPECT_EQ(row["reason"], "source_changed_during_import");
  EXPECT_EQ(row["warning_message_id"], "am.import.run.restored_source_may_differ");
  EXPECT_EQ(bytes(trash), before);
  EXPECT_FALSE(fs::exists(active));
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  EXPECT_TRUE(take(catalog->indexer().list()).empty());
  EXPECT_TRUE(take(catalog->indexer().list(true)).at(0).in_trash);
  auto decision = J::parse(*child.decision_json);
  EXPECT_NE(decision.dump().find("retry"), std::string::npos);
  EXPECT_NE(decision.dump().find("skip"), std::string::npos);
  const auto action = GetParam();
  if (action == "restore") take(catalog->restore(asset));
  if (action == "purge") take(catalog->purge(asset));
  decision["answer"] = {{"option", action == "skip" ? "skip" : "retry"}};
  jc::JobPatch answer;
  answer.decision_json = decision.dump();
  take(catalog->job_store().transition(child.job_id, jc::JobState::needs_decision, jc::JobState::queued, answer));
  imp::RunHooks observe;
  unsigned writes = 0, reads = 0;
  observe.before_attempt = [&](auto&) { ++writes; };
  observe.on_open = [&](auto) { ++reads; };
  execute(observe);
  row = result(q)["candidates"][0];
  EXPECT_EQ(row["asset_id"], asset.asset_id);
  EXPECT_EQ(J::parse(children(q)[0].params_json), params);
  if (action == "skip") {
    EXPECT_EQ(row["status"], "skipped");
    EXPECT_EQ(bytes(trash), before);
    EXPECT_FALSE(fs::exists(active));
    EXPECT_EQ(take(catalog->indexer().count()), 1);
    EXPECT_TRUE(take(catalog->indexer().list()).empty());
  } else {
    EXPECT_EQ(row["status"], "created") << row.dump();
    EXPECT_FALSE(fs::exists(trash));
    EXPECT_EQ(take(catalog->indexer().count()), 1);
    const auto after = manifest(row);
    EXPECT_EQ(after["asset"]["id"], original["asset"]["id"]);
    EXPECT_EQ(after["inputs"][0]["id"], original["inputs"][0]["id"]);
    EXPECT_EQ(after["inputs"][0]["objects"], original["inputs"][0]["objects"]);
    EXPECT_EQ(after["inputs"][0]["entries"], original["inputs"][0]["entries"]);
    if (action == "restore") { EXPECT_EQ(bytes(active), before); }
  }
  EXPECT_EQ(writes, action == "purge" ? 1u : 0u);
  if (action != "purge") { EXPECT_EQ(reads, 0u); }
  clean();
}
INSTANTIATE_TEST_SUITE_P(Decisions, ImportRunTrashRetry, testing::Values("restore", "purge", "skip"));

TEST_F(ImportRun, ForeignTrashAndDualLocationsAreConflictsWithoutWrites) {
  RecordProperty("req", "SC-1|K-121|ADR-0025");
  write(source / "part", "payload");
  scan();
  const auto q = enqueue();
  const auto params = J::parse(children(q)[0].params_json);
  am::repository::CreateRequest request;
  request.asset_id = params["asset_id"].get<std::string>();
  take(catalog->create(request));
  const am::repository::AssetRef asset{catalog->library().config().library_id, *request.asset_id};
  take(catalog->trash(asset));
  const auto trash = library / "trash" / (*request.asset_id + ".zip");
  const auto before = bytes(trash);
  execute();
  EXPECT_EQ(result(q)["candidates"][0]["error"]["message_id"], "am.import.run.asset_id_conflict");
  const auto active = library / "assets" / request.asset_id->substr(request.asset_id->size()-2) / (*request.asset_id + ".zip");
  fs::create_directories(active.parent_path());
  fs::copy_file(trash, active);
  take(catalog->job_store().transition(q.job_id, jc::JobState::failed, jc::JobState::queued));
  take(catalog->job_store().transition(children(q)[0].job_id, jc::JobState::failed, jc::JobState::queued));
  execute();
  EXPECT_EQ(result(q)["candidates"][0]["error"]["message_id"], "am.import.run.asset_id_conflict");
  EXPECT_EQ(bytes(active), before);
  EXPECT_EQ(bytes(trash), before);
  fs::remove(active); // Remove only the synthetic conflicting fixture before verification.
  clean();
}
TEST_F(ImportRun, ForeignAssetAtAllocatedIdIsNeverChanged) {
  RecordProperty("req", "SC-1|NFR-14.4.3");
  write(source / "part", "payload");
  scan();
  const auto q = enqueue();
  const auto params = J::parse(children(q)[0].params_json);
  am::repository::CreateRequest request;
  request.asset_id = params["asset_id"].get<std::string>();
  take(catalog->create(request));
  execute();
  const auto row = result(q)["candidates"][0];
  EXPECT_EQ(row["error"]["message_id"], "am.import.run.asset_id_conflict");
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  clean();
}
TEST_F(ImportRun, PartialReadFailureRollsBackAndRetriesOnlyTheFailedSource) {
  RecordProperty("req", "SC-1|K-5|NFR-14.4.3");
  write(source / "good", "good");
  write(source / "bad", "bad");
  scan();
  plan.value["mode"] = "partial";
  const auto q = enqueue();
  unsigned attempts = 0;
  imp::RunHooks hooks;
  hooks.before_attempt = [&](auto&) {
    if (++attempts == 1) fs::remove(source / "bad");
  };
  execute(hooks);
  const auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "created") << row.dump();
  const auto m = manifest(row);
  EXPECT_EQ(attempts, 2u);
  const auto progress = children(q).at(0).progress;
  EXPECT_EQ(progress.done, 7u);
  EXPECT_EQ(progress.total, progress.done);
  EXPECT_EQ(m["files"].size(), 1u);
  EXPECT_EQ(m["inputs"][0]["completeness"], "incomplete");
  unsigned failed = 0;
  for (const auto& e : m["inputs"][0]["entries"])
    if (e["result"] == "failed") ++failed;
  EXPECT_EQ(failed, 1u);
  clean();
}
TEST_F(ImportRun, SingleKeepsRealRootsSeparateAndRenamesCollidingRootNames) {
  RecordProperty("req", "SC-2|K-5|ADR-0012");
  const auto first = source / "one" / "same", second = source / "two" / "same", file = source / "file.bin";
  write(first / "part", "one");
  write(second / "part", "two");
  write(file, "three");
  scan({first, second, file}, true);
  const auto q = enqueue();
  execute();
  const auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "created") << row.dump();
  const auto m = manifest(row);
  const auto& input = m["inputs"][0];
  ASSERT_EQ(input["objects"].size(), 3u);
  EXPECT_EQ(m["files"].size(), 3u);
  std::set<std::string> objects;
  for (const auto& o : input["objects"]) objects.insert(o["id"]);
  unsigned renamed = 0;
  for (const auto& e : input["entries"]) {
    EXPECT_TRUE(objects.contains(e["object_id"]));
    if (e["result"] == "included_renamed") {
      ++renamed;
      EXPECT_EQ(e["rename_reason"], "collision");
    }
  }
  EXPECT_EQ(renamed, 1u);
  clean();
}
TEST_F(ImportRun, DirectoryProvenanceClaimsAreUnconfirmed) {
  RecordProperty("req", "SC-1|K-5");
  write(source / "Channel" / "Model" / "part", "payload");
  scan({}, false, false, "telegram");
  const auto q = enqueue();
  execute();
  const auto m = manifest(result(q)["candidates"][0]);
  ASSERT_EQ(m["origin"]["sources"].size(), 1u);
  const auto& origin_source = m["origin"]["sources"][0];
  EXPECT_EQ(origin_source["kind"], "telegram_channel");
  EXPECT_EQ(origin_source["claims"][0]["method"], "directory_inference");
  EXPECT_FALSE(origin_source["claims"][0].contains("review"));
  EXPECT_EQ(m["inputs"][0]["source_refs"][0], origin_source["id"]);
  clean();
}
TEST_F(ImportRun, ProgressIsMonotoneAndOnlyByteCountsArePersisted) {
  RecordProperty("req", "SC-1|K-115|NFR-14.9.13");
  struct Observer : am::jobs::JobObserver {
    std::vector<am::jobs::ImportProgress> events;
    void on_event(const am::jobs::JobEvent& e) noexcept override {
      if (e.import_progress) events.push_back(*e.import_progress);
    }
  } observer;
  write(source / "payload.stl", std::string(100001, 'x'));
  write(source / "note", "included");
  scan();
  const auto q = enqueue();
  execute({}, 1, &observer);
  std::vector<std::string> stages;
  std::uint64_t last = 0;
  for (const auto& e : observer.events) {
    ASSERT_TRUE(e.progress.done && e.progress.total);
    EXPECT_GE(*e.progress.done, last);
    last = *e.progress.done;
    EXPECT_LE(last, *e.progress.total);
    EXPECT_EQ(e.progress.unit, "bytes");
    EXPECT_EQ(e.asset, 1u);
    EXPECT_EQ(e.assets, 1u);
    EXPECT_FALSE(fs::path(e.source).is_absolute());
    if (stages.empty() || stages.back() != e.progress.stage) stages.push_back(e.progress.stage);
  }
  EXPECT_EQ(stages, (std::vector<std::string>{"reading", "compressing", "verifying", "committing"}));
  ASSERT_FALSE(observer.events.empty());
  EXPECT_EQ(observer.events.back().files_done, 2u);
  EXPECT_EQ(observer.events.back().files_total, 2u);
  const auto stored = children(q).at(0).progress;
  EXPECT_EQ(stored.stage, "committing");
  EXPECT_EQ(stored.total, 100009u);
  EXPECT_EQ(stored.done, stored.total);
  ASSERT_TRUE(stored.done);
  EXPECT_EQ(last, *stored.done);
}

TEST_F(ImportRun, DistinctAssetsOverlapDuringPacking) {
  RecordProperty("req", "ADR-0025|NFR-14.9.13");
  for (const auto* name : {"left", "right"}) write(source / name / "part", std::string(65537, 'x'));
  scan({source / "left", source / "right"});
  const auto q = enqueue();
  using Clock = std::chrono::steady_clock;
  std::mutex mutex;
  std::condition_variable changed;
  std::vector<Clock::time_point> starts, ends;
  am::repository::RepositoryOptions settings;
  settings.test_hooks.commit.mid_write_after_bytes = 1;
  settings.test_hooks.commit.point = [&](am::commit::FaultPoint point) -> am::Result<void> {
    std::unique_lock lock(mutex);
    if (point == am::commit::FaultPoint::mid_write) {
      starts.push_back(Clock::now());
      changed.notify_all();
      changed.wait_for(lock, std::chrono::seconds(10), [&] { return starts.size() == 2; });
    }
    if (point == am::commit::FaultPoint::after_finish) ends.push_back(Clock::now());
    return {};
  };
  settings.on_indexed = [&](const auto& e) { take(catalog->refresh(e.ref.asset_id)); };
  {
    am::test::ScopedRepositoryCallbacks callbacks(catalog->library(), std::move(settings));
    execute();
  }
  ASSERT_EQ(starts.size(), 2u);
  ASSERT_EQ(ends.size(), 2u);
  EXPECT_LT(starts.back(), ends.front());
  EXPECT_EQ(children(q).size(), 2u);
  EXPECT_EQ(take(catalog->indexer().count()), 2);
  clean();
}

TEST_F(ImportRun, CancelDuringPackingLeavesNoAsset) {
  RecordProperty("req", "ADR-0025|NFR-14.9.13");
  write(source / "part", std::string(131072, 'x'));
  scan();
  const auto q = enqueue();
  std::stop_source stop;
  imp::RunHooks hooks;
  hooks.before_attempt = [&](auto& r) { r.stop = stop.get_token(); };
  am::repository::RepositoryOptions settings;
  settings.test_hooks.commit.mid_write_after_bytes = 1;
  settings.test_hooks.commit.point = [&](am::commit::FaultPoint point) -> am::Result<void> {
    if (point == am::commit::FaultPoint::mid_write) stop.request_stop();
    return {};
  };
  {
    am::test::ScopedRepositoryCallbacks callbacks(catalog->library(), std::move(settings));
    execute(hooks);
  }
  EXPECT_TRUE(stop.stop_requested());
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  ASSERT_EQ(children(q).size(), 1u);
  EXPECT_EQ(children(q).front().state, jc::JobState::cancelled);
  clean();
}

TEST_F(ImportRun, ParallelCandidatesHaveConsistentIndexAndFullVerification) {
  RecordProperty("req", "SC-1|K-115|NFR-14.4.3");
  std::vector<fs::path> roots;
  for (unsigned i = 0; i < 4; ++i) {
    const auto root = source / std::to_string(i);
    write(root / "part", std::string(65537, 'a' + static_cast<char>(i)));
    roots.push_back(root);
  }
  scan(roots);
  const auto q = enqueue();
  execute({}, 4);
  const auto rows = result(q)["candidates"];
  ASSERT_EQ(rows.size(), 4u);
  for (const auto& row : rows) EXPECT_EQ(row["status"], "created") << row.dump();
  EXPECT_EQ(take(catalog->indexer().count()), 4);
  clean();
}

TEST_F(ImportRun, ReadyAssetsAreClassifiedWithoutReplacingExistingIds) {
  RecordProperty("req", "SC-3|K-5|ADR-0025");
  const auto zip = source / "ready.zip";
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-minimal" / "asset.zip", zip);
  scan();
  const auto q = enqueue();
  execute();
  const auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "imported") << row.dump();
  const auto copied = children(q).at(0).progress;
  EXPECT_EQ(copied.done, fs::file_size(zip));
  EXPECT_EQ(copied.total, copied.done);
  EXPECT_EQ(row["classification"], "new");
  const auto before = manifest(row);
  plan.value["candidates"][0]["title_hint"] = "Fresh plan";
  const auto next = enqueue();
  execute();
  const auto conflict = result(next)["candidates"][0];
  EXPECT_EQ(conflict["status"], "deferred");
  EXPECT_EQ(conflict["classification"], "identical");
  EXPECT_EQ(children(next)[0].state, jc::JobState::needs_decision);
  ASSERT_TRUE(children(next)[0].result_json);
  EXPECT_EQ(manifest(row), before);
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  const auto decision_child = children(next)[0];
  auto decision = J::parse(*decision_child.decision_json);
  decision["answer"] = {{"option", "skip"}};
  jc::JobPatch answer;
  answer.decision_json = decision.dump();
  take(catalog->job_store().transition(decision_child.job_id, jc::JobState::needs_decision, jc::JobState::queued,
                                       answer));
  fs::remove(zip);
  imp::RunHooks hooks;
  hooks.on_open = [&](const auto& file) { EXPECT_NE(file, zip); };
  execute(hooks);
  EXPECT_EQ(result(next)["candidates"][0]["status"], "skipped");
  const auto repeated = take(imp::enqueue_run(*catalog, plan_file));
  EXPECT_EQ(result(repeated)["candidates"][0]["status"], "skipped");
  clean();
}
TEST_F(ImportRun, SourceThatBecameCloudPlaceholderIsNotOpened) {
  RecordProperty("req", "SC-1|K-5|NFR-14.4.3");
  write(source / "cloud", "placeholder");
  scan();
  const auto q = enqueue();
  imp::RunHooks hooks;
  hooks.node_data = [&](const auto& file) -> am::Result<am::paths::WindowsNodeData> {
    auto data = am::paths::windows_node_data(file);
    if (data && file == source / "cloud") data->attributes |= 0x1000u;
    return data;
  };
  hooks.on_open = [&](const auto& file) { EXPECT_NE(file, source / "cloud"); };
  execute(hooks);
  EXPECT_EQ(result(q)["candidates"][0]["error"]["message_id"], "am.import.run.source_unavailable");
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  clean();
}
TEST_F(ImportRun, InputObjectFilesWithoutExplicitEntriesStillCheckFreshnessAndAvailability) {
  RecordProperty("req", "SC-1|K-5|NFR-14.4.3");
  write(source / "part", "before");
  scan();
  plan.value["candidates"][0]["entries"] = J::array();
  const auto changed = enqueue();
  write(source / "part", "changed after scan");
  execute();
  EXPECT_EQ(result(changed)["candidates"][0]["error"]["message_id"], "am.import.source_changed");
  for (auto& n : plan.value["nodes"])
    if (n["name"] == "part") {
      n["status"] = "unavailable";
      n["problem"] = {{"code", "cloud_placeholder"}, {"message_id", "am.import.cloud_placeholder"}};
    }
  const auto unavailable = enqueue();
  imp::RunHooks hooks;
  hooks.on_open = [&](const auto& file) { EXPECT_NE(file, source / "part"); };
  execute(hooks);
  EXPECT_EQ(result(unavailable)["candidates"][0]["error"]["message_id"], "am.import.run.source_unavailable");
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  clean();
}
TEST_F(ImportRun, UnsupportedArchivesAndUnresolvedOrSkippedCandidatesDoNotCreateChildren) {
  RecordProperty("req", "SC-2|SC-3|K-5");
  write(source / "part", "payload");
  scan();
  auto& c = plan.value["candidates"][0];
  c["inputs"][0]["kind"] = "archive";
  const auto archive = enqueue();
  EXPECT_TRUE(children(archive).empty());
  EXPECT_EQ(result(archive)["candidates"][0]["message_id"], "am.import.run.archive_input_unsupported");
  c["inputs"][0]["kind"] = "directory";
  c["action"] = "ask";
  const auto unresolved = enqueue();
  EXPECT_TRUE(children(unresolved).empty());
  EXPECT_EQ(result(unresolved)["candidates"][0]["message_id"], "am.import.run.unresolved");
  c["action"] = "skip";
  for (const auto& object : c["inputs"][0]["objects"])
    if (object.contains("node"))
      c["matches"].push_back(
          {{"asset_id", am::Uuid::v4().to_string()}, {"evidence", nlohmann::json::array({{{"method", "sha256_input"}, {"kind", "same_input"}, {"exact", true}, {"node", object["node"]}}})}});
  const auto skipped = enqueue();
  EXPECT_TRUE(children(skipped).empty());
  EXPECT_EQ(result(skipped)["candidates"][0]["status"], "skipped");
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  clean();
}
TEST_F(ImportRun, ExpectedPlanShaDetectsSameSizeAndMtimeContentChanges) {
  RecordProperty("req", "SC-1|ADR-0038|NFR-14.4.3");
  write(source / "part", "before");
  scan({}, false, true);
  const auto timestamp = fs::last_write_time(source / "part");
  const auto q = enqueue();
  write(source / "part", "after!");
  fs::last_write_time(source / "part", timestamp);
  execute();
  const auto row = result(q)["candidates"][0];
  EXPECT_EQ(row["error"]["message_id"], "am.import.source_changed");
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  clean();
}
TEST_F(ImportRun, StrictReadFailureDoesNotRetry) {
  RecordProperty("req", "SC-1|K-5|NFR-14.4.3");
  write(source / "part", "payload");
  scan();
  const auto q = enqueue();
  unsigned attempts = 0;
  imp::RunHooks hooks;
  hooks.before_attempt = [&](auto&) {
    ++attempts;
    fs::remove(source / "part");
  };
  execute(hooks);
  EXPECT_EQ(result(q)["candidates"][0]["status"], "failed");
  EXPECT_EQ(attempts, 1u);
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  clean();
}
TEST_F(ImportRun, CancellationAndPauseRespectSafePointsAndKeepCompletedCandidates) {
  RecordProperty("req", "K-121|NFR-14.4.3");
  write(source / "part", "payload");
  scan();
  const auto q = enqueue();
  const auto child = children(q)[0];
  am::jobs::HandlerRegistry registry;
  am::jobs::Executor* running = nullptr;
  bool pause = true;
  imp::RunHooks hooks;
  hooks.before_attempt = [&](auto&) {
    if (pause) {
      pause = false;
      take(running->pause(child.job_id));
    }
  };
  take(imp::register_import_jobs(registry, *catalog, "test", hooks));
  am::jobs::ExecutorOptions options;
  options.auto_retries = 0;
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(catalog->job_store(), resources, registry, options);
  running = &executor;
  take(executor.run_until_idle());
  EXPECT_EQ(children(q)[0].state, jc::JobState::paused);
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  take(executor.resume(child.job_id));
  take(executor.run_until_idle());
  EXPECT_EQ(children(q)[0].state, jc::JobState::succeeded);
  clean();
  scan();
  plan.value["candidates"][0]["title_hint"] = "Cancel attempt";
  const auto next = enqueue();
  const auto next_child = children(next)[0];
  am::jobs::HandlerRegistry cancel_registry;
  am::jobs::Executor* cancelling = nullptr;
  imp::RunHooks cancel_hooks;
  cancel_hooks.before_attempt = [&](auto&) { take(cancelling->cancel(next_child.job_id)); };
  take(imp::register_import_jobs(cancel_registry, *catalog, "test", cancel_hooks));
  am::jobs::Executor cancel_executor(catalog->job_store(), resources, cancel_registry, options);
  cancelling = &cancel_executor;
  take(cancel_executor.run_until_idle());
  EXPECT_EQ(children(next)[0].state, jc::JobState::cancelled);
  jc::JobFilter filter;
  filter.states = {jc::JobState::running};
  EXPECT_TRUE(take(catalog->job_store().list(filter)).empty());
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  clean();
}
TEST_F(ImportRun, InvalidUtf16NamesRemainRawFactsInObjectAndEntry) {
  RecordProperty("req", "SC-1|K-5|ADR-0012");
#ifdef _WIN32
  std::wstring name = L"bad";
  name += static_cast<wchar_t>(0xd800);
  name += L".bin";
  const auto file = source / fs::path(name);
  write(file, "payload");
  scan({file});
  const auto q = enqueue();
  execute();
  const auto row = result(q)["candidates"][0];
  ASSERT_EQ(row["status"], "created") << row.dump();
  const auto m = manifest(row);
  const auto& input = m["inputs"][0];
  ASSERT_EQ(input["objects"].size(), 1u);
  EXPECT_EQ(input["objects"][0]["name_raw"]["base64"], "YgBhAGQAANguAGIAaQBuAA==");
  EXPECT_EQ(input["objects"][0]["name_raw"]["encoding_guess"], "utf-16le");
  EXPECT_EQ(input["entries"][0]["path_raw"], input["objects"][0]["name_raw"]);
  EXPECT_EQ(input["entries"][0]["rename_reason"], "encoding");
  clean();
#endif
}

TEST_F(ImportResilience, SlowProgressWriterAndTwoParallelAssets) {
  RecordProperty("req", "K-68|ADR-0025");
  using namespace std::chrono_literals;
  open(1s);
  write(source / "a/one", "first");
  write(source / "b/two", "second");
  scan({source / "a", source / "b"});
  const auto run = enqueue();
  ASSERT_EQ(children(run).size(), 2u);
  struct SlowWrite {
    std::promise<void> started, expired;
    std::shared_future<void> held = started.get_future().share();
    std::shared_future<void> release = expired.get_future().share();
    std::atomic<int> attempts{0}, failures{0};
    bool triggered = false;
    std::chrono::milliseconds duration{};
  } gate;
  auto* raw = catalog->library().database(am::library::DatabaseKind::state);
  // Only the journal may give up: a slow disk must not fail other job writes.
  ASSERT_EQ(sqlite3_busy_timeout(raw, 30000), SQLITE_OK);
  // Stall the real progress UPDATE inside its SQLite write transaction.
  ASSERT_EQ(sqlite3_create_function(raw, "slow_write", 0, SQLITE_UTF8, &gate,
      [](sqlite3_context* ctx, int, sqlite3_value**) {
        auto& g = *static_cast<SlowWrite*>(sqlite3_user_data(ctx));
        if (g.triggered) return;
        g.triggered = true;
        const auto start = std::chrono::steady_clock::now();
        g.started.set_value();
        if (g.release.wait_for(30s) != std::future_status::ready)
          sqlite3_result_error(ctx, "Missing journal timeout", -1);
        g.duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start);
      }, nullptr, nullptr), SQLITE_OK);
  auto db = am::db::Connection::borrow(raw);
  take(db.exec("CREATE TEMP TRIGGER slow_progress AFTER UPDATE OF progress_done ON jobs "
               "BEGIN SELECT slow_write(); END"));
  imp::RunHooks hooks;
  hooks.before_attempt = [&](auto&) {
    if (++gate.attempts == 1) EXPECT_EQ(gate.held.wait_for(30s), std::future_status::ready);
    else EXPECT_EQ(gate.release.wait_for(30s), std::future_status::ready);
  };
  hooks.on_create_error = [&](const am::Error& e) {
    if (++gate.failures == 1) gate.expired.set_value();
    EXPECT_EQ(e.root_cause().message_id, "am.commit.journal_locked");
  };
  am::jobs::HandlerRegistry registry;
  take(imp::register_import_jobs(registry, *catalog, "test", hooks));
  am::jobs::ExecutorOptions options;
  options.limits = {2,2,1,2,2,2,2,2};
  options.retry_interval = 0ms;
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(catalog->job_store(), resources, registry, options);
  take(executor.run_until_idle());
  take(db.exec("DROP TRIGGER slow_progress"));
  sqlite3_create_function(raw, "slow_write", 0, SQLITE_UTF8, nullptr, nullptr, nullptr, nullptr);
  RecordProperty("write_ms", static_cast<int>(gate.duration.count()));
  EXPECT_GE(gate.duration, 1s);
  EXPECT_EQ(gate.failures, 1);
  EXPECT_EQ(gate.attempts, 3);
  for (const auto& child : children(run)) {
    ASSERT_EQ(child.state, jc::JobState::succeeded) << child.error_json.value_or("");
    const auto params = J::parse(child.params_json);
    const auto entries = manifest(params)["history"]["entries"];
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0]["operation_id"], params["operation_id"]);
  }
  EXPECT_EQ(take(catalog->indexer().count()), 2);
  EXPECT_TRUE(take(take(am::db::StateJournal::open(library))->list()).empty());
  clean();
}

namespace {
am::Error disconnected() {
  return am::Error::make(am::Errc::io_error, "Simulated disconnect").id("am.import.run.source_unavailable");
}
struct WaitingObserver final : am::jobs::JobObserver {
  std::function<void(const jc::JobRecord&)> waiting;
  void on_event(const am::jobs::JobEvent& e) noexcept override {
    if (e.kind == am::jobs::EventKind::finished && e.job.state == jc::JobState::waiting_resources)
      waiting(e.job);
  }
};
}
TEST_F(ImportResilience, MissingRootDefersItsQueueOnlyAndSurvivesReopen) {
  RecordProperty("req", "K-68|ADR-0054");
  const auto other = work / "other";
  for (const auto* name : {"a", "b", "c"}) write(source / name / "mesh.obj", "v 0 1 2");
  write(other / "x/mesh.obj", "v 3 4 5");
  scan({source, other}, false, false, "folders");
  const auto run = enqueue();
  ASSERT_EQ(children(run).size(), 4u);
  imp::RunHooks hooks;
  hooks.before_source_read = [&](const fs::path& file) -> am::Result<void> {
    if (file.parent_path().parent_path() == source) return disconnected();
    return {};
  };
  hooks.root_available = [](const auto&) { return false; };
  hooks.source_maximum = std::chrono::milliseconds(0);
  execute(hooks, 1, nullptr, 3);
  auto rows = children(run);
  const auto count = [&](auto state) { return std::count_if(rows.begin(), rows.end(),
      [&](const auto& child) { return child.state == state; }); };
  EXPECT_EQ(count(jc::JobState::succeeded), 1);
  EXPECT_EQ(count(jc::JobState::waiting_resources), 1);
  EXPECT_EQ(count(jc::JobState::queued), 2);
  for (const auto& child : rows) {
    if (child.state == jc::JobState::queued) {
      EXPECT_EQ(child.attempt, 0);
      EXPECT_FALSE(child.error_json);
    } else if (child.state == jc::JobState::waiting_resources) {
      const auto reason = J::parse(child.error_json.value_or("{}"));
      EXPECT_EQ(reason.at("message_id"), "am.import.source_unavailable");
      EXPECT_EQ(fs::path(reason.at("detail").get<std::string>()), source);
    }
  }
  open();
  execute({}, 1, nullptr, 3);
  EXPECT_EQ(take(catalog->indexer().count()), 4);
  clean();
}

TEST_F(ImportResilience, DisconnectDuringFirstMiddleAndLastRead) {
  RecordProperty("req", "K-68|ADR-0015");
  for (int position = 1; position <= 3; ++position) {
    const auto dir = source / std::to_string(position);
    for (const auto* name : {"a", "b", "c"}) write(dir / name / "mesh.obj", "v 0 1 2");
    scan({dir}, false, false, "folders");
    const auto run = enqueue();
    ASSERT_EQ(children(run).size(), 3u);
    int reads = 0, waits = 0;
    auto online = std::make_shared<std::atomic_bool>(true);
    imp::RunHooks hooks;
    hooks.source_interval = std::chrono::milliseconds(1);
    hooks.on_open = [&](const auto&) {
      if (++reads == position) {
        *online = false;
        throw disconnected();
      }
    };
    hooks.root_available = [online](const auto&) { return online->load(); };
    WaitingObserver events;
    events.waiting = [&](const auto&) { ++waits; *online = true; };
    execute(hooks, 1, &events, 3);
    EXPECT_EQ(waits, 1);
    EXPECT_EQ(reads, 4);
    for (const auto& child : children(run)) EXPECT_EQ(child.state, jc::JobState::succeeded);
    EXPECT_EQ(take(catalog->indexer().count()), position * 3);
    clean();
  }
}

TEST_F(ImportResilience, StopAndTryNowRecheckChangedSource) {
  RecordProperty("req", "K-68|ADR-0054");
  write(source / "part", "original");
  scan();
  const auto run = enqueue();
  std::stop_source stop;
  WaitingObserver events;
  events.waiting = [&](const auto&) { stop.request_stop(); };
  imp::RunHooks hooks;
  hooks.root_available = [](const auto&) { return false; };
  hooks.before_source_read = [](const auto&) -> am::Result<void> { return disconnected(); };
  EXPECT_TRUE(execute(hooks, 1, &events, 3, stop.get_token()).interrupted);
  const auto child = children(run).at(0);
  ASSERT_EQ(child.state, jc::JobState::waiting_resources);
  EXPECT_EQ(result(run)["candidates"][0]["status"], "already_queued");
  write(source / "part", "changed and longer");
  am::jobs::HandlerRegistry registry;
  take(imp::register_import_jobs(registry, *catalog, "test"));
  am::jobs::ExecutorOptions options;
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(catalog->job_store(), resources, registry, options);
  take(executor.resume(child.job_id));
  take(executor.run_until_idle());
  EXPECT_EQ(result(run)["candidates"][0]["error"]["message_id"], "am.import.source_changed");
  EXPECT_EQ(take(catalog->indexer().count()), 0);
  clean();
}

TEST_F(ImportResilience, TryNowOnOneAssetReleasesItsRootWhileAnotherRootRuns) {
  RecordProperty("req", "K-68|ADR-0054");
  const auto other = work / "other";
  for (const auto* name : {"a", "b"}) write(source / name / "mesh.obj", "v 0 1 2");
  write(other / "x/mesh.obj", "v 3 4 5");
  scan({source, other}, false, false, "folders");
  const auto run = enqueue();
  ASSERT_EQ(children(run).size(), 3u);
  std::atomic_bool online = false, release = false;
  std::atomic_int reads = 0;
  // Both assets are reading before the source disappears, so both wait for it.
  std::barrier together(2);
  imp::RunHooks hooks;
  hooks.before_source_read = [&](const fs::path& file) -> am::Result<void> {
    if (file.parent_path().parent_path() != source) {
      while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      return {};
    }
    if (reads++ < 2) together.arrive_and_wait();
    if (!online) return disconnected();
    return {};
  };
  hooks.root_available = [&](const auto&) { return online.load(); };
  hooks.source_maximum = std::chrono::milliseconds(0);  // Automatic checks are already over.
  am::jobs::HandlerRegistry registry;
  take(imp::register_import_jobs(registry, *catalog, "test", hooks));
  am::jobs::ExecutorOptions options;
  options.limits = {3, 3, 1, 3, 3, 3, 3, 3};
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(catalog->job_store(), resources, registry, options);
  const auto count = [&](auto state) {
    const auto rows = children(run);
    return std::count_if(rows.begin(), rows.end(), [&](const auto& child) { return child.state == state; });
  };
  const auto reached = [&](auto state, long expected) {
    for (int i = 0; i < 3000 && count(state) != expected; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return count(state) == expected;
  };
  std::thread worker([&] { take(executor.run_until_idle()); });
  const bool waiting = reached(jc::JobState::waiting_resources, 2);
  bool finished = false;
  if (waiting) {
    online = true;
    for (const auto& child : children(run))
      if (child.state == jc::JobState::waiting_resources) {
        take(executor.resume(child.job_id));
        break;
      }
    // The other root is still running, so this is not the work of a later session.
    finished = reached(jc::JobState::succeeded, 2);
  }
  release = true;
  worker.join();
  EXPECT_TRUE(waiting);
  EXPECT_TRUE(finished);
  EXPECT_EQ(take(catalog->indexer().count()), 3);
  clean();
}

TEST_F(ImportResilience, DisconnectAtFinalStatDoesNotBypassVerification) {
  RecordProperty("req", "K-68|ADR-0025");
  write(source / "part", "original");
  scan();
  const auto run = enqueue();
  imp::RunHooks hooks;
  bool published = false;
  hooks.after_created = [&](auto) -> am::Result<void> { published = true; return {}; };
  hooks.before_source_read = [&](const auto&) -> am::Result<void> {
    if (published) return disconnected();
    return {};
  };
  hooks.root_available = [](const auto&) { return false; };
  execute(hooks, 1);
  ASSERT_EQ(children(run).at(0).state, jc::JobState::waiting_resources);
  EXPECT_FALSE(result(run)["candidates"][0].contains("checkpoint"));
  write(source / "part", "a later revision");
  open();
  execute({}, 1, nullptr, 3);
  const auto row = result(run)["candidates"][0];
  EXPECT_EQ(row["error"]["message_id"], "am.import.source_changed_during_import");
  EXPECT_EQ(row["in_trash"], true);
  clean();
}

TEST_F(ImportResilience, BlockedNetworkProbeDoesNotBlockOtherRootOrCancellation) {
  RecordProperty("req", "K-68|ADR-0054");
  using namespace std::chrono_literals;
  const auto remote = source / "remote", local = source / "local";
  write(remote / "mesh.obj", "v 1 2 3");
  write(local / "mesh.obj", "v 4 5 6");
  scan({remote, local});
  const auto run = enqueue();
  struct Gate {
    std::promise<void> release, imported;
    std::shared_future<void> resume = release.get_future().share();
  };
  auto gate = std::make_shared<Gate>();
  imp::RunHooks hooks;
  hooks.before_source_read = [remote](const auto& file) -> am::Result<void> {
    if (file.parent_path() == remote) return disconnected();
    return {};
  };
  hooks.root_available = [gate](const auto&) {
    gate->resume.wait();
    return false;
  };
  hooks.after_created = [gate](auto) -> am::Result<void> {
    gate->imported.set_value();
    return {};
  };
  am::jobs::HandlerRegistry registry;
  take(imp::register_import_jobs(registry, *catalog, "test", hooks));
  am::jobs::ExecutorOptions options;
  options.limits.jobs = 1;
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(catalog->job_store(), resources, registry, options);
  auto result = std::async(std::launch::async, [&] { return executor.run_until_idle(); });
  EXPECT_EQ(gate->imported.get_future().wait_for(30s), std::future_status::ready);
  const auto cancelled = executor.cancel(run.job_id);
  EXPECT_EQ(result.wait_for(30s), std::future_status::ready);
  gate->release.set_value();
  ASSERT_TRUE(cancelled);
  ASSERT_TRUE(result.get());
  const auto rows = children(run);
  EXPECT_EQ(std::count_if(rows.begin(), rows.end(), [](const auto& child) {
    return child.state == jc::JobState::cancelled;
  }), 1);
  EXPECT_EQ(take(catalog->indexer().count()), 1);
  clean();
}
