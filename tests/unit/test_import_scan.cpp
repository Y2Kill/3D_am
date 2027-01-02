#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

#include "am/application/import_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/import/run.hpp"
#include "am/services/import/draft.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "am/storage/asset_zip/reader.hpp"
#include "log_test_sink.hpp"
#include "zip_builder.hpp"
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
namespace fs = std::filesystem;
namespace imp = am::import;
namespace app = am::application;
using J = imp::PlanJson;
template <class T>
T take(am::Result<T> value) {
  if (!value) throw std::runtime_error(am::to_log_string(value.error()));
  return std::move(*value);
}
void take(am::Result<void> value) {
  if (!value) throw std::runtime_error(am::to_log_string(value.error()));
}
void write(const fs::path& file, std::string_view bytes) {
  fs::create_directories(am::paths::native(file.parent_path()));
  std::ofstream out(am::paths::native(file), std::ios::binary);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!out) throw std::runtime_error("Fixture write failed");
}
std::string bytes(const fs::path& file) {
  std::ifstream in(am::paths::native(file), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
std::string hash(std::string_view data) {
  auto h = take(am::asset_zip::Sha256::create());
  take(h.update(std::as_bytes(std::span(data.data(), data.size()))));
  const auto digest = take(h.finish());
  std::string out;
  constexpr char digits[] = "0123456789abcdef";
  for (auto byte : digest) {
    const auto b = std::to_integer<unsigned>(byte);
    out += digits[b >> 4];
    out += digits[b & 15];
  }
  return out;
}
auto snapshot(const fs::path& root) {
  std::map<fs::path, std::tuple<std::string, std::uintmax_t, fs::file_time_type, std::string>> out;
  out.emplace(fs::path{}, std::tuple("directory", 0, fs::last_write_time(am::paths::native(root)), std::string{}));
  for (const auto& entry : fs::recursive_directory_iterator(am::paths::native(root))) {
    const auto status = entry.symlink_status();
    const auto path = entry.path().lexically_relative(am::paths::native(root));
    if (fs::is_regular_file(status))
      out.emplace(path, std::tuple("file", fs::file_size(entry.path()), fs::last_write_time(entry.path()),
                                   hash(bytes(entry.path()))));
    else if (fs::is_directory(status))
      out.emplace(path, std::tuple("directory", 0, fs::last_write_time(entry.path()), std::string{}));
  }
  return out;
}
auto library_snapshot(const fs::path& root) {
  auto result = snapshot(root);
  // Match T-027's accepted check: database/ZIP/config bytes and mtimes.
  // SQLite's existing read-only WAL mode may create its transient sidecars.
  std::erase_if(result, [](const auto& item) {
    const auto& p = item.first;
    return p.extension() != ".sqlite" && p.extension() != ".zip" && p.filename() != "am-library.toml";
  });
  return result;
}
fs::path fresh() {
  auto root = fs::path(test_scratch::directory(AM_IMPORT_SCAN_ROOT)) / am::Uuid::v4().to_string();
  fs::create_directories(root);
  return root;
}
imp::ScanRequest request(const std::vector<fs::path>& roots, std::string_view profile = "default") {
  imp::ScanRequest r;
  r.roots = roots;
  r.profile = take(app::load_import_profile(profile));
  r.hooks.clock = [] { return std::chrono::system_clock::time_point(std::chrono::seconds(1795392000)); };
  return r;
}
J run(const imp::ScanRequest& r) {
  auto plan = take(imp::scan(r));
  auto encoded = imp::serialize_plan(plan);
  auto parsed = take(imp::parse_plan(encoded));
  fs::create_directories(test_scratch::artifact(AM_IMPORT_PLAN_CASES));
  write(fs::path(test_scratch::artifact(AM_IMPORT_PLAN_CASES)) / (am::Uuid::v4().to_string() + ".json"), encoded);
  return parsed.value;
}
const J& node(const J& plan, std::string_view filename) {
  for (const auto& value : plan["nodes"])
    if (value["name"].get<std::string>() == filename) return value;
  throw std::runtime_error("Node not found");
}
const J& entry(const J& plan, std::string_view filename) {
  const auto id = node(plan, filename)["id"];
  for (const auto& c : plan["candidates"])
    for (const auto& value : c["entries"])
      if (value["node"] == id) return value;
  throw std::runtime_error("Entry not found");
}
J legacy_matches(const J& candidate) {
  J out=J::array();
  for(const auto& match:candidate.at("matches")) for(auto e:match.at("evidence")) {
    e["kind"]=e.at("method");e["asset_id"]=match.at("asset_id");out.push_back(std::move(e));
  }
  return out;
}
bool evidence_kind(const J& candidate, std::string_view kind) {
  for (const auto& m : candidate.at("matches")) for (const auto& e : m.at("evidence"))
    if (e.at("kind") == std::string(kind)) return true;
  return false;
}
bool reason(const J& candidate, std::string_view value) {
  const auto& list = candidate["reasons"];
  return std::find(list.begin(), list.end(), std::string(value)) != list.end();
}
void zip(const fs::path& file, const std::vector<zip_test::Entry>& entries) {
  const auto data = zip_test::build(entries).bytes;
  write(file, {reinterpret_cast<const char*>(data.data()), data.size()});
}
std::error_code directory_link(const fs::path& target, const fs::path& link) {
  std::error_code error;
  fs::create_directory_symlink(target, link, error);
#ifdef _WIN32
  if (error) {
    const auto command = L"cmd.exe /d /v:off /c mklink /J \"" + link.wstring() + L"\" \"" + target.wstring() + L"\"";
    std::wstring mutable_command = command;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                       &startup, &process)) {
      WaitForSingleObject(process.hProcess, INFINITE);
      DWORD code = 1;
      GetExitCodeProcess(process.hProcess, &code);
      CloseHandle(process.hThread);
      CloseHandle(process.hProcess);
      if (code == 0) error.clear();
    }
  }
#endif
  return error;
}
am::library::OpenOptions capabilities() {
  am::library::OpenOptions out;
  out.capabilities.emplace();
  out.capabilities->mode = am::repository::StorageMode::full;
  return out;
}
}  // namespace
TEST(ImportScan, SingleFilesMultipleRootsSingleAndMixedInputs) {
  RecordProperty("req", "SC-1|SC-2|SC-8");
  const auto root = fresh();
  write(root / "one.bin", "one");
  write(root / "two.bin", "two");
  auto one = run(request({root / "one.bin"}));
  ASSERT_EQ(one["candidates"].size(), 1u);
  EXPECT_EQ(one["nodes"][0]["size"], "3");
  auto r = request({root / "one.bin", root / "two.bin"});
  EXPECT_EQ(run(r)["candidates"].size(), 2u);
  r.single_candidate = true;
  auto combined = run(r);
  ASSERT_EQ(combined["candidates"].size(), 1u);
  EXPECT_EQ(combined["candidates"][0]["entries"].size(), 2u);
  write(root / "folder" / "sub" / "part.stl", "solid part facet");
  auto mixed = run(request({root / "folder", root / "one.bin"}));
  ASSERT_EQ(mixed["candidates"].size(), 2u);
  EXPECT_EQ(mixed["candidates"][0]["directories"].size(), 2u);
}
TEST(ImportScan, EmptyDirectoriesZeroFilesAndUnknownTypesAreRetained) {
  RecordProperty("req", "SC-3|SC-11|SC-12|SC-16");
  const auto root = fresh();
  fs::create_directories(root / "empty");
  write(root / "zero", "");
  write(root / "unknown.opaque", "opaque");
  auto p = run(request({root}));
  ASSERT_EQ(p["candidates"].size(), 1u);
  EXPECT_TRUE(node(p, "empty")["empty"].get<bool>());
  bool directory_object = false;
  for (const auto& input : p["candidates"][0]["inputs"])
    for (const auto& object : input["objects"])
      if (object.contains("node") && object["node"] == node(p, "empty")["id"]) directory_object = true;
  EXPECT_TRUE(directory_object);
  EXPECT_EQ(node(p, "zero")["size"], "0");
  EXPECT_EQ(node(p, "unknown.opaque")["detected"], "unknown");
  EXPECT_EQ(entry(p, "zero")["decision"], "include");
  auto empty = run(request({root / "empty"}));
  EXPECT_TRUE(empty["nodes"][0]["empty"].get<bool>());
}
TEST(ImportScan, SignatureWinsOverExtensionAndSpecializedZipIsAFile) {
  RecordProperty("req", "SC-6|SC-10|K-8");
  const auto root = fresh();
  write(root / "fake.zip", std::string("Rar!\x1a\x07\0", 7));
  zip_test::Entry project;
  project.name = "3D/3dmodel.model";
  project.data = "<model/>";
  zip(root / "project.3mf", {project});
  auto p = run(request({root}));
  EXPECT_EQ(node(p, "fake.zip")["detected"], "archive.rar4");
  EXPECT_EQ(node(p, "project.3mf")["detected"], "project.3mf");
  bool file = false;
  for (const auto& input : p["candidates"][0]["inputs"])
    if (input["kind"] == "directory")
      for (const auto& object : input["objects"]) file = file || object["node"] == node(p, "project.3mf")["id"];
  EXPECT_TRUE(file);
}
TEST(ImportScan, TopLevelThreeMfIsRecognizedByOpcRelationships) {
  RecordProperty("req", "SC-6|SC-10|K-8");
  // T-054 item 2: a model part named only by _rels/.rels, with other ASCII case.
  const auto root = fresh();
  zip_test::Entry rels, model, plain;
  rels.name = "_rels/.rels";
  rels.data = "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"r\" "
              "Target=\"/Model/Main.MODEL\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>";
  model.name = "model/main.model";
  model.data = "<model/>";
  plain.name = "readme.txt";
  plain.data = "not a project";
  zip(root / "opc.3mf", {rels, model});
  zip(root / "plain.zip", {plain});
  auto p = run(request({root}));
  EXPECT_EQ(node(p, "opc.3mf")["detected"], "project.3mf");
  EXPECT_NE(node(p, "plain.zip")["detected"], "project.3mf");
}
TEST(ImportScan, StableByteOrderAndDeterministicSerialization) {
  RecordProperty("req", "SC-3");
  const auto root = fresh();
  write(root / "a" / "z", "one");
  write(root / "a.bin", "two");
  write(root / "Z", "three");
  auto r = request({root});
  auto first = take(imp::scan(r)), second = take(imp::scan(r));
  const auto stable = [](imp::ImportPlan plan) {
    // NTFS may finish updating directory mtime after its child's write closes.
    // Compare every other field byte-for-byte, including all file timestamps.
    for (auto& n : plan.value["nodes"])
      if (n["kind"] == "directory" && n.contains("mtime_ns")) n["mtime_ns"] = "0";
    return imp::serialize_plan(plan);
  };
  EXPECT_EQ(stable(first), stable(second));
  std::vector<std::string> paths;
  for (const auto& n : first.value["nodes"]) paths.push_back(n["path"].get<std::string>());
  EXPECT_TRUE(std::is_sorted(paths.begin(), paths.end()));
}
TEST(ImportScan, SourceTreeIsUnchangedAndOpensAreReadOnly) {
  RecordProperty("req", "SC-3|K-1");
  const auto root = fresh();
  write(root / "sub" / "data", std::string(100000, 'x'));
  const auto before = snapshot(root);
  auto r = request({root});
  r.hash_inputs = true;
  unsigned opens = 0;
  r.hooks.on_open = [&](const auto&, bool writable) {
    EXPECT_FALSE(writable);
    ++opens;
  };
  auto p = run(r);
  EXPECT_EQ(snapshot(root), before);
  EXPECT_GT(opens, 0u);
  EXPECT_EQ(node(p, "data")["sha256"], hash(std::string(100000, 'x')));
}
TEST(ImportScan, LinksAndCyclesAreRecordedWithoutFollowingButExplicitRootResolves) {
  RecordProperty("req", "SC-3|K-1");
  const auto root = fresh(), outside = fresh();
  write(outside / "outside-canary", "private");
  auto error = directory_link(outside, root / "link");
  if (error) {
    GTEST_SKIP() << "Source directory links/junctions cannot be created in this environment: " << error.message();
  }
  error = directory_link(root, root / "cycle");
  ASSERT_FALSE(error) << error.message();
  auto p = run(request({root}));
  EXPECT_EQ(node(p, "link")["kind"], "symlink");
  EXPECT_EQ(entry(p, "link")["decision"], "skip");
  EXPECT_EQ(entry(p, "cycle")["decision"], "skip");
  for (const auto& n : p["nodes"]) EXPECT_NE(n["name"], "outside-canary");
  auto direct = run(request({root / "link"}));
  EXPECT_EQ(node(direct, "outside-canary")["kind"], "file");
  auto rejected = app::scan_import(request({outside}), root / "link" / "forbidden.json");
  ASSERT_FALSE(rejected);
  EXPECT_EQ(rejected.error().message_id, "am.import.output_inside_source");
  EXPECT_FALSE(fs::exists(outside / "forbidden.json"));
}
TEST(ImportScan, RawInvalidNamesArePreservedWhenTheFilesystemRetainsThem) {
  RecordProperty("req", "SC-3|K-8");
  const auto root = fresh();
  fs::path malformed;
#ifdef _WIN32
  malformed = root / fs::path(std::wstring(L"bad") + static_cast<wchar_t>(0xd800) + L".bin");
#else
  malformed = root / fs::path(std::string("bad\xff.bin"));
#endif
  write(malformed, "raw");
  bool native_name_retained = false;
  for (const auto& entry : fs::directory_iterator(am::paths::native(root)))
    native_name_retained = native_name_retained || entry.path().filename().native() == malformed.filename().native();
  if (!native_name_retained) {
    GTEST_SKIP() << "The filesystem normalizes the invalid native filename before enumeration; this mount cannot "
                    "provide the raw-name fixture";
  }
  auto p = run(request({root}));
  bool raw = false;
  for (const auto& n : p["nodes"])
    if (n.contains("name_raw")) {
      raw = true;
      EXPECT_NE(n["name"].get<std::string>().find("\xef\xbf\xbd"), std::string::npos);
      EXPECT_TRUE(n.contains("path_raw"));
#ifdef _WIN32
      EXPECT_EQ(n["name_raw"], "62006100640000d82e00620069006e00");
      EXPECT_EQ(n["raw_encoding"], "utf-16le");
#else
      EXPECT_EQ(n["name_raw"], "626164ff2e62696e");
      EXPECT_EQ(n["raw_encoding"], "posix");
#endif
      EXPECT_EQ(n["path_raw"], n["name_raw"]);
    }
  EXPECT_TRUE(raw);
}
TEST(ImportScan, LongPathsArePreserved) {
  RecordProperty("req", "SC-3|K-8");
  const auto root = fresh();
  auto long_path = root;
  for (unsigned i = 0; i < 20; ++i) long_path /= std::string(20, 'p');
  write(long_path / "long.bin", "long");
  auto p = run(request({root}));
  EXPECT_EQ(node(p, "long.bin")["size"], "4");
}
TEST(ImportScan, CaseCollisionIsAWarningAndNeverARename) {
  RecordProperty("req", "SC-2|K-8");
  const auto root = fresh();
  write(root / "left" / "A.stl", "one");
  write(root / "right" / "a.stl", "two");
  auto r = request({root / "left" / "A.stl", root / "right" / "a.stl"});
  r.single_candidate = true;
  auto p = run(r);
  ASSERT_EQ(p["candidates"].size(), 1u);
  EXPECT_EQ(p["candidates"][0]["warnings"], J::array({"case_collision"}));
}
TEST(ImportScan, StatOpenHeaderAndDisappearanceFailuresAreLocal) {
  RecordProperty("req", "SC-13");
  for (auto failure : {imp::ScanIo::stat, imp::ScanIo::open, imp::ScanIo::header}) {
    const auto root = fresh();
    write(root / "bad.bin", "bad");
    write(root / "good.bin", "good");
    auto r = request({root});
    r.hooks.before_io = [&](const auto& path, imp::ScanIo operation) -> am::Result<void> {
      if (path.filename() == "bad.bin" && operation == failure)
        return am::Error::make(am::Errc::io_error, "Injected failure").id("am.import.node_unavailable");
      return {};
    };
    auto p = run(r);
    EXPECT_EQ(node(p, "bad.bin")["status"], "unavailable");
    EXPECT_EQ(entry(p, "bad.bin")["decision"], "ask");
    EXPECT_EQ(node(p, "good.bin")["status"], "available");
    EXPECT_TRUE(reason(p["candidates"][0], "has_unavailable"));
  }
  const auto root = fresh();
  write(root / "vanished", "gone");
  write(root / "good", "good");
  auto r = request({root});
  r.hooks.before_io = [&](const auto& path, imp::ScanIo operation) -> am::Result<void> {
    if (path.filename() == "vanished" && operation == imp::ScanIo::stat) fs::remove(path);
    return {};
  };
  auto p = run(r);
  EXPECT_EQ(node(p, "vanished")["status"], "unavailable");
}
TEST(ImportScan, DraftHashBytesAndDeferredFailures) {
  RecordProperty("req", "SC-1|ADR-0011");
  const auto root = fresh();
  write(root / "Folder A" / "part.obj", std::string(200000, 'a'));
  std::uint64_t total = 200000;
  for (auto folder : {"7z-split", "rar5-volumes", "7z-solid"}) {
    for (const auto& entry : fs::directory_iterator(fs::path(AM_ARCHIVE_FIXTURES) / folder)) {
      write(root / folder / entry.path().filename(), bytes(entry.path()));
      total += entry.file_size();
    }
  }
  // On Windows the directory timestamp can settle after the last handle closes.
  const auto fixed = fs::file_time_type::clock::now() - std::chrono::hours(1);
  for (const auto& entry : fs::recursive_directory_iterator(root)) fs::last_write_time(entry.path(), fixed);
  fs::last_write_time(root, fixed);
  auto r = request({root});
  r.hash_inputs = true;
  std::uint64_t done = 0;
  bool partial = false;
  r.on_progress = [&](const auto& p) {
    if (p.stage != imp::ScanStage::hashes) return;
    EXPECT_EQ(p.hash_total, total);
    EXPECT_GE(p.hashed_bytes, done);
    done = p.hashed_bytes;
    partial |= done > 0 && done < total;
  };
  auto draft = take(imp::ImportDraft::create(r));
  EXPECT_TRUE(partial);
  EXPECT_EQ(done, total);
  r.on_progress = {};
  EXPECT_EQ(take(draft.plan()).value, take(imp::scan(r)).value);

  write(root / "missing.obj", "removed");
  write(root / "unavailable.obj", "unreadable");
  write(root / "z.obj", "tail");
  // DrvFS can round a supplied timestamp. Set it the same way in both runs.
  fs::last_write_time(root / "missing.obj", fixed);
  fs::last_write_time(root, fixed);
  r.hooks.before_io = [&](const auto& path, imp::ScanIo op) -> am::Result<void> {
    if (op == imp::ScanIo::open && path.filename() == "missing.obj") fs::remove(path);
    if (op == imp::ScanIo::open && path.filename() == "unavailable.obj")
      return am::Error::make(am::Errc::io_error, "Unavailable");
    return {};
  };
  auto expected = take(imp::scan(r));
  write(root / "missing.obj", "removed");
  fs::last_write_time(root / "missing.obj", fixed);
  fs::last_write_time(root, fixed);
  bool unknown = false;
  r.on_progress = [&](const auto& p) {
    if (p.stage != imp::ScanStage::hashes) return;
    unknown |= !p.hash_total;
    if (p.hash_total) {
      EXPECT_LT(p.hashed_bytes, *p.hash_total);
    }
  };
  auto incomplete = take(imp::ImportDraft::create(r));
  EXPECT_TRUE(unknown);
  EXPECT_EQ(take(incomplete.plan()).value, expected.value);
  EXPECT_EQ(expected.value["scan"]["counts"]["unavailable"], 2);
  fs::remove_all(root);
}

TEST(ImportScan, StageProgressAndCancellation) {
  RecordProperty("req", "SC-1|ADR-0055");
  const auto work = fresh(), source = work / "input";
  zip_test::Entry model;
  model.name = "model.stl";
  zip(source / "models.zip", {model});
  const auto before = snapshot(source);
  auto r = request({source}, "folders");
  r.library = work / "library";
  take(am::library::Library::init(*r.library));
  r.hash_inputs = true;
  const auto baseline = run(r);
  using Stage = imp::ScanStage;
  std::set<Stage> seen;
  r.on_progress = [&](const imp::ScanProgress& p) {
    seen.insert(p.stage);
    EXPECT_FALSE(p.current.empty());
    if (p.stage == Stage::matching) EXPECT_EQ(p.files, 1u);
    if (p.stage == Stage::archives || p.stage == Stage::hashes) EXPECT_EQ(p.current.filename(), "models.zip");
  };
  EXPECT_EQ(run(r), baseline);
  EXPECT_EQ(seen.size(), 4u);
  for (auto stage : seen) {
    std::stop_source stop;
    r.stop = stop.get_token();
    r.on_progress = [&](const auto& p) { if (p.stage == stage) stop.request_stop(); };
    const auto result = imp::scan(r);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, am::Errc::cancelled);
  }
  EXPECT_EQ(snapshot(source), before);
}
TEST(ImportScan, UnavailableRootCancellationAndLimitAreExplicit) {
  RecordProperty("req", "SC-13");
  const auto root = fresh();
  EXPECT_FALSE(imp::scan(request({root / "missing"})));
  for (unsigned i = 0; i < 8; ++i) write(root / ("file" + std::to_string(i)), "payload");
  auto r = request({root});
  bool cancelled = false;
  r.cancelled = [&] { return cancelled; };
  r.on_progress = [&](const auto& p) {
    if (p.nodes >= 3) cancelled = true;
  };
  auto result = imp::scan(r);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, am::Errc::cancelled);
  r = request({root});
  r.profile.settings["limits"]["max_entries"] = 3;
  auto p = run(r);
  EXPECT_EQ(p["nodes"].size(), 3u);
  EXPECT_EQ(p["scan"]["completeness"], "incomplete");
  EXPECT_EQ(p["scan"]["limits_hit"], J::array({"max_entries"}));
}
TEST(ImportScan, ExclusionsAreProfileControlledAndDuplicatesStayIncluded) {
  RecordProperty("req", "SC-12|K-8");
  const auto root = fresh();
  write(root / "__MACOSX" / "._part.3mf", std::string("\0\5\x16\7", 4));
  write(root / "._x.3mf", "ordinary");
  write(root / ".DS_Store", std::string("\0\0\0\1Bud1", 8));
  write(root / "Thumbs.db", std::string("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8));
  write(root / "a" / "duplicate", "same");
  write(root / "b" / "duplicate", "same");
  auto r = request({root});
  auto p = run(r);
  EXPECT_EQ(entry(p, "._part.3mf")["decision"], "exclude");
  EXPECT_EQ(entry(p, "._x.3mf")["decision"], "include");
  EXPECT_EQ(entry(p, ".DS_Store")["decision"], "exclude");
  EXPECT_EQ(entry(p, "Thumbs.db")["decision"], "exclude");
  unsigned duplicates = 0;
  for (const auto& e : p["candidates"][0]["entries"])
    if (e["decision"] == "include") ++duplicates;
  EXPECT_GE(duplicates, 3u);
  r.profile.settings["exclusions"]["rules"] = J::array();
  p = run(r);
  EXPECT_EQ(entry(p, "._part.3mf")["decision"], "include");
  r.profile.settings["exclusions"]["rules"] = J::array({"unknown"});
  auto invalid = imp::scan(r);
  ASSERT_FALSE(invalid);
  EXPECT_EQ(invalid.error().message_id, "am.import.profile_invalid");
}
TEST(ImportScan, VolumesHaveMissingIndicesRemainUnconfirmedAndStayTogetherAcrossRoots) {
  RecordProperty("req", "SC-6|SC-13");
  const auto root = fresh();
  for (const auto* name : {"X.part1.rar", "X.part2.rar", "X.part4.rar", "Y.7z.001", "Y.7z.002", "Z.rar", "Z (2).rar"})
    write(root / name, "opaque");
  auto configured = request({root});
  configured.profile.settings["volumes"]["copy_suffix"] = true;
  auto p = run(configured);
  ASSERT_EQ(p["candidates"][0]["volume_sets"].size(), 3u);
  bool missing = false;
  for (const auto& v : p["candidates"][0]["volume_sets"]) {
    EXPECT_FALSE(v["confirmed"].get<bool>());
    if (v["scheme"] == "rar_part") {
      EXPECT_EQ(v["missing_indices"], J::array({3}));
      missing = true;
    }
  }
  EXPECT_TRUE(missing);
  auto separate = run(request({root / "X.part1.rar", root / "X.part2.rar"}));
  ASSERT_EQ(separate["candidates"].size(), 1u);
  EXPECT_EQ(separate["candidates"][0]["volume_sets"][0]["members"].size(), 2u);
  EXPECT_TRUE(reason(separate["candidates"][0], "volume_set_kept_together"));
}
TEST(ImportScan, CopySuffixDefaultsOffAndOnlyAnExplicitProfileEnablesTheHypothesis) {
  RecordProperty("req", "SC-6|SC-13|ADR-0029");
  const auto work = fresh();
  const auto source = work / "source";
  write(source / "X.rar", "opaque head");
  write(source / "X (2).rar", "opaque copy");
  const auto defaults = run(request({source}));
  EXPECT_TRUE(defaults["candidates"][0]["volume_sets"].empty());
  auto absent = request({source});
  absent.profile.settings.erase("volumes");
  EXPECT_TRUE(run(absent)["candidates"][0]["volume_sets"].empty());
  const auto telegram = run(request({source}, "telegram"));
  ASSERT_EQ(telegram["candidates"][0]["volume_sets"].size(), 1u);
  EXPECT_FALSE(telegram["candidates"][0]["volume_sets"][0]["confirmed"]);
  EXPECT_EQ(telegram["scan"]["completeness"], "complete"); // T-043 V-6: these are naming hints, not damaged archives.
  EXPECT_EQ(telegram["candidates"][0]["action"], "ask");
  EXPECT_TRUE(telegram["archives"].empty());
  const auto custom = work / "profile.toml";
  write(custom, "id=\"custom\"\nversion=1\n");
  EXPECT_TRUE(run(request({source}, custom.string()))["candidates"][0]["volume_sets"].empty());
  write(custom, "id=\"custom\"\nversion=1\n[volumes]\ncopy_suffix=true\n");
  EXPECT_EQ(run(request({source}, custom.string()))["candidates"][0]["volume_sets"].size(), 1u);
}
TEST(ImportScan, TelegramContextDepthLooseInputsAndUrlAdvertisement) {
  RecordProperty("req", "SC-3|SC-5|SC-8|SC-16");
  const auto root = fresh();
  write(root / "Channel" / "Model" / "part.bin", "payload");
  write(root / "Channel" / "loose.bin", "loose");
  write(root / "Channel" / "Bundle.part1.rar", "volume one");
  write(root / "Channel" / "Bundle.part2.rar", "volume two");
  write(root / "Channel" / "Model" / "safe.url", "[InternetShortcut]\r\nURL=https://example.invalid/model\r\n");
  write(root / "Channel" / "Model" / "ad.url", "[InternetShortcut]\nURL=https://example.invalid/FREEdownload\n");
  auto p = run(request({root}, "telegram"));
  ASSERT_EQ(p["candidates"].size(), 3u);
  bool model = false, loose = false, ad = false, safe = false, bundle = false;
  for (const auto& c : p["candidates"]) {
    if (c["base_path"] == "Channel/Model") {
      model = true;
      EXPECT_EQ(c["context"]["sources"][0]["name"], "Channel");
      EXPECT_FALSE(c["context"]["sources"][0]["confirmed"].get<bool>());
      for (const auto& link : c["suggested_links"]) {
        EXPECT_FALSE(link["ad"].get<bool>());
        safe = true;
      }
      for (const auto& link : c["filtered_links"]) ad = ad || link["ad"].get<bool>();
    }
    if (c["confidence"] == "low") loose = true;
    if (!c["volume_sets"].empty()) {
      bundle = true;
      EXPECT_EQ(c["volume_sets"][0]["members"].size(), 2u);
      EXPECT_TRUE(reason(c, "volume_set_kept_together"));
    }
  }
  EXPECT_TRUE(model);
  EXPECT_TRUE(loose);
  EXPECT_TRUE(ad);
  EXPECT_TRUE(safe);
  EXPECT_TRUE(bundle);
  EXPECT_EQ(p["profile"]["not_applied"], J::array({"previews", "groups"}));
}
TEST(ImportScan, ReadyAssetsAreSeparatedEvenWithSingleAndInvalidAssetsAsk) {
  RecordProperty("req", "SC-14|SC-3|SC-2");
  const auto root = fresh();
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "pos-minimal" / "asset.zip", root / "ready.zip");
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / "neg-v2-dimension" / "asset.zip", root / "bad.zip");
  write(root / "part.bin", "payload");
  zip_test::Entry ordinary;
  ordinary.name = "part.bin";
  zip(root / "ordinary.zip", {ordinary});
  for (bool single : {false, true}) {
    auto r = request({root});
    r.single_candidate = single;
    auto p = run(r);
    unsigned ready = 0, invalid = 0, fresh_candidates = 0;
    for (const auto& c : p["candidates"]) {
      if (c["kind"] == "ready_asset") {
        ++ready;
        EXPECT_EQ(c["inputs"].size(), 1u);
        if (reason(c, "ready_asset_invalid")) {
          ++invalid;
          EXPECT_EQ(c["action"], "ask");
        } else {
          EXPECT_TRUE(c.contains("asset_id"));
          EXPECT_TRUE(c.contains("revision"));
        }
      } else {
        ++fresh_candidates;
        EXPECT_TRUE(reason(c, "ready_asset_separated"));
      }
    }
    EXPECT_EQ(ready, 2u);
    EXPECT_EQ(invalid, 1u);
    EXPECT_EQ(fresh_candidates, 1u);
  }
  auto r = request({root / "ready.zip", root / "bad.zip"});
  r.single_candidate = true;
  auto p = run(r);
  ASSERT_EQ(p["candidates"].size(), 2u);
  for (const auto& c : p["candidates"]) EXPECT_EQ(c["kind"], "ready_asset");
}
TEST(ImportScan, ReadyAssetExclusionConflictsAskAndKeepTheRule) {
  RecordProperty("req", "SC-14|SC-3|SC-2|ADR-0011");
  for (const auto* fixture : {"pos-minimal", "neg-v2-dimension"}) {
    for (const auto* filename : {"desktop.ini", ".DS_Store"}) {
      const auto root = fresh();
      fs::copy_file(fs::path(AM_GOLDEN_FIXTURES) / fixture / "asset.zip", root / filename);
      write(root / "part.bin", "payload");
      for (bool single : {false, true}) {
        auto r = request({root});
        r.single_candidate = single;
        auto p = run(r);
        ASSERT_EQ(p["candidates"].size(), 2u);
        unsigned ready = 0, remainder = 0;
        for (const auto& c : p["candidates"]) {
          if (c["kind"] == "ready_asset") {
            ++ready;
            EXPECT_EQ(c["action"], "ask");
            EXPECT_TRUE(reason(c, "ready_asset_exclusion_conflict"));
            EXPECT_TRUE(
                reason(c, std::string_view(fixture) == "pos-minimal" ? "ready_asset_manifest" : "ready_asset_invalid"));
            ASSERT_EQ(c["entries"].size(), 1u);
            EXPECT_EQ(c["entries"][0]["decision"], "ask");
            EXPECT_EQ(c["entries"][0]["rule_id"],
                      std::string_view(filename) == "desktop.ini" ? "windows.desktop_ini" : "macos.ds_store");
            EXPECT_EQ(c["entries"][0]["confidence"], "probable");
            if (std::string_view(filename) == "desktop.ini") {
              EXPECT_EQ(c["entries"][0]["explanation_id"], "am.import.exclusion.signature_conflict");
            }
          } else {
            ++remainder;
            EXPECT_TRUE(reason(c, "ready_asset_separated"));
            EXPECT_EQ(c["action"], "import");
          }
        }
        EXPECT_EQ(ready, 1u);
        EXPECT_EQ(remainder, 1u);
      }
    }
  }
}
TEST(ImportScan, CloudPlaceholderMetadataIsRetainedWithoutOpeningOrHashing) {
  RecordProperty("req", "SC-3|K-130");
  const auto root = fresh();
  write(root / "online.bin", "not locally materialized");
  write(root / "dedup.bin", "deduplicated payload");
  write(root / "cloud-dir" / "local.bin", "local payload");
  const auto before = snapshot(root);
  auto r = request({root});
  r.hash_inputs = true;
  r.hooks.node_data = [&](const auto& path) -> am::Result<am::paths::WindowsNodeData> {
    auto actual = am::paths::node_info(path);
    if (!actual) return actual.error();
    am::paths::WindowsNodeData raw;
    raw.attributes = actual->kind == am::paths::NodeKind::directory ? 0x10 : 0;
    raw.size = actual->size;
    raw.mtime_ns = actual->mtime_ns;
    if (path.filename() == "online.bin") raw.attributes |= 0x400000;
    if (path.filename() == "cloud-dir") raw.attributes |= 0x400000;
    if (path.filename() == "dedup.bin") {
      raw.attributes |= 0x400;
      raw.reparse_tag = 0x80000013;
    }
    return raw;
  };
  unsigned forbidden_opens = 0, local_opens = 0;
  r.hooks.on_open = [&](const auto& path, bool writable) {
    EXPECT_FALSE(writable);
    if (path.filename() == "online.bin")
      ++forbidden_opens;
    else
      ++local_opens;
  };
  r.hooks.before_io = [&](const auto& path, imp::ScanIo kind) -> am::Result<void> {
    if (path.filename() == "online.bin") {
      EXPECT_EQ(kind, imp::ScanIo::stat);
    }
    return {};
  };
  const auto plan = run(r);
  EXPECT_EQ(plan["scan"]["completeness"], "incomplete");
  unsigned placeholders = 0;
  for (const auto& node : plan["nodes"]) {
    if (node["name"] != "online.bin") continue;
    ++placeholders;
    EXPECT_EQ(node["kind"], "file");
    EXPECT_EQ(node["status"], "unavailable");
    EXPECT_EQ(node["problem"]["code"], "cloud_placeholder");
    EXPECT_EQ(node["problem"]["message_id"], "am.import.cloud_placeholder");
    EXPECT_TRUE(node.contains("size"));
    EXPECT_TRUE(node.contains("mtime_ns"));
    EXPECT_FALSE(node.contains("sha256"));
    for (const auto& candidate : plan["candidates"])
      for (const auto& entry : candidate["entries"])
        if (entry["node"] == node["id"]) {
          EXPECT_EQ(entry["decision"], "ask");
          EXPECT_EQ(candidate["action"], "ask");
          EXPECT_TRUE(reason(candidate, "has_unavailable"));
        }
  }
  EXPECT_EQ(placeholders, 1u);
  EXPECT_EQ(forbidden_opens, 0u);
  EXPECT_EQ(local_opens, 2u);
  EXPECT_EQ(snapshot(root), before);
  r.roots = {root / "online.bin"};
  const auto single = run(r);
  EXPECT_EQ(single["nodes"][0]["status"], "unavailable");
  EXPECT_EQ(single["candidates"][0]["action"], "ask");
  EXPECT_EQ(forbidden_opens, 0u);
}
TEST(ImportScan, PngUnderAServiceFilenameAsksInsteadOfBeingExcluded) {
  RecordProperty("req", "SC-3|ADR-0011");
  const auto root = fresh();
  write(root / "desktop.ini", "\x89PNG\r\n\x1a\n");
  const auto plan = run(request({root}));
  ASSERT_EQ(plan["candidates"].size(), 1u);
  const auto& entry = plan["candidates"][0]["entries"][0];
  EXPECT_EQ(entry["decision"], "ask");
  EXPECT_EQ(entry["confidence"], "probable");
  EXPECT_EQ(entry["explanation_id"], "am.import.exclusion.signature_conflict");
}
TEST(ImportScan, ProfilesAreEmbeddedStrictAndKeepTheirOriginalByteHash) {
  RecordProperty("req", "SC-3");
  const auto root = fresh();
  auto profile = take(app::load_import_profile());
  EXPECT_EQ(profile.settings["id"], "default");
  auto telegram = take(app::load_import_profile("telegram"));
  EXPECT_EQ(telegram.settings["id"], "telegram");
  const auto project = fs::path(AM_GOLDEN_FIXTURES).parent_path().parent_path().parent_path();
  EXPECT_EQ(profile.sha256, hash(bytes(project / "profiles" / "default.toml")));
  EXPECT_EQ(telegram.sha256, hash(bytes(project / "profiles" / "telegram.toml")));
  const std::string source = "id=\"custom\"\r\nversion=1\r\n[boundaries]\r\ncandidate=\"root\"\r\n";
  write(root / "profile.toml", source);
  auto custom = take(app::load_import_profile((root / "profile.toml").string()));
  EXPECT_EQ(custom.sha256, hash(source));
  for (const auto& [text, pointer] : std::array<std::pair<std::string, std::string>, 5>{
           {{"id=\"bad\"\nversion=1\nunknown=true", "/unknown"},
            {"id=\"bad\"\nversion=1\n[boundaries]\ncontext_levels=\"one\"", "/boundaries/context_levels"},
            {"id=\"bad\"\nversion=1\n[provenance]\nurl_ad_patterns=[\"[\"]", "/provenance/url_ad_patterns"},
            {"id=\"bad\"\nversion=1\n[previews]\nprimary=7", "/previews/primary"},
            {"id=\"bad\"\nversion=1\n[limits]\nmax_ratio=nan", "/limits/max_ratio"}}}) {
    write(root / "bad.toml", text);
    auto invalid = app::load_import_profile((root / "bad.toml").string());
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().ctx.detail, pointer);
  }
}
TEST(ImportScan, ReadOnlyMatchingUsesNamesHashesAndNeverTouchesLibraryAssets) {
  RecordProperty("req", "SC-15|K-1");
  const auto work = fresh(), source = work / "source", library = work / "library";
  const std::string payload = "Unique matching payload";
  write(source / "Part.bin", payload);
  take(am::library::Library::init(library));
  {
    auto catalog = take(am::catalog::Catalog::open(library, capabilities()));
    am::repository::CreateRequest create;
    am::repository::AddFiles add;
    const auto input = am::Uuid::v4().to_string(), object = am::Uuid::v4().to_string(),
               file = am::Uuid::v4().to_string();
    add.input = {{"id", input},
                 {"imported_at", "2026-11-23T00:00:00.000Z"},
                 {"mode", "strict"},
                 {"completeness", "complete"},
                 {"objects", am::repository::Json::array({{{"id", object},
                                                           {"kind", "file"},
                                                           {"name", "part.bin"},
                                                           {"size_bytes", std::to_string(payload.size())},
                                                           {"sha256", hash(payload)}}})},
                 {"entries", am::repository::Json::array()}};
    am::repository::FileInput f;
    f.path = "Part.bin";
    f.source = source / "Part.bin";
    f.file_id = file;
    add.files.push_back(f);
    create.files.push_back(add);
    take(catalog.create(create));
  }
  const auto before_source = snapshot(source), before_library = library_snapshot(library);
  auto r = request({source / "Part.bin"});
  r.library = library;
  unsigned library_reads = 0;
  r.hooks.on_library_asset_read = [&](const auto&) { ++library_reads; };
  auto weak = run(r);
  ASSERT_EQ(weak["candidates"][0]["action"], "ask");
  EXPECT_EQ(legacy_matches(weak["candidates"][0])[0]["kind"], "name_size");
  r.hash_inputs = r.skip_identical = true;
  auto exact = run(r);
  bool input_hash = false, file_hash = false;
  for (const auto& m : legacy_matches(exact["candidates"][0])) {
    input_hash = input_hash || m["kind"] == "sha256_input";
    file_hash = file_hash || m["kind"] == "sha256_file";
  }
  EXPECT_TRUE(input_hash);
  EXPECT_TRUE(file_hash);
  EXPECT_EQ(exact["candidates"][0]["action"], "skip");
  EXPECT_EQ(snapshot(source), before_source);
  EXPECT_EQ(library_snapshot(library), before_library);
  EXPECT_EQ(library_reads, 0u);
  write(source / "Other.bin", "not a known input");
  r.roots = {source};
  auto partial = run(r);
  EXPECT_EQ(partial["candidates"][0]["action"], "ask");
  fs::remove(source / "Other.bin");
  write(source / "hidden" / "unreadable", "hidden payload");
  r.hooks.before_io = [](const auto& path, imp::ScanIo io) -> am::Result<void> {
    if (path.filename() == "hidden" && io == imp::ScanIo::enumerate)
      return am::Error::make(am::Errc::io_error, "Injected enumeration failure").id("am.import.node_unavailable");
    return {};
  };
  auto incomplete = run(r);
  EXPECT_EQ(incomplete["candidates"][0]["action"], "ask");
  r.hash_inputs = false;
  EXPECT_FALSE(imp::scan(r));
}
TEST(ImportScan, ExactInputMatchDoesNotOverrideReadyAssetExclusionConflict) {
  RecordProperty("req", "SC-14|SC-15|ADR-0011");
  const auto work = fresh(), source = work / "source", library = work / "library";
  const auto payload = bytes(fs::path(AM_GOLDEN_FIXTURES) / "pos-minimal" / "asset.zip");
  write(source / "desktop.ini", payload);
  take(am::library::Library::init(library));
  {
    auto catalog = take(am::catalog::Catalog::open(library, capabilities()));
    am::repository::CreateRequest create;
    am::repository::AddFiles add;
    add.input = {{"id", am::Uuid::v4().to_string()},
                 {"imported_at", "2026-11-23T00:00:00.000Z"},
                 {"mode", "strict"},
                 {"completeness", "complete"},
                 {"objects", am::repository::Json::array({{{"id", am::Uuid::v4().to_string()},
                                                           {"kind", "file"},
                                                           {"name", "desktop.ini"},
                                                           {"size_bytes", std::to_string(payload.size())},
                                                           {"sha256", hash(payload)}}})},
                 {"entries", am::repository::Json::array()}};
    am::repository::FileInput file;
    file.path = "asset.bin";
    file.source = source / "desktop.ini";
    file.file_id = am::Uuid::v4().to_string();
    add.files.push_back(file);
    create.files.push_back(add);
    take(catalog.create(create));
  }
  auto r = request({source});
  r.library = library;
  r.hash_inputs = r.skip_identical = true;
  const auto p = run(r);
  ASSERT_EQ(p["candidates"].size(), 1u);
  const auto& c = p["candidates"][0];
  EXPECT_EQ(c["kind"], "ready_asset");
  EXPECT_EQ(c["action"], "ask");
  EXPECT_TRUE(reason(c, "ready_asset_exclusion_conflict"));
  EXPECT_EQ(c["entries"][0]["decision"], "ask");
  bool exact = false;
  for (const auto& match : legacy_matches(c)) exact = exact || match["kind"] == "sha256_input";
  EXPECT_TRUE(exact);
}
TEST(ImportScan, LibraryOverlapIsRejectedInBothDirectionsBeforeTraversal) {
  RecordProperty("req", "SC-3|SC-15|K-1");
  const auto root = fresh(), library = root / "library";
  take(am::library::Library::init(library));
  for (const auto& source : std::vector<fs::path>{root, library / "assets"}) {
    auto r = request({source});
    r.library = library;
    unsigned operations = 0;
    r.hooks.before_io = [&](const auto&, imp::ScanIo) -> am::Result<void> {
      ++operations;
      return {};
    };
    auto result = imp::scan(r);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, am::Errc::invalid_argument);
    EXPECT_EQ(result.error().message_id, "am.import.library_overlaps_source");
    EXPECT_EQ(operations, 0u);
    auto publication = app::scan_import(r, fresh() / "plan.json");
    ASSERT_FALSE(publication);
    EXPECT_EQ(publication.error().message_id, "am.import.library_overlaps_source");
    EXPECT_EQ(operations, 0u);
  }
  const auto before = snapshot(root);
  auto without_matching = run(request({root}));
  EXPECT_FALSE(without_matching["nodes"].empty());
  EXPECT_EQ(snapshot(root), before);
}
TEST(ImportScan, SameAssetIdDistinguishesSameAndNewerRevision) {
  RecordProperty("req", "SC-14|SC-15");
  const auto work = fresh(), source = work / "source", first = work / "first", library = work / "library";
  fs::create_directories(source);
  take(am::library::Library::init(first));
  take(am::library::Library::init(library));
  const auto id = am::Uuid::v4().to_string();
  {
    auto a = take(am::catalog::Catalog::open(first, capabilities())),
         b = take(am::catalog::Catalog::open(library, capabilities()));
    am::repository::CreateRequest create;
    create.asset_id = id;
    auto original = take(a.create(create));
    take(b.create(create));
    am::repository::ChangeRequest change;
    change.ref = original.change.ref;
    change.expected_rev = 1;
    am::repository::SetMetadata edit;
    edit.field = "title";
    edit.value = am::repository::Json("Updated");
    change.ops.push_back(edit);
    take(a.change(change));
    fs::copy_file(first / "assets" / id.substr(34) / (id + ".zip"), source / "newer.zip");
    fs::copy_file(library / "assets" / id.substr(34) / (id + ".zip"), source / "same.zip");
  }
  const auto before = library_snapshot(library);
  auto r = request({source});
  r.library = library;
  auto p = run(r);
  std::set<std::string> relations;
  for (const auto& c : p["candidates"]) {
    EXPECT_EQ(c["kind"], "ready_asset");
    EXPECT_TRUE(reason(c, "ready_asset_manifest"));
    EXPECT_EQ(c["action"], "ask");
    for (const auto& m : legacy_matches(c))
      if (m["kind"] == "same_asset_id") relations.insert(m["relation"].get<std::string>());
  }
  EXPECT_EQ(relations, (std::set<std::string>{"same_revision_same_content", "newer"}));
  EXPECT_EQ(library_snapshot(library), before);
}
TEST(ImportScan, MatchingReadsCommittedWalWhileWriterIsOpen) {
  RecordProperty("req", "SC-15|K-1");
  const auto work = fresh(), library = work / "library", source = work / "source";
  fs::create_directories(source);
  take(am::library::Library::init(library));
  auto writer = take(am::catalog::Catalog::open(library, capabilities()));
  am::repository::CreateRequest create;
  auto asset = take(writer.create(create));
  const auto id = asset.change.ref.asset_id;
  fs::copy_file(library / "assets" / id.substr(34) / (id + ".zip"), source / "ready.zip");
  const auto before = library_snapshot(library);
  auto r = request({source});
  r.library = library;
  auto p = run(r);
  ASSERT_EQ(p["candidates"].size(), 1u);
  bool matched = false;
  for (const auto& m : legacy_matches(p["candidates"][0])) matched = matched || m["kind"] == "same_asset_id";
  EXPECT_TRUE(matched);
  EXPECT_EQ(library_snapshot(library), before);
}
TEST(ImportScan, UnavailableDirectoryAsksAndLifecycleIsLoggedAfterCancellation) {
  RecordProperty("req", "SC-13|NFR-14.4.9");
  const auto root = fresh();
  write(root / "blocked" / "part", "payload");
  write(root / "good", "good");
  auto sink = std::make_shared<log_tests::MemorySink>();
  am::log::set_sink(sink);
  struct Reset {
    ~Reset() { am::log::set_sink(nullptr); }
  } reset;
  auto r = request({root});
  r.hooks.before_io = [](const auto& path, imp::ScanIo io) -> am::Result<void> {
    if (path.filename() == "blocked" && io == imp::ScanIo::enumerate)
      return am::Error::make(am::Errc::io_error, "Injected directory failure").id("am.import.node_unavailable");
    return {};
  };
  auto p = run(r);
  EXPECT_EQ(node(p, "blocked")["status"], "unavailable");
  EXPECT_TRUE(reason(p["candidates"][0], "has_unavailable"));
  EXPECT_EQ(p["candidates"][0]["action"], "ask");
  r = request({root});
  r.cancelled = [] { return true; };
  auto cancelled = imp::scan(r);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  bool stopped = false, path_kind = false;
  unsigned started = 0, finished = 0;
  for (const auto& row : sink->rows) {
    const auto record = J::parse(row);
    if (record["event"] == "import.scan.started") ++started;
    if (record["event"] == "import.scan.finished") {
      ++finished;
      stopped = stopped || record["fields"]["outcome"] == "stopped";
    }
    if (record["event"] == "import.scan.node_unavailable") path_kind = record["kinds"]["path"] == "path";
  }
  EXPECT_EQ(started, 2u);
  EXPECT_EQ(finished, 2u);
  EXPECT_TRUE(stopped);
  EXPECT_TRUE(path_kind);
}
TEST(ImportScan, MeasuresTenThousandFilesWithAndWithoutHashWithoutThreshold) {
  RecordProperty("req", "SC-3");
  const auto root = fresh();
  for (unsigned d = 0; d < 1000; ++d)
    for (unsigned f = 0; f < 10; ++f)
      write(root / std::to_string(d) / ("file" + std::to_string(f)), "synthetic payload");
  for (bool hash_inputs : {false, true}) {
    auto r = request({root});
    r.hash_inputs = hash_inputs;
    const auto start = std::chrono::steady_clock::now();
    auto p = take(imp::scan(r));
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    EXPECT_EQ(p.value["nodes"].size(), 11001u);
    std::cout << "IMPORT_SCAN_COST hash=" << hash_inputs << " nodes=" << p.value["nodes"].size()
              << " seconds=" << seconds << " us_per_node=" << seconds * 1e6 / 11001 << '\n';
  }
}

TEST(ImportScan, CompleteSetsAndOverlapNeverEnableAutomaticSkip) {
  RecordProperty("req", "K-33|SC-15");
  const auto work=fresh(), source=work/"source", library=work/"library";
  take(am::library::Library::init(library));
  am::repository::CreateRequest create;
  am::repository::AddFiles add;
  add.input={{"id",am::Uuid::v4().to_string()},{"imported_at","2026-12-13T00:00:00.000Z"},
    {"mode","strict"},{"completeness","complete"},
    {"objects",J::array({{{"id",am::Uuid::v4().to_string()},{"kind","directory"},{"name","prior-input"}}})},
    {"entries",J::array()}};
  for(unsigned i=0;i<4;++i) {
    const auto name="part"+std::to_string(i)+".bin";
    write(source/name,"unique payload "+std::to_string(i));
    am::repository::FileInput f;f.path=name;f.source=source/name;f.file_id=am::Uuid::v4().to_string();
    add.files.push_back(f);
  }
  create.files.push_back(add);
  {auto catalog=take(am::catalog::Catalog::open(library,capabilities()));take(catalog.create(create));}
  write(source/"duplicate.bin","unique payload 0");
  write(source/"empty", "");
  auto r=request({source});r.library=library;r.hash_inputs=r.skip_identical=true;
  auto equal=run(r);
  ASSERT_EQ(equal["candidates"].size(),1u);
  EXPECT_TRUE(evidence_kind(equal["candidates"][0],"set_equal"));
  EXPECT_EQ(equal["candidates"][0]["action"],"ask");
  zip_test::Entry inner_entry;inner_entry.name="extra.bin";inner_entry.data="unhashed nested payload";
  const auto inner=zip_test::build({inner_entry}).bytes;
  zip_test::Entry opaque;opaque.name="inner.zip";
  opaque.data.assign(reinterpret_cast<const char*>(inner.data()),inner.size());
  zip(source/"outer.zip",{opaque});
  r.profile.settings["nested"]["action"]="preserve";
  const auto incomplete=run(r);
  EXPECT_FALSE(evidence_kind(incomplete["candidates"][0],"set_equal"));
  EXPECT_FALSE(evidence_kind(incomplete["candidates"][0],"set_overlap"));
  opaque.data.resize(opaque.data.size()-1);
  zip(source/"outer.zip",{opaque});r.profile.settings["nested"]["action"]="expand";
  const auto unreadable=run(r);
  EXPECT_FALSE(evidence_kind(unreadable["candidates"][0],"set_equal"));
  EXPECT_FALSE(evidence_kind(unreadable["candidates"][0],"set_overlap"));
  fs::remove(source/"outer.zip");
  fs::remove(source/"part2.bin");fs::remove(source/"part3.bin");
  auto overlap=run(r);
  EXPECT_TRUE(evidence_kind(overlap["candidates"][0],"set_overlap"));
  EXPECT_EQ(overlap["candidates"][0]["action"],"ask");
  for(const auto& m:overlap["candidates"][0]["matches"])for(const auto& e:m["evidence"])
    if(e["method"]=="set_overlap") {EXPECT_DOUBLE_EQ(e["score"].get<double>(),0.5);}
  r.hash_inputs=r.skip_identical=false;
  auto fast=run(r);
  EXPECT_FALSE(evidence_kind(fast["candidates"][0],"set_equal"));
  EXPECT_FALSE(evidence_kind(fast["candidates"][0],"set_overlap"));
}
TEST(ImportScan, FullInputAndFileReferencesAreNotTruncatedAtTwenty) {
  RecordProperty("req", "K-33|SC-15");
  const auto work=fresh(), source=work/"source.bin", library=work/"library";
  write(source,"same payload");take(am::library::Library::init(library));
  am::repository::CreateRequest create;am::repository::AddFiles add;
  add.input={{"id",am::Uuid::v4().to_string()},{"imported_at","2026-12-13T00:00:00.000Z"},
    {"mode","strict"},{"completeness","complete"},{"objects",J::array()},{"entries",J::array()}};
  for(unsigned i=0;i<25;++i) {
    add.input["objects"].push_back({{"id",am::Uuid::v4().to_string()},{"kind","file"},
      {"name","source.bin"},{"size_bytes","12"},{"sha256",hash("same payload")}});
    am::repository::FileInput f;f.path="copy"+std::to_string(i)+".bin";f.source=source;f.file_id=am::Uuid::v4().to_string();add.files.push_back(f);
  }
  create.files.push_back(add);
  {auto catalog=take(am::catalog::Catalog::open(library,capabilities()));take(catalog.create(create));}
  auto r=request({source});r.library=library;r.hash_inputs=r.skip_identical=true;r.matching.max_file_fanout=1;
  auto p=run(r);const auto& c=p["candidates"][0];
  ASSERT_EQ(c["matches"].size(),1u);
  std::map<std::string,std::set<std::string>> refs;
  for(const auto& e:c["matches"][0]["evidence"])if(e.contains("object_id")) {
    EXPECT_EQ(e["node"],p["nodes"][0]["id"]);
    refs[e["method"].get<std::string>()].insert(e["object_id"].get<std::string>());
  }
  EXPECT_EQ(refs["sha256_input"].size(),25u);EXPECT_EQ(refs["sha256_file"].size(),25u);
  EXPECT_EQ(c["action"],"skip");
  EXPECT_EQ(p["scan"]["matching"]["fanout_skipped"]["sha256_input"],0);
  const auto summary=J::parse(take(app::scan_import(r,work/"published.json")).value.dump());
  EXPECT_EQ(summary["matches"],c["matches"][0]["evidence"].size());
  EXPECT_EQ(summary["matched_candidates"],1);
  // Another owner suppresses the shared keys, regardless of record multiplicity.
  create.asset_id=am::Uuid::v4().to_string();
  {auto catalog=take(am::catalog::Catalog::open(library,capabilities()));take(catalog.create(create));}
  const auto suppressed=run(r);
  EXPECT_EQ(suppressed["scan"]["matching"]["fanout_skipped"]["sha256_input"],1);
  EXPECT_EQ(suppressed["scan"]["matching"]["fanout_skipped"]["sha256_file"],1);
  EXPECT_EQ(suppressed["candidates"][0]["action"],"ask");
  for(const auto& m:suppressed["candidates"][0]["matches"])for(const auto& e:m["evidence"]) {
    EXPECT_NE(e["method"],"sha256_input");EXPECT_NE(e["method"],"sha256_file");
  }
  // Dry source traversal establishes the cancellation polls before any index query.
  std::size_t source_polls=0;r.library.reset();
  r.cancelled=[&]{++source_polls;return false;};take(imp::scan(r));
  std::size_t polls=0;r.library=library;
  r.cancelled=[&]{return ++polls>source_polls+8;};
  const auto cancelled=imp::scan(r);ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code,am::Errc::cancelled);
  EXPECT_EQ(cancelled.error().message_id,"am.import.cancelled");
}
TEST(ImportScan, PublishedPlanBytesEqualLegacySerializer) {
  RecordProperty("req", "K-33|SC-15");
  const auto work=fresh(),source=work/"source";write(source/"part.bin","payload");
  auto r=request({source});
  r.hooks.clock=[] {return std::chrono::system_clock::time_point(std::chrono::seconds(1797120000));};
  const auto plan=take(imp::scan(r));
  const auto output=work/"plan.json";
  take(app::scan_import(r,output));
  EXPECT_EQ(bytes(output),imp::serialize_plan(plan));
  std::ostringstream streamed;take(imp::write_plan(plan,streamed));
  EXPECT_EQ(streamed.str(),imp::serialize_plan(plan));
  class FailedOutput final : public std::streambuf {
   public:
    bool exhausted=false;
   protected:
    int_type overflow(int_type) override {
      if(exhausted)throw std::bad_alloc();
      throw am::Error::make(am::Errc::insufficient_space,"Injected full destination").id("am.zip.write.insufficient_space");
    }
  } buffer;
  for(const bool exhausted:{false,true}) {
    buffer.exhausted=exhausted;std::ostream failed(&buffer);failed.exceptions(std::ios::badbit|std::ios::failbit);
    const auto failure=imp::write_plan(plan,failed);ASSERT_FALSE(failure);
    EXPECT_EQ(failure.error().code,exhausted?am::Errc::resource_exhausted:am::Errc::insufficient_space);
  }
}

TEST(ImportScan, StageTwoConcurrentPublicationDoesNotReplaceDestination) {
  RecordProperty("req", "SC-1|NFR-14.4.3");
  const auto work = fresh(), source = work / "source", output = work / "plan.json";
  write(source / "item.bin", "payload");
  auto r = request({source});
  bool published = false;
  r.hooks.before_io = [&](const fs::path&, imp::ScanIo) -> am::Result<void> {
    if (!published) {
      write(output, "other publisher");
      published = true;
    }
    return {};
  };
  const auto result = app::scan_import(std::move(r), output);
  ASSERT_TRUE(published);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.import.output_unavailable");
  EXPECT_EQ(bytes(output), "other publisher");
  for (const auto& entry : fs::directory_iterator(work))
    EXPECT_TRUE(entry.path() == source || entry.path() == output);
}

TEST(ImportScan, ReadyAssetRelationsUseRawManifestIdentityForAllFourCases) {
  RecordProperty("req", "K-33|SC-15");
  const auto work=fresh(),source=work/"source",first=work/"first",library=work/"library";
  fs::create_directories(source);take(am::library::Library::init(first));take(am::library::Library::init(library));
  const auto id=am::Uuid::v4().to_string();
  const auto relative=fs::path("assets")/id.substr(34)/(id+".zip");
  {
    auto a=take(am::catalog::Catalog::open(first,capabilities())),b=take(am::catalog::Catalog::open(library,capabilities()));
    am::repository::CreateRequest create;create.asset_id=id;
    auto aa=take(a.create(create)),bb=take(b.create(create));
    fs::copy_file(first/relative,source/"older.zip");
    auto edit=[&](auto& catalog,const auto& ref,std::uint64_t revision,const char* title) {
      am::repository::ChangeRequest request;request.ref=ref;request.expected_rev=revision;
      am::repository::SetMetadata op;op.field="title";op.value=am::repository::Json(title);
      request.ops.push_back(op);take(catalog.change(request));
    };
    edit(b,bb.change.ref,1,"Target");edit(a,aa.change.ref,1,"Source");
    fs::copy_file(first/relative,source/"different.zip");
    fs::copy_file(library/relative,source/"same.zip");
    edit(a,aa.change.ref,2,"Newer");fs::copy_file(first/relative,source/"newer.zip");
  }
  const auto before=library_snapshot(library);
  auto r=request({source});r.library=library;const auto p=run(r);
  std::set<std::string> relations;
  for(const auto& c:p["candidates"])for(const auto& m:c["matches"])for(const auto& e:m["evidence"])
    if(e["method"]=="same_asset_id") {
      EXPECT_EQ(e["relation"],e["kind"]);relations.insert(e["relation"].get<std::string>());
    }
  EXPECT_EQ(relations,(std::set<std::string>{"older","newer","same_revision_same_content","same_revision_different_content"}));
  EXPECT_EQ(library_snapshot(library),before);
  auto legacy=p;legacy["version"]=5;legacy["scan"].erase("matching");
  for(auto& c:legacy["candidates"]) {
    c["matches"]=J::array({{{"kind","same_asset_id"},{"asset_id",id},{"relation","same_revision"}}});
  }
  EXPECT_TRUE(imp::parse_plan(legacy.dump()));
}

// A3-007: final logging must use the post-inventory scan state.
TEST(ImportScan, AuditLogUsesArchiveCompleteness) {
  RecordProperty("req","NFR-14.4.9|SC-13");
  const auto root=fresh();
  zip_test::Entry inner;
  inner.name="child.zip"; inner.method=8;
  const auto child=zip_test::build({zip_test::Entry{}}).bytes;
  inner.data.assign(reinterpret_cast<const char*>(child.data()),child.size());
  const auto zip=zip_test::build({inner}).bytes;
  write(root/"input.zip",{reinterpret_cast<const char*>(zip.data()),zip.size()});
  auto sink=std::make_shared<log_tests::MemorySink>();
  am::log::set_sink(sink);
  struct Reset { ~Reset() { am::log::set_sink(nullptr); } } reset;
  const auto plan=run(request({root}));
  ASSERT_EQ(plan["scan"]["completeness"],"incomplete");
  unsigned count=0;
  for(const auto& line:sink->rows) {
    const auto record=J::parse(line);
    if(record["event"]=="import.scan.finished") {
      ++count;
      EXPECT_EQ(record["fields"]["completeness"],plan["scan"]["completeness"]);
    }
  }
  EXPECT_EQ(count,1u);
}

// A3-008: the optional UTF-8 marker belongs only at the beginning of the stream.
TEST(ImportScan, AuditShortcutBom) {
  RecordProperty("req","SC-1|K-5");
  const auto root=fresh();
  write(root/"a.url","[InternetShortcut]\nURL=https://example.invalid/plain\n");
  write(root/"b.url","\xef\xbb\xbf[InternetShortcut]\r\nURL=https://example.invalid/bom\r\n");
  const auto plan=run(request({root}));
  const auto& links=plan["candidates"][0]["suggested_links"];
  ASSERT_EQ(links.size(),2u);
  EXPECT_EQ(links[1]["url"],"https://example.invalid/bom");
}

// B3-002: the second cancellation poll while reading the shortcut must be observed.
TEST(ImportScan, AuditShortcutChecksCancellationWithinTheFile) {
  RecordProperty("req","SC-1|NFR-14.4.3");
  const auto root=fresh();
  write(root/"a.url",std::string(100000,'\n'));
  auto r=request({root});
  bool reading=false;
  r.hooks.before_io=[&](const auto&,imp::ScanIo op)->am::Result<void>{
    if(op==imp::ScanIo::shortcut) reading=true;
    return {};
  };
  r.on_progress=[&](const auto&){reading=false;};
  int polls=0;
  r.cancelled=[&]{return reading && ++polls>=3;};
  auto result=imp::scan(r);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code,am::Errc::cancelled);
}

// B3-005: swap a checked ancestor during the stat/open interval.
TEST(ImportScan, AuditOpenNeverReadsThroughReplacedParent) {
  RecordProperty("req","ADR-0012|SC-1");
  const auto work=fresh(),root=work/"input", outside=work/"other";
  write(root/"sub"/"part","safe");
  write(outside/"part","else");
  auto r=request({root});
  r.hash_inputs=true;
  bool swapped=false;
  r.hooks.on_open=[&](const auto& path,bool) {
    if(!swapped && path.filename()=="part") {
      fs::rename(root/"sub",work/"original");
      const auto ec=directory_link(outside,root/"sub");
      ASSERT_FALSE(ec)<<ec.message();
      swapped=true;
    }
  };
  const auto p=run(r);
  EXPECT_TRUE(swapped);
  const auto& n=node(p,"part");
  EXPECT_NE(n.value("sha256",""),hash("else"));
  EXPECT_EQ(n["status"],"unavailable");
}

// B3-005 / A3-010: swap the parent after freshness checks, before repository I/O.
TEST(ImportScan, AuditPackagingRejectsAReplacedAncestor) {
  RecordProperty("req","ADR-0012|SC-1|K-5");
  const auto work=fresh(),root=work/"source",library=work/"library",outside=work/"other";
  write(root/"sub"/"part.stl","same bytes");
  write(outside/"part.stl","same bytes");
  fs::last_write_time(outside/"part.stl",fs::last_write_time(root/"sub"/"part.stl"));
  auto r=request({root});
  r.hash_inputs=true;
  const auto plan=take(imp::scan(r));
  write(work/"plan.json",imp::serialize_plan(plan));
  take(am::library::Library::init(library));
  auto catalog=take(am::catalog::Catalog::open(library,capabilities()));
  const auto queued=take(imp::enqueue_run(catalog,work/"plan.json"));
  imp::RunHooks hooks;
  bool replaced=false;
  hooks.before_attempt=[&](auto&){
    fs::rename(root/"sub",work/"original");
    const auto ec=directory_link(outside,root/"sub");
    ASSERT_FALSE(ec)<<ec.message();
    replaced=true;
  };
  am::jobs::HandlerRegistry handlers;
  take(imp::register_import_jobs(handlers,catalog,"audit",std::move(hooks)));
  am::jobs::ExecutorOptions options;
  options.auto_retries=0;
  am::jobs::ResourceManager resources(options.limits);
  am::jobs::Executor executor(catalog.job_store(),resources,handlers,options);
  take(executor.run_until_idle());
  ASSERT_TRUE(replaced);
  const auto summary=take(imp::run_summary(catalog,queued));
  EXPECT_EQ(summary["candidates"][0]["status"],"failed")<<summary.dump();
  EXPECT_EQ(take(catalog.indexer().count()),0);
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES)/"pos-minimal"/"asset.zip",outside/"ready.zip");
  EXPECT_FALSE(catalog.import_ready({root/"sub"/"ready.zip",{},{}},nullptr));
  EXPECT_EQ(take(catalog.indexer().count()),0);
}

// A3-012: the probe fits; a second pass over the manifest exceeds the job budget.
TEST(ImportScan, AuditReadyVerificationUsesRemainingBudget) {
  RecordProperty("req","SC-14|NFR-14.4.3");
  const auto file=fresh()/"ready.zip";
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES)/"pos-minimal"/"asset.zip",file);
  auto r=request({file});
  const auto zipfile=take(am::asset_zip::ZipArchive::open(take(am::asset_zip::file_source(file))));
  r.profile.settings["limits"]["max_unpacked_bytes"]=zipfile.entries()[0].uncompressed_size;
  const auto p=run(r);
  EXPECT_EQ(p["scan"]["completeness"],"incomplete");
  EXPECT_EQ(p["scan"]["limits_hit"],J::array({"max_unpacked_bytes"}));
  const auto& c=p["candidates"][0];
  EXPECT_EQ(c["kind"],"ready_asset");
  EXPECT_EQ(c["action"],"ask");
  EXPECT_FALSE(reason(c,"ready_asset_invalid"));
}


// A3-012: trigger the stop or clock change during the second pass.
TEST(ImportScan, AuditReadyVerificationChecksStopAndTime) {
  RecordProperty("req","SC-14|NFR-14.4.3");
  const auto file=fresh()/"ready.zip";
  fs::copy_file(fs::path(AM_GOLDEN_FIXTURES)/"pos-minimal"/"asset.zip",file);
  for (bool cancel:{false,true}) {
    auto r=request({file});
    std::stop_source stop;
    r.stop=stop.get_token();
    auto now=std::chrono::steady_clock::now();
    r.hooks.archive_clock=[&]{ return now; };
    bool entered=false;
    r.hooks.on_archive_read=[&](const auto&,auto){
      entered=true;
      if (cancel) stop.request_stop();
      else now+=std::chrono::hours(24);
    };
    auto result=imp::scan(r);
    ASSERT_TRUE(entered);
    if (cancel) {
      ASSERT_FALSE(result);
      EXPECT_EQ(result.error().code,am::Errc::cancelled);
    } else {
      ASSERT_TRUE(result);
      EXPECT_EQ(result->value["scan"]["limits_hit"],J::array({"max_seconds_per_container"}));
      EXPECT_EQ(result->value["candidates"][0]["action"],"ask");
      EXPECT_FALSE(reason(result->value["candidates"][0],"ready_asset_invalid"));
    }
  }
}

// A3-013 / B3-003: keep only the first DFS nodes, including across directories.
static void audit_width(unsigned count) {
  const auto root=fresh();
  for(unsigned i=count;i>0;--i) write(root/std::to_string(100000+i),"x");
  write(root/"000"/"child","data");
  auto r=request({root});
  r.profile.settings["limits"]["max_entries"]=4;
  std::size_t peak=0;
  r.hooks.on_pending=[&](auto n){peak=std::max(n,peak);};
  const auto p=run(r);
  EXPECT_GT(peak,0u);
  EXPECT_LE(peak,3u);
  EXPECT_EQ(p["scan"]["completeness"],"incomplete");
  EXPECT_EQ(p["scan"]["limits_hit"],J::array({"max_entries"}));
  ASSERT_EQ(p["nodes"].size(),4u);
  EXPECT_EQ(p["nodes"][2]["path"],"000/child");
  EXPECT_EQ(p["nodes"][3]["path"],"100001");
}
TEST(ImportScan, AuditWidthRespectsRemainingEntries) {
  RecordProperty("req","SC-1|NFR-14.4.3");
  audit_width(8);
}
TEST(ImportAuditPeriodic, WideDirectory) {
  RecordProperty("req","SC-1|NFR-14.4.3");
  audit_width(10000);
}
