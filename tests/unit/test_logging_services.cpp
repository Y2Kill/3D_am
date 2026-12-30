#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <future>
#include <iostream>
#include <regex>
#include <set>

#include "am/application/job_service.hpp"
#include "am/services/metadata/service.hpp"
#include "am/application/logging.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/reader.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/storage/fs/publish.hpp"
#include "log_test_sink.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
namespace {
namespace fs = std::filesystem;
namespace app = am::application;
namespace l = am::log;
using app::Json;
template <class T>
T take(am::Result<T> value) {
  if (!value) throw std::runtime_error(am::to_log_string(value.error()));
  return std::move(*value);
}
std::string bytes(const fs::path& path) {
  std::ifstream input(am::paths::native(path), std::ios::binary);
  return {std::istreambuf_iterator<char>(input), {}};
}
void write(const fs::path& path, std::string_view data) {
  fs::create_directories(path.parent_path());
  std::ofstream out(am::paths::native(path), std::ios::binary);
  out << data;
  if (!out) throw std::runtime_error("Fixture write failed");
}
fs::path fresh() {
  const auto path = fs::path(test_scratch::directory(AM_LOG_TEST_ROOT)) / am::Uuid::v4().to_string();
  fs::create_directories(path);
  return path;
}
std::vector<fs::path> files(const fs::path& root) {
  std::vector<fs::path> result;
  for (const auto& file : fs::directory_iterator(root))
    if (file.path().extension() == ".jsonl") result.push_back(file.path());
  std::sort(result.begin(), result.end());
  return result;
}
std::vector<Json> rows(const fs::path& root) {
  std::vector<Json> result;
  for (const auto& path : files(root)) {
    std::ifstream input(am::paths::native(path), std::ios::binary);
    std::string line;
    while (std::getline(input, line)) result.push_back(Json::parse(line));
  }
  return result;
}
unsigned long pid() {
#ifdef _WIN32
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long>(getpid());
#endif
}
#ifdef _WIN32
struct OfflineFile {
  fs::path path;
  DWORD original;
  explicit OfflineFile(const fs::path& value)
      : path(am::paths::native(value)), original(GetFileAttributesW(path.c_str())) {
    if (original == INVALID_FILE_ATTRIBUTES || !SetFileAttributesW(path.c_str(), original | FILE_ATTRIBUTE_OFFLINE))
      throw std::runtime_error("Cannot set the offline attribute on the fixture");
  }
  ~OfflineFile() { SetFileAttributesW(path.c_str(), original); }
  OfflineFile(const OfflineFile&) = delete;
};
#endif
am::library::OpenOptions capabilities() {
  am::library::OpenOptions options;
  options.capabilities.emplace();
  options.capabilities->mode = am::repository::StorageMode::full;
  return options;
}
std::map<std::string, std::string> unzip(const fs::path& path) {
  auto archive = take(am::asset_zip::ZipArchive::open(take(am::asset_zip::file_source(path))));
  am::asset_zip::ReadBudget budget(UINT64_MAX);
  std::map<std::string, std::string> result;
  for (const auto& entry : archive.entries()) {
    auto stream = take(archive.open_entry(entry.index, budget));
    std::array<std::byte, 4096> block{};
    std::string content;
    for (;;) {
      auto n = take(stream.read(block));
      if (!n) break;
      content.append(reinterpret_cast<const char*>(block.data()), n);
    }
    result[entry.utf8_name] = std::move(content);
  }
  return result;
}
class FileLog : public testing::Test {
  void TearDown() override { l::set_sink(nullptr); }
};
class LogContext : public FileLog {};
class DiagExport : public FileLog {
 protected:
  void SetUp() override { clearDirectory(); }
  void TearDown() override {
    clearDirectory();
    l::set_sink(nullptr);
  }
  static void clearDirectory() {
#ifdef _WIN32
    _putenv_s("AM_LOG_DIR", "");
#else
    unsetenv("AM_LOG_DIR");
#endif
  }
};
}  // namespace
TEST_F(FileLog, ProcessNameUtf8DirectoryRotationAndRetentionCount) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh() / fs::path(u8"日志");
  app::LoggingOptions options;
  options.directory = root;
  options.max_file_bytes = 700;
  options.max_files_per_process = 3;
  auto sink = take(app::open_file_log(options));
  for (unsigned i = 0; i < 40; ++i)
    AM_LOG(info, "test", "rotation.test", "Rotation", {{"value", static_cast<std::uint64_t>(i)}});
  l::set_sink(nullptr);
  sink.reset();
  const auto logs = files(root);
  EXPECT_LE(logs.size(), 3u);
  EXPECT_GT(logs.size(), 1u);
  const std::regex pattern(R"(^am-[0-9]{8}T[0-9]{6}Z-[0-9]+(\.[0-9]+)?\.jsonl$)");
  for (const auto& path : logs) {
    EXPECT_TRUE(std::regex_match(path.filename().string(), pattern));
    EXPECT_NE(path.filename().string().find("-" + std::to_string(pid())), std::string::npos);
  }
  EXPECT_FALSE(rows(root).empty());
}
TEST_F(FileLog, TotalQuotaKeepsForeignNamesAndCurrentProcessAndDeletesOldest) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh();
  const auto oldest = root / "am-20000101T000000Z-999999991.jsonl",
             newer = root / "am-20010101T000000Z-999999992.jsonl",
             own = root / ("am-19990101T000000Z-" + std::to_string(pid()) + ".2.jsonl");
  for (const auto& path : {oldest, newer, own}) write(path, std::string(64, 'x'));
  write(root / "notes.txt", "owner notes");
  write(root / "am-foo.jsonl", "foreign");
  fs::last_write_time(oldest, fs::file_time_type::clock::now() - std::chrono::hours(3));
  fs::last_write_time(newer, fs::file_time_type::clock::now() - std::chrono::hours(2));
  fs::last_write_time(own, fs::file_time_type::clock::now() - std::chrono::hours(4));
  app::LoggingOptions options;
  options.directory = root;
  options.max_total_bytes = 128;
  auto sink = take(app::open_file_log(options));
  l::set_sink(nullptr);
  sink.reset();
  EXPECT_FALSE(fs::exists(oldest));
  EXPECT_TRUE(fs::exists(newer));
  EXPECT_TRUE(fs::exists(own));
  EXPECT_EQ(bytes(root / "notes.txt"), "owner notes");
  EXPECT_EQ(bytes(root / "am-foo.jsonl"), "foreign");
}
TEST_F(FileLog, SmallLogsRespectCountAndBoundedCleanup) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh();
  std::vector<fs::path> old;
  for (int i = 0; i < 6; ++i) {
    old.push_back(root / ("am-20000101T000000Z-99999999." + std::to_string(i) + ".jsonl"));
    write(old.back(), "x");
    fs::last_write_time(old.back(), fs::file_time_type::clock::now() - std::chrono::hours(10 - i));
  }
  const auto foreign = root / "am-20000101T000000Z-99999999..jsonl";
  write(foreign, "notes");
  const auto link = root / "am-19990101T000000Z-99999999.jsonl";
  std::error_code ec;
  fs::create_symlink(foreign, link, ec);
  const bool linked = !ec;
#ifndef _WIN32
  ASSERT_TRUE(linked);
  const auto marker = root / "am-19990101T000000Z-99999998.jsonl.lock";
  write(marker, "am-log-family-v1\n");
#endif
  app::LoggingOptions options;
  options.directory = root;
  options.max_total_files = 4;
  options.max_cleanup_files = 2;
  auto start = [&] {
    auto sink = take(app::open_file_log(options));
    l::set_sink(nullptr);
  };
  start();
  EXPECT_FALSE(fs::exists(old.front()));
  EXPECT_TRUE(fs::exists(old[2]));
#ifndef _WIN32
  EXPECT_FALSE(fs::exists(marker));
#endif
  options.max_cleanup_files = 12;
  start();
  EXPECT_FALSE(fs::exists(old[3]));
  EXPECT_TRUE(fs::exists(old[4]));
  EXPECT_EQ(bytes(foreign), "notes");
  if (linked) EXPECT_TRUE(fs::is_symlink(link));
}

TEST_F(FileLog, QuotaContinuesAfterAnInjectedRemovalFailure) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh();
  const auto held = root / "am-20000101T000000Z-999999991.jsonl";
  const auto next = root / "am-20010101T000000Z-999999992.jsonl";
  write(held, std::string(64, 'h'));
  write(next, std::string(64, 'n'));
  fs::last_write_time(held, fs::file_time_type::clock::now() - std::chrono::hours(3));
  fs::last_write_time(next, fs::file_time_type::clock::now() - std::chrono::hours(2));
  std::vector<fs::path> attempted;
  app::LoggingOptions options;
  options.directory = root;
  options.max_total_bytes = 64;
  options.before_remove = [&](const auto& file) -> am::Result<void> {
    attempted.push_back(file.filename());
    if (file.filename() == held.filename()) return am::Error::make(am::Errc::io_error, "Injected deletion failure");
    return {};
  };
  auto sink = take(app::open_file_log(options));
  EXPECT_EQ(attempted, (std::vector<fs::path>{held.filename(), next.filename()}));
  EXPECT_TRUE(fs::exists(held));
  EXPECT_FALSE(fs::exists(next));
  EXPECT_EQ(bytes(held), std::string(64, 'h'));
}
TEST_F(FileLog, QuotaToleratesARealWindowsFileHeldWithoutShareDelete) {
  RecordProperty("req", "NFR-14.4.9");
#ifdef _WIN32
  const auto root = fresh();
  const auto held = root / "am-20000101T000000Z-999999991.jsonl";
  const auto next = root / "am-20010101T000000Z-999999992.jsonl";
  write(held, std::string(64, 'h'));
  write(next, std::string(64, 'n'));
  fs::last_write_time(held, fs::file_time_type::clock::now() - std::chrono::hours(3));
  fs::last_write_time(next, fs::file_time_type::clock::now() - std::chrono::hours(2));
  const auto handle = CreateFileW(am::paths::native(held).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, 0, nullptr);
  ASSERT_NE(handle, INVALID_HANDLE_VALUE);
  const std::shared_ptr<void> close(handle, [](void* value) { CloseHandle(value); });
  app::LoggingOptions options;
  options.directory = root;
  options.max_total_bytes = 64;
  auto sink = take(app::open_file_log(options));
  EXPECT_TRUE(fs::exists(held));
  EXPECT_FALSE(fs::exists(next));
  EXPECT_EQ(bytes(held), std::string(64, 'h'));
#else
  GTEST_SKIP() << "FILE_SHARE_DELETE denial is a Win32 sharing contract";
#endif
}
TEST_F(FileLog, WriteFailureCountsDroppedAndRecoveryReportsItWithoutThrowing) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh();
  std::atomic<bool> fail = true;
  app::LoggingOptions options;
  options.directory = root;
  options.before_write = [&]() -> am::Result<void> {
    if (fail) return am::Error::make(am::Errc::io_error, "Injected write failure");
    return {};
  };
  auto sink = take(app::open_file_log(options));
  for (unsigned i = 0; i < 3; ++i) AM_LOG(error, "test", "failure.test", "Lost record");
  fail = false;
  AM_LOG(error, "test", "recovered.test", "Recovered record");
  auto current = rows(root);
  ASSERT_EQ(current.size(), 2u);
  EXPECT_EQ(current[0]["event"], "log.dropped");
  EXPECT_EQ(current[0]["fields"]["count"], 3);
  EXPECT_EQ(current[1]["event"], "recovered.test");
  l::set_sink(nullptr);
  sink.reset();
}
// A6-014. Periodic flush errors outlive the next successful emit.
TEST_F(FileLog, PeriodicFlushFailuresSurviveUntilReportedAndFlushed) {
  RecordProperty("req","NFR-14.4.9");
  app::LoggingOptions options;
  options.directory = fresh();
  options.flush_interval = std::chrono::milliseconds(15);
  std::promise<void> rejected_notice;
  auto ready = rejected_notice.get_future();
  unsigned calls = 0;
  bool first_notice = true;
  options.before_flush = [&]() -> am::Result<void> {
    ++calls;
    if (calls <= 2) return am::Error::make(am::Errc::io_error, "Injected flush error");
    return {};
  };
  options.before_write = [&]() -> am::Result<void> {
    if (calls > 2 && first_notice) {
      first_notice = false;
      rejected_notice.set_value();
      return am::Error::make(am::Errc::io_error, "Injected failure writing the recovery notice");
    }
    return {};
  };
  auto sink = take(app::open_file_log(options));
  AM_LOG(info, "test", "buffered", "Waiting for periodic flush");
  const auto state = ready.wait_for(std::chrono::seconds(3));
  // Always stop the timer before releasing the callback's captured state.
  AM_LOG(info, "test", "after.flush", "Recovered");
  l::set_sink(nullptr);
  sink.reset();
  ASSERT_EQ(state, std::future_status::ready);
  auto logs = rows(options.directory);
  auto notices = std::count_if(logs.begin(), logs.end(), [](const auto& r){return r["event"] == "log.flush_failed";});
  EXPECT_GE(notices, 1);
  unsigned count = 0;
  for (const auto& r : logs) {
    if (r["event"] == "log.flush_failed") count += r["fields"]["count"].get<unsigned>();
    EXPECT_NE(r["event"], "log.dropped");
  }
  EXPECT_EQ(count, 2u);
}
// A6-015. Cleanup distinguishes stale, live, and unsuccessfully created temporaries.
TEST_F(DiagExport, CleansOnlyOwnedInactiveDiagnosticTemporaries) {
  RecordProperty("req","K-130|NFR-14.4.9");
  const auto root = fresh();
  auto stale = root / (".am-diag-" + am::Uuid::v4().to_string() + ".tmp");
  auto old = fs::file_time_type::clock::now() - std::chrono::hours(72);
  write(stale,"partial zip");
  fs::last_write_time(stale,old);
  app::DiagnosticOptions options;
  options.output = root / "report.zip";
  options.dry_run = true;
  take(app::export_diagnostics(options));
  EXPECT_TRUE(fs::exists(stale));
  options.dry_run = false;
  bool protected_live = false;
  options.before_publish = [&](const fs::path& tmp) {
    fs::last_write_time(tmp,old);
    take(am::storage::fs::cleanup_export_orphans(root));
    protected_live = fs::exists(tmp);
  };
  take(app::export_diagnostics(options));
  EXPECT_TRUE(protected_live);
  EXPECT_FALSE(fs::exists(stale));
  options.output = root / "collision.zip";
  fs::path occupied;
  options.create_sink = [&](const fs::path& tmp) {
    occupied = tmp;
    write(tmp,"owner bytes");
    return am::asset_zip::file_sink(tmp);
  };
  EXPECT_FALSE(app::export_diagnostics(options));
  EXPECT_EQ(bytes(occupied),"owner bytes");
}
TEST_F(FileLog, UnavailableDirectoryReturnsWarningAndErrorFlushIsImmediate) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh();
  write(root / "blocked", "file");
  app::LoggingOptions options;
  options.directory = root / "blocked";
  auto unavailable = app::open_file_log(options);
  ASSERT_FALSE(unavailable);
  EXPECT_EQ(unavailable.error().message_id, "am.log.open_failed");
  options.directory = root / "logs";
  auto sink = take(app::open_file_log(options));
  AM_LOG(error, "test", "flush.test", "Visible before closing");
  const auto visible = rows(options.directory);
  ASSERT_EQ(visible.size(), 1u);
  EXPECT_EQ(visible.front()["event"], "flush.test");
  l::set_sink(nullptr);
  sink.reset();
}
TEST_F(FileLog, ActualRotationFailureIsCountedAndLoggingRecovers) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh();
  app::LoggingOptions options;
  options.directory = root;
  options.max_file_bytes = 512;
  options.max_files_per_process = 2;
  auto sink = take(app::open_file_log(options));
  AM_LOG(error, "test", "before.failure", "Before failure", {{"padding", std::string(300, 'x')}});
  auto present = files(root);
  ASSERT_EQ(present.size(), 1u);
  const auto obstacle = root / (present[0].stem().string() + ".1.jsonl");
  write(obstacle / "owned-marker.txt", "rotation obstacle");
  EXPECT_NO_THROW(AM_LOG(error, "test", "disk.failure", "Rotation fails"));
  EXPECT_TRUE(fs::exists(obstacle / "owned-marker.txt"));
  fs::remove(obstacle / "owned-marker.txt");
  fs::remove(obstacle);
  AM_LOG(error, "test", "disk.recovered", "Rotation recovered");
  const auto current = rows(root);
  bool notice = false, recovered = false;
  for (const auto& record : current) {
    if (record["event"] == "log.dropped") {
      notice = true;
      EXPECT_EQ(record["fields"]["count"], 1);
    }
    if (record["event"] == "disk.recovered") recovered = true;
  }
  EXPECT_TRUE(notice);
  EXPECT_TRUE(recovered);
  l::set_sink(nullptr);
  sink.reset();
}
TEST_F(FileLog, MeasuresInfoFileCostWithoutThreshold) {
  RecordProperty("req", "NFR-14.4.9");
  app::LoggingOptions options;
  options.directory = fresh();
  auto sink = take(app::open_file_log(options));
  constexpr unsigned count = 2000;
  const auto start = std::chrono::steady_clock::now();
  for (unsigned i = 0; i < count; ++i)
    AM_LOG(info, "test", "cost.test", "Info record", {{"sequence", static_cast<std::uint64_t>(i)}});
  const auto end = std::chrono::steady_clock::now();
  std::cout << "LOG_COST file_info_ns=" << std::chrono::duration<double, std::nano>(end - start).count() / count
            << '\n';
  l::set_sink(nullptr);
  sink.reset();
  EXPECT_EQ(rows(options.directory).size(), count);
}
TEST_F(LogContext, JobAndWorkerProgressHaveJobAndLibraryIdentity) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh() / "library";
  take(am::library::Library::init(root));
  auto memory = std::make_shared<log_tests::MemorySink>();
  l::set_sink(memory);
  auto service = take(app::JobService::open(root, {}, capabilities()));
  am::contracts::JobSpec spec;
  spec.type = "dev.probe";
  spec.params_json = "{\"steps\":2}";
  const auto job = take(service.enqueue(spec));
  take(service.run());
  const auto library = service.catalog().library().config().library_id;
  std::set<std::string> found;
  bool worker = false;
  for (std::size_t n = 0; n < memory->rows.size(); ++n) {
    const auto record = Json::parse(memory->rows[n]);
    const auto event = record["event"].get<std::string>();
    if (event.starts_with("job.")) {
      found.insert(event);
      EXPECT_EQ(record["ctx"]["job_id"], job.job_id);
      EXPECT_EQ(record["ctx"]["library_id"], library);
      if (memory->threads[n] != std::this_thread::get_id()) worker = true;
    }
  }
  EXPECT_TRUE(found.contains("job.started"));
  EXPECT_TRUE(found.contains("job.finished"));
  EXPECT_TRUE(found.contains("job.progress"));
  EXPECT_TRUE(worker);
}
TEST_F(LogContext, CatalogContextAndCommitPhasesRespectDebugFiltering) {
  RecordProperty("req", "NFR-14.4.9");
  const auto root = fresh() / "library";
  take(am::library::Library::init(root));
  auto memory = std::make_shared<log_tests::MemorySink>();
  memory->minimum = l::Level::info;
  l::set_sink(memory);
  auto catalog = take(am::catalog::Catalog::open(root, capabilities()));
  am::repository::CreateRequest request;
  request.metadata = Json{{"title", "Context fixture"}};
  take(catalog.create(request));
  for (const auto& text : memory->rows) EXPECT_NE(Json::parse(text)["event"], "commit.phase");
  memory->minimum = l::Level::debug;
  l::set_sink(memory);
  auto asset = take(catalog.create(request));
  std::set<std::string> phases;
  for (const auto& text : memory->rows) {
    const auto record = Json::parse(text);
    if (record["event"] == "commit.phase") {
      phases.insert(record["fields"]["phase"]);
      EXPECT_EQ(record["ctx"]["asset_id"], asset.change.ref.asset_id);
      EXPECT_EQ(record["ctx"]["library_id"], catalog.library().config().library_id);
    }
  }
  EXPECT_EQ(phases, (std::set<std::string>{"prepared", "verified", "committed", "indexed"}));
}
TEST_F(DiagExport, CommandHistoryAndProcessLogsHideUserNames) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh(), lib = root / "library", target = root / "output";
  fs::create_directories(target);
  app::LoggingOptions logging;
  logging.directory = root / "logs";
  logging.level = l::Level::trace;
  auto sink = take(app::open_file_log(logging));
  am::library::InitOptions init;
  init.name = "ShelfCanary";
  init.empty_library = true;
  take(am::library::Library::init(lib, init));
  std::string id;
  {
    auto catalog = take(am::catalog::Catalog::open(lib, capabilities()));
    am::repository::CreateRequest request;
    request.metadata = Json{{"title", "AssetCanary"}};
    am::repository::AddFiles add;
    add.input = {{"id", am::Uuid::v4().to_string()}, {"imported_at", "2026-12-29T00:00:00Z"},
                 {"mode", "strict"}, {"completeness", "complete"}, {"objects", Json::array()}, {"entries", Json::array()}};
    am::repository::FileInput file;
    file.path = "FileCanary.stl";
    file.source = root / "FileCanary.stl";
    write(file.source, "solid PayloadCanary\nendsolid PayloadCanary\n");
    add.files.push_back(file);
    request.files.push_back(add);
    id = take(catalog.create(request)).change.ref.asset_id;
    am::metadata::Service service(catalog);
    auto edit = [&](std::string group, std::string action, std::string object, am::metadata::Json args) {
      am::metadata::Request r;
      r.group = group;
      r.action = action;
      r.id = object;
      r.args = args;
      EXPECT_FALSE(take(service.execute(r)).at("no_op").get<bool>());
    };
    edit("tag", "add", id, {{"value", "TagCanary"}});
    edit("tag", "dict-set", "TagCanary", {{"display", "DisplayCanary"}});
    edit("category", "add", id, {{"value", {"CategoryCanary"}}});
    edit("source", "add", id, {{"kind", "channel"}, {"name", "SourceCanary"}});
    edit("collection", "add", "", {{"name", "CollectionCanary"}});
    edit("saved-search", "add", "", {{"name", "SearchCanary"}, {"value", {{"v", 1}, {"where", nullptr}}}});
    am::exporting::ExportRequest out;
    out.asset_ids = {id};
    out.target_dir = target;
    take(am::exporting::export_direct(catalog, out));
    out.name = "ExportCanary";
    take(am::exporting::export_direct(catalog, out));
    ASSERT_TRUE(fs::exists(target / "AssetCanary.zip"));
    ASSERT_TRUE(fs::exists(target / "ExportCanary.zip"));
  }
  app::flush_file_log(sink);
  l::set_sink(nullptr);
  app::DiagnosticOptions options;
  options.library = lib;
  options.log_directory = logging.directory;
  options.output = root / "report.zip";
  take(app::export_diagnostics(options));
  const auto archive = unzip(options.output);
  const auto& summary = archive.at("library.json");
  EXPECT_NE(summary.find(id), std::string::npos);
  EXPECT_NE(summary.find(".zip"), std::string::npos);
  ASSERT_GT(archive.size(), 2u);
  for (const auto& [name, content] : archive) {
    EXPECT_EQ(name.find("Canary"), std::string::npos);
    EXPECT_EQ(am::unicode::path_collision_key(content).find("canary"), std::string::npos) << name;
  }
}

TEST_F(DiagExport, UnknownStringsAndMessagesAreHiddenIncludingDottedSuffixes) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  const auto log = "am-20261229T000000Z-123.jsonl";
  write(root / log, R"({"msg":"Private.txt","fields":{"new":"input.Private","state":"running","nested":["Private"]},"error":{"message":"Private"}})");
  app::DiagnosticOptions options;
  options.output = root / "out.zip";
  options.log_directory = root;
  take(app::export_diagnostics(options));
  const auto text = unzip(options.output).at(std::string("logs/") + log);
  EXPECT_EQ(text.find("Private"), std::string::npos);
  const auto fields = Json::parse(text).at("fields");
  EXPECT_TRUE(fields.at("new").get<std::string>().starts_with("<name:"));
  EXPECT_EQ(fields.at("state"), "running");
}

TEST_F(DiagExport, RedactsAllArchiveEntriesCorrelatesTokensAndPreservesExtensionsAndUuids) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  const auto logs = root / "logs";
  const std::string windows = "C:\\Users\\PrivateOwnerCanary\\private.stl",
                    posix = "/home/PrivateOwnerCanary/private.stl", unc = "\\\\PrivateHostCanary\\share\\private.stl",
                    identifier = "e3157b5d-baa6-4a69-a082-124034ff411a";
  Json source{{"ts", "2026-11-23T10:00:00.000Z"},
              {"component", "PRIVATEOWNERCANARY on privatehostcanary"},
              {"ctx", {{"asset_id", identifier}}},
              {"fields",
               {{"first", windows},
                {"second", windows},
                {"posix", posix},
                {"unc", unc},
                {"mesh", "PrivateOwnerCanary model.stl"}}},
              {"kinds", {{"first", "path"}, {"second", "path"}, {"mesh", "name"}}},
              {"error", {{"detail", "sensitive relative location"}}}};
  write(logs / "am-20261123T000000Z-999991.jsonl", source.dump() + "\nnot JSON\n{\"fields\":{\"huge\":1e9999}}\n");
  app::DiagnosticOptions options;
  options.output = root / "first.zip";
  options.log_directory = logs;
  options.users = {"PrivateOwnerCanary"};
  options.hosts = {"PrivateHostCanary"};
  std::vector<fs::path> reads;
  options.on_read = [&](const auto& path) { reads.push_back(path); };
  const auto report = take(app::export_diagnostics(options));
  const auto archive = unzip(options.output);
  ASSERT_EQ(archive.size(), 2u);
  std::string joined;
  for (const auto& [name, content] : archive) {
    joined += name + content;
  }
  for (const auto& secret : {windows, posix, unc, std::string("sensitive relative location")})
    EXPECT_EQ(joined.find(secret), std::string::npos);
  EXPECT_EQ(am::unicode::path_collision_key(joined).find("privateownercanary"), std::string::npos);
  EXPECT_EQ(am::unicode::path_collision_key(joined).find("privatehostcanary"), std::string::npos);
  EXPECT_NE(joined.find(identifier), std::string::npos);
  EXPECT_NE(joined.find("1e9999"), std::string::npos);
  const auto& content = archive.at("logs/am-20261123T000000Z-999991.jsonl");
  const auto first = Json::parse(content.substr(0, content.find('\n')));
  EXPECT_EQ(first["fields"]["first"], first["fields"]["second"]);
  EXPECT_TRUE(first["fields"]["mesh"].get<std::string>().ends_with(".stl"));
  EXPECT_TRUE(first["component"].get<std::string>().find("<user>") != std::string::npos);
  const auto metadata = Json::parse(archive.at("diagnostics.json"));
  EXPECT_EQ(metadata["logs"][0]["records"], 2);
  EXPECT_EQ(metadata["logs"][0]["dropped_lines"], 1);
  EXPECT_EQ(metadata["redaction"].size(), 2u);
  options.output = root / "second.zip";
  take(app::export_diagnostics(options));
  const auto second_bytes = unzip(options.output).at("logs/am-20261123T000000Z-999991.jsonl");
  const auto second = Json::parse(second_bytes.substr(0, second_bytes.find('\n')));
  EXPECT_NE(first["fields"]["first"], second["fields"]["first"]);
  EXPECT_EQ(reads.size(), 2u);
  EXPECT_GT(report.path_replacements, 0u);
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "diagnostics.json", archive.at("diagnostics.json"));
}
TEST_F(DiagExport, OfflineLogIsNotOpenedAndIsReportedInsideTheSuccessfulExport) {
  RecordProperty("req", "NFR-14.4.9|K-130");
#ifdef _WIN32
  const auto root = fresh(), logs = root / "logs";
  const auto name = "am-20261124T000000Z-999999991.jsonl";
  const auto cloud = logs / name;
  write(cloud, "PrivateCloudContentCanary");
  OfflineFile offline(cloud);
  ASSERT_TRUE(take(am::paths::node_info(cloud)).cloud_placeholder);
  app::DiagnosticOptions options;
  options.output = root / "cloud-log.zip";
  options.log_directory = logs;
  unsigned opened = 0;
  options.on_read = [&](const auto& path) {
    if (path.filename() == cloud.filename()) ++opened;
  };
  const auto report = take(app::export_diagnostics(options));
  EXPECT_EQ(opened, 0u);
  ASSERT_EQ(report.unavailable.size(), 1u);
  EXPECT_EQ(report.unavailable[0].reason, "cloud_placeholder");
  const auto archive = unzip(options.output);
  EXPECT_FALSE(archive.contains(std::string("logs/") + name));
  const auto metadata = Json::parse(archive.at("diagnostics.json"));
  EXPECT_TRUE(metadata["logs"].empty());
  EXPECT_EQ(metadata["unavailable"][0],
            (Json{{"source_kind", "log"}, {"name", name}, {"reason", "cloud_placeholder"}}));
  for (const auto& [entry, content] : archive) {
    (void)entry;
    EXPECT_EQ(content.find("PrivateCloudContentCanary"), std::string::npos);
  }
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "offline-log.json", archive.at("diagnostics.json"));
#else
  GTEST_SKIP()
      << "An actual FILE_ATTRIBUTE_OFFLINE fixture requires Windows; raw metadata mapping is tested on every platform";
#endif
}
TEST_F(DiagExport, OfflineDatabaseIsNotOpenedAndLibrarySummaryIsOmitted) {
  RecordProperty("req", "NFR-14.4.9|K-130");
#ifdef _WIN32
  const auto root = fresh(), library = root / "library";
  take(am::library::Library::init(library));
  const auto database = library / ".am/index.sqlite";
  OfflineFile offline(database);
  ASSERT_TRUE(take(am::paths::node_info(database)).cloud_placeholder);
  app::DiagnosticOptions options;
  options.output = root / "cloud-database.zip";
  options.library = library;
  unsigned opened = 0;
  options.on_read = [&](const auto&) { ++opened; };
  const auto report = take(app::export_diagnostics(options));
  EXPECT_EQ(opened, 0u);
  ASSERT_EQ(report.unavailable.size(), 1u);
  const auto archive = unzip(options.output);
  EXPECT_FALSE(archive.contains("library.json"));
  const auto metadata = Json::parse(archive.at("diagnostics.json"));
  EXPECT_FALSE(metadata.contains("library"));
  EXPECT_EQ(metadata["unavailable"][0],
            (Json{{"source_kind", "database"}, {"name", "index.sqlite"}, {"reason", "cloud_placeholder"}}));
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "offline-database.json", archive.at("diagnostics.json"));
#else
  GTEST_SKIP()
      << "An actual FILE_ATTRIBUTE_OFFLINE fixture requires Windows; raw metadata mapping is tested on every platform";
#endif
}
TEST_F(DiagExport, NonLinkReparseTagsRemainReadableThroughTheSharedRawMetadataHook) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh(), logs = root / "logs";
  const auto file = logs / "am-20261124T000000Z-999999991.jsonl";
  write(file, l::serialize({l::Level::info, "test", "test.reparse", "Local reparse fixture", {}, nullptr, {}}));
  for (const std::uint32_t tag : {0x80000013u, 0x80000018u, 0x8000abcdu}) {
    app::DiagnosticOptions options;
    options.output = root / (std::to_string(tag) + ".zip");
    options.log_directory = logs;
    options.node_data = [&](const auto& path) -> am::Result<am::paths::WindowsNodeData> {
      const auto actual = am::paths::node_info(path);
      if (!actual) return actual.error();
      am::paths::WindowsNodeData raw;
      raw.size = actual->size;
      raw.mtime_ns = actual->mtime_ns;
      raw.attributes = actual->kind == am::paths::NodeKind::directory ? 0x10 : 0;
      if (path.filename() == file.filename()) {
        raw.attributes |= 0x400;
        raw.reparse_tag = tag;
      }
      return raw;
    };
    unsigned opened = 0;
    options.on_read = [&](const auto&) { ++opened; };
    const auto report = take(app::export_diagnostics(options));
    EXPECT_EQ(opened, 1u);
    EXPECT_TRUE(report.unavailable.empty());
    EXPECT_TRUE(report.skipped_summary.empty());
    const auto archive = unzip(options.output);
    EXPECT_TRUE(archive.contains("logs/" + file.filename().string()));
    const auto metadata = Json::parse(archive.at("diagnostics.json"));
    EXPECT_EQ(metadata["logs"][0]["records"], 1);
    EXPECT_FALSE(metadata.contains("unavailable"));
  }
}
TEST_F(DiagExport, LogsRemovedAfterListingAreSkippedAndReported) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  // T-054 item 6: rotation or quota may remove a listed log before its metadata
  // or before its read; the export skips it instead of failing.
  const auto root = fresh(), logs = root / "logs";
  const auto before_metadata = logs / "am-20261124T000000Z-999999981.jsonl";
  const auto before_read = logs / "am-20261124T000000Z-999999982.jsonl";
  const auto kept = logs / "am-20261124T000000Z-999999983.jsonl";
  for (const auto& file : {before_metadata, before_read, kept})
    write(file, l::serialize({l::Level::info, "test", "test.rotation", "Rotation fixture", {}, nullptr, {}}));
  app::DiagnosticOptions options;
  options.output = root / "diag.zip";
  options.log_directory = logs;
  options.node_data = [&](const auto& path) -> am::Result<am::paths::WindowsNodeData> {
    if (path.filename() == before_metadata.filename()) fs::remove(am::paths::native(path));
    const auto actual = am::paths::node_info(path);
    if (!actual) return actual.error();
    am::paths::WindowsNodeData raw;
    raw.size = actual->size;
    raw.mtime_ns = actual->mtime_ns;
    raw.attributes = actual->kind == am::paths::NodeKind::directory ? 0x10 : 0;
    return raw;
  };
  options.on_read = [&](const auto& path) {
    if (path.filename() == before_read.filename()) fs::remove(am::paths::native(path));
  };
  const auto report = take(app::export_diagnostics(options));
  ASSERT_EQ(report.unavailable.size(), 2u);
  for (const auto& item : report.unavailable) {
    EXPECT_EQ(item.source_kind, "log");
    EXPECT_EQ(item.reason, "disappeared");
  }
  EXPECT_FALSE(report.skipped_summary.empty());
  const auto archive = unzip(options.output);
  EXPECT_TRUE(archive.contains("logs/" + kept.filename().string()));
  EXPECT_FALSE(archive.contains("logs/" + before_metadata.filename().string()));
  EXPECT_FALSE(archive.contains("logs/" + before_read.filename().string()));
  const auto metadata = Json::parse(archive.at("diagnostics.json"));
  // A7-001: v1 represents cloud placeholders only. Validate the exact ZIP metadata.
  EXPECT_FALSE(metadata.contains("unavailable"));
  EXPECT_EQ(metadata["logs"].size(), 1u);
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "rotation.json", archive.at("diagnostics.json"));

  write(before_read, "rotated");
  const auto cloud = logs / "am-20261124T000000Z-999999984.jsonl";
  write(cloud, "unavailable");
  options.output = root / "mixed.zip";
  const auto original = options.node_data;
  options.node_data = [&](const auto& path) -> am::Result<am::paths::WindowsNodeData> {
    auto data = original(path);
    if (data && path.filename() == cloud.filename()) data->attributes |= 0x1000;
    return data;
  };
  const auto mixed = take(app::export_diagnostics(options));
  ASSERT_EQ(mixed.unavailable.size(), 2u);
  const auto bytes = unzip(options.output).at("diagnostics.json");
  const auto filtered = Json::parse(bytes);
  ASSERT_EQ(filtered.at("unavailable").size(), 1u);
  EXPECT_EQ(filtered.at("unavailable")[0].at("reason"), "cloud_placeholder");
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "mixed.json", bytes);
}
TEST_F(DiagExport, SinceUsesUtcOffsetsAndFractionalPrecisionAndCountsBrokenTimes) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  const auto logs = root / "logs";
  write(logs / "am-20261123T000000Z-999991.jsonl",
        "{\"ts\":\"2026-11-23T01:00:00+01:00\"}\n{\"ts\":\"2026-11-23T00:00:00.5Z\"}\n{\"ts\":\"2026-11-23T00:00:00."
        "501Z\"}\n{\"ts\":\"bad\"}\n");
  app::DiagnosticOptions options;
  options.output = root / "filtered.zip";
  options.log_directory = logs;
  options.since = "2026-11-23T00:00:00.500Z";
  take(app::export_diagnostics(options));
  const auto archive = unzip(options.output);
  const auto metadata = Json::parse(archive.at("diagnostics.json"));
  EXPECT_EQ(metadata["logs"][0]["records"], 2);
  EXPECT_EQ(metadata["logs"][0]["dropped_lines"], 1);
  options.since = "2026-02-30T12:00:00Z";
  options.output = root / "invalid.zip";
  auto failed = app::export_diagnostics(options);
  ASSERT_FALSE(failed);
  EXPECT_EQ(failed.error().code, am::Errc::invalid_argument);
  EXPECT_FALSE(fs::exists(options.output));
}
TEST_F(DiagExport, DryRunDoesNotWriteAndExistingOutputAndUnavailableSourceFail) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  app::DiagnosticOptions options;
  options.output = root / "not-created/out.zip";
  options.dry_run = true;
  const auto report = take(app::export_diagnostics(options));
  EXPECT_FALSE(report.logs_available);
  EXPECT_EQ(report.entries, (std::vector<std::string>{"diagnostics.json"}));
  EXPECT_FALSE(fs::exists(root / "not-created"));
  options.dry_run = false;
  options.output = root / "existing.zip";
  write(options.output, "owner output");
  auto existing = app::export_diagnostics(options);
  ASSERT_FALSE(existing);
  EXPECT_EQ(existing.error().message_id, "am.diag.output_exists");
  EXPECT_EQ(bytes(options.output), "owner output");
  options.dry_run = true;
  auto existing_preview = app::export_diagnostics(options);
  ASSERT_FALSE(existing_preview);
  EXPECT_EQ(existing_preview.error().message_id, "am.diag.output_exists");
  options.dry_run = false;
  options.output = root / "absent.zip";
  options.log_directory = root / "missing";
  EXPECT_FALSE(app::export_diagnostics(options));
  EXPECT_FALSE(fs::exists(options.output));
}
TEST_F(DiagExport, RemoteSourceIsRejectedBeforeAnyInputRead) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  app::DiagnosticOptions options;
  options.output = root / "out.zip";
  options.log_directory = fs::path(u8"\\\\private-host.invalid\\share\\logs");
  unsigned reads = 0;
  options.on_read = [&](const auto&) { ++reads; };
  auto result = app::export_diagnostics(options);
  ASSERT_FALSE(result);
  EXPECT_EQ(reads, 0u);
  EXPECT_FALSE(fs::exists(options.output));
}
TEST_F(DiagExport, NativeWindowsSourcesRetainTheirLogEntries) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  const auto logs = root / "logs";
  write(logs / "am-20261123T000000Z-444.jsonl", "{\"msg\":\"Native source\"}\n");
  app::DiagnosticOptions options;
  options.output = root / "native.zip";
  options.log_directory = am::paths::native(logs);
  auto result = app::export_diagnostics(options);
  ASSERT_TRUE(result);
  const auto archive = unzip(options.output);
  ASSERT_TRUE(archive.contains("logs/am-20261123T000000Z-444.jsonl"));
}
TEST_F(DiagExport, UnicodeWordBoundariesAndCaseFoldingKeepLongerWords) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh();
  const auto logs = root / "logs";
  write(logs / "am-20261123T000000Z-333.jsonl",
        Json{{"component", "cAnArYuSeR — CANARYHOST; xCanaryUser; КирИлЛ—кириллов; CanaryUser-PC Pat.Owner"}}.dump() + "\n");
  app::DiagnosticOptions options;
  options.output = root / "out.zip";
  options.log_directory = logs;
  options.users = {"CanaryUser", "Кирилл", "Pat.Owner"};
  options.hosts = {"CanaryHost", "CanaryUser-PC", "Owner"};
  take(app::export_diagnostics(options));
  const auto content = unzip(options.output).at("logs/am-20261123T000000Z-333.jsonl");
  EXPECT_EQ(Json::parse(content)["component"], "<user> — <host>; xCanaryUser; <user>—кириллов; <host> <user>");
}
TEST_F(DiagExport, LibraryIsReadOnlyIncludesLastThousandLogEntriesAndNeverReadsAssetZips) {
  RecordProperty("req", "NFR-14.4.9|K-130");
  const auto root = fresh(), library = root / "library";
  take(am::library::Library::init(library));
  {
    auto catalog = take(am::catalog::Catalog::open(library, capabilities()));
    am::repository::CreateRequest request;
    request.metadata = Json{{"title", "PrivateOwnerCanary asset"}};
    take(catalog.create(request));
    for (unsigned i = 0; i < 1002; ++i) {
      am::db::LogEntry entry;
      entry.code = "test.entry";
      entry.level = "info";
      entry.message = "PrivateOwnerCanary message";
      entry.detail_json = "{\"path\":\"C:\\\\private\\\\file.stl\"}";
      if (i == 1001)
        entry.detail_json = R"({"n":123456789012345678901234567890,"f":-1.2300e+02,"state":"a  {,} [ ] \" \\u1234 \u0041"})";
      take(catalog.operation_log().append(entry));
    }
  }
  std::map<fs::path, std::string> before;
  for (const auto& file : fs::recursive_directory_iterator(library))
    if (file.is_regular_file() && (file.path().extension() == ".zip" || file.path().extension() == ".sqlite" ||
                                   file.path().filename() == "am-library.toml"))
      before[file.path()] = bytes(file.path());
  app::DiagnosticOptions options;
  options.output = root / "library-diag.zip";
  options.library = library;
  options.users = {"PrivateOwnerCanary"};
  std::vector<fs::path> reads;
  options.on_read = [&](const auto& path) { reads.push_back(path); };
  take(app::export_diagnostics(options));
  const auto archive = unzip(options.output);
  ASSERT_TRUE(archive.contains("library.json"));
  const auto summary = Json::parse(archive.at("library.json"));
  ASSERT_EQ(summary["op_log"].size(), 1000u);
  const auto& formatted = archive.at("library.json");
  EXPECT_TRUE(formatted.starts_with("{\n  \""));
  EXPECT_TRUE(archive.at("diagnostics.json").starts_with("{\n  \""));
  EXPECT_NE(formatted.find("123456789012345678901234567890"), std::string::npos);
  EXPECT_NE(formatted.find("-1.2300e+02"), std::string::npos);
  EXPECT_EQ(summary["op_log"].back()["detail"]["state"], R"(a  {,} [ ] " \u1234 A)");
  EXPECT_EQ(summary["op_log"].back()["detail"]["f"], -123);
  EXPECT_EQ(summary["op_log"].back()["seq"].get<std::int64_t>() - summary["op_log"].front()["seq"].get<std::int64_t>(),
            999);
  EXPECT_FALSE(summary["assets"].empty());
  for (const auto& [path, data] : before) EXPECT_EQ(bytes(path), data);
  for (const auto& path : reads) EXPECT_NE(path.extension(), ".zip");
  EXPECT_EQ(archive.at("library.json").find("PrivateOwnerCanary"), std::string::npos);
}

TEST_F(DiagExport, SaveUsesOnlyThePreviewEvenAfterRotationAppendAndDeletion) {
  RecordProperty("req", "K-130|ADR-0051");
  const auto root = fresh();
  const auto logs = root / "logs";
  const auto first = logs / "am-20261229T000000Z-100.jsonl";
  const auto second = logs / "am-20261229T000000Z-101.jsonl";
  const auto third = logs / "am-20261229T000000Z-102.jsonl";
  for (const auto& file : {first, second, third})
    write(file, R"({"path":"private.stl","ts":"2026-12-30T00:00:00Z"})" "\n");
  app::DiagnosticOptions o;
  o.log_directory = logs;
  unsigned reads = 0;
  o.on_read = [&](const auto&) { ++reads; };
  const auto preview = take(app::prepare_diagnostics(o));
  ASSERT_EQ(reads, 3u);
  ASSERT_EQ(preview->files.size(), 4u);
  EXPECT_EQ(preview->report.path_replacements, 3u);
  fs::rename(first, logs / "am-20261229T000000Z-100.1.jsonl");
  write(first, "{}\n");
  write(second, bytes(second) + "{}\n");
  fs::remove(third);
  o.output = root / "saved.zip";
  take(app::save_diagnostics(*preview, o));
  EXPECT_EQ(unzip(o.output), preview->files);
  EXPECT_EQ(reads, 3u);
  EXPECT_FALSE(app::save_diagnostics(*preview, o));
  o.dry_run = true;
  EXPECT_FALSE(app::export_diagnostics(o));
  EXPECT_EQ(reads, 3u);
}

TEST_F(DiagExport, NoneBypassesEnvironmentAndCancellationCannotPublish) {
  RecordProperty("req", "K-130|ADR-0051");
  const auto root = fresh();
  write(root / "am-20261229T000000Z-123.jsonl", "{}\n{}\n");
#ifdef _WIN32
  _wputenv_s(L"AM_LOG_DIR", root.c_str());
#else
  setenv("AM_LOG_DIR", root.c_str(), 1);
#endif
  app::DiagnosticOptions o;
  o.output = root / "never.zip";
  o.include_logs = false;
  std::stop_source stop;
  o.on_read = [&](const auto&) { stop.request_stop(); };
  const auto preview = take(app::prepare_diagnostics(o, stop.get_token()));
  EXPECT_FALSE(stop.stop_requested());
  EXPECT_EQ(preview->files.size(), 1u);
  const auto& metadata = preview->files.at("diagnostics.json");
  EXPECT_TRUE(Json::parse(metadata).at("logs").empty());
  EXPECT_FALSE(Json::parse(metadata).contains("library"));
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "none.json", metadata);
  o.include_logs = true;
  const auto cancelled = app::prepare_diagnostics(o, stop.get_token());
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  EXPECT_FALSE(fs::exists(o.output));
}

TEST_F(DiagExport, CutoffIsInclusiveEvenWhenClockMovesBackwards) {
  RecordProperty("req", "K-130|ADR-0051");
  const auto root = fresh();
  write(root / "am-20261229T000000Z-123.jsonl",
        "{\"ts\":\"2099-01-01T00:00:00Z\"}\n{}\n{\"ts\":\"2020-01-01T00:00:00Z\"}\n"
        "{\"ts\":\"2026-12-29T00:00:00Z\"}\nbroken\n");
  app::DiagnosticOptions o;
  o.log_directory = root;
  o.since = "2026-12-29T00:00:00Z";
  auto preview = take(app::prepare_diagnostics(o));
  const auto& text = preview->files.at("diagnostics.json");
  write(fs::path(test_scratch::artifact(AM_DIAG_CASE_ROOT)) / "no-library.json", text);
  auto log = Json::parse(text)["logs"][0];
  EXPECT_EQ(log["records"], 2);
  EXPECT_EQ(log["dropped_lines"], 2);
  o.since.reset();
  preview = take(app::prepare_diagnostics(o));
  log = Json::parse(preview->files.at("diagnostics.json"))["logs"][0];
  EXPECT_EQ(log["records"], 4);
  EXPECT_EQ(log["dropped_lines"], 1);
}
