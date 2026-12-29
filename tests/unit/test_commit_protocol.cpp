#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include "am/storage/commit/protocol.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include <array>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <iostream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace am;
using namespace am::commit;
namespace {
using Path = std::filesystem::path;
template<class T> T value(Result<T> r) { if (!r) throw std::runtime_error(r.error().message_id + ": " + r.error().ctx.detail); return std::move(r).value(); }
void value(Result<void> r) { if (!r) throw r.error(); }
std::string id() { return Uuid::v4().to_string(); }
Path fresh() { auto p = Path(test_scratch::directory(AM_COMMIT_TEST_ROOT)) / ("commit-" + id()); std::filesystem::create_directories(p); return p; }
std::string manifest(std::string_view title) { return R"({"format":{"id":"urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128","version":{"major":1,"minor":0}},"title":")" + std::string(title) + "\"}"; }
void add(asset_zip::ZipWriter& writer, std::string_view name, std::string_view data) {
  asset_zip::EntryOptions o; o.method = asset_zip::CompressionMethod::stored; o.uncompressed_size = data.size(); auto e = value(writer.begin_entry(name, o)); value(e.write(std::as_bytes(std::span(data)))); value(e.finish());
}
void produce(asset_zip::ZipWriter& writer, std::string_view title = "new", char byte = 'n') {
  add(writer, "manifest.json", manifest(title));
  asset_zip::EntryOptions o; o.method = asset_zip::CompressionMethod::stored; o.uncompressed_size = 4096;
  auto entry = value(writer.begin_entry("content/body", o)); const std::string half(2048, byte);
  value(entry.write(std::as_bytes(std::span(half)))); value(entry.write(std::as_bytes(std::span(half)))); value(entry.finish());
}
void write_version(const Path& path, std::string_view title = "old", char byte = 'o') {
  std::filesystem::remove(am::paths::native(path)); auto sink = value(asset_zip::file_sink(path)); auto writer = value(asset_zip::ZipWriter::create(sink)); produce(writer, title, byte); value(writer.finish());
}
std::vector<std::byte> bytes(const Path& path) {
  std::ifstream in(am::paths::native(path), std::ios::binary); if (!in) throw std::runtime_error("Read fixture failed");
  std::string text((std::istreambuf_iterator<char>(in)), {}); auto data = std::as_bytes(std::span(text)); return {data.begin(), data.end()};
}
void valid(const Path& path) {
  auto source = value(asset_zip::file_source(path, true)); auto archive = value(asset_zip::ZipArchive::open(source)); asset_zip::ReadBudget budget(1000000);
  for (const auto& e : archive.entries()) value(archive.verify_entry(e.index, budget, true));
}
CommitRequest request(const Path& root, const std::string& asset, asset_zip::ReadBudget& budget) {
  CommitRequest r(budget); r.library_root = root; r.target_path = root / "asset.zip"; r.asset_id = asset; r.op_id = id(); r.estimated_size = 6000; r.hooks.mid_write_after_bytes = 2250;
#ifndef _WIN32
  // Synthetic protocol tests do not certify the filesystem.
  r.capabilities.mode = StorageMode::full;
#endif
  if (std::filesystem::exists(r.target_path)) r.base = value(inspect_zip(r.target_path, budget)); else r.kind = "create";
  r.producer = [](asset_zip::ZipWriter& w) -> Result<void> { produce(w); return {}; }; return r;
}
void clean(const Path& root) {
  auto journal = value(db::StateJournal::open(root)); EXPECT_TRUE(value(journal->list()).empty());
  const auto dir = root / ".am/.am-tmp"; if (std::filesystem::exists(dir)) { EXPECT_TRUE(std::filesystem::is_empty(dir)); }
}
Error injected() { return Error::make(Errc::io_error, "Injected failure", "Test checkpoint").id("test.commit.injected"); }
constexpr std::array points{FaultPoint::after_lock, FaultPoint::after_prepared, FaultPoint::mid_write, FaultPoint::after_finish, FaultPoint::after_verify,
    FaultPoint::after_verified_journal, FaultPoint::before_replace, FaultPoint::after_replace, FaultPoint::after_committed_journal, FaultPoint::after_indexed_journal};
#ifdef _WIN32
class Child {
 public:
  HANDLE process = nullptr;
  Child(std::string_view mode, const Path& root, std::string_view asset, std::string_view op_or_ready, std::string_view point = {}) {
    const auto exe = Path(AM_COMMIT_HELPER).wstring();
    auto wide = [](std::string_view s) { return std::wstring(s.begin(), s.end()); };
    std::wstring command = L"\"" + exe + L"\" " + wide(mode) + L" \"" + root.wstring() + L"\" " + wide(asset) + L" \"" + wide(op_or_ready) + L"\"";
    if (!point.empty()) command += L" " + wide(point);
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE; PROCESS_INFORMATION result{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &result)) throw std::runtime_error("CreateProcessW failed");
    process = result.hProcess; CloseHandle(result.hThread);
  }
  ~Child() { if (process) { if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) { TerminateProcess(process, 92); WaitForSingleObject(process, 30000); } CloseHandle(process); } }
  DWORD wait() { if (WaitForSingleObject(process, 30000) != WAIT_OBJECT_0) throw std::runtime_error("Crash helper timed out"); DWORD code = 0; GetExitCodeProcess(process, &code); return code; }
  void kill() { TerminateProcess(process, 92); (void)wait(); }
};
void ready(const Path& file) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!std::filesystem::exists(file)) { if (std::chrono::steady_clock::now() >= end) throw std::runtime_error("Lock holder did not become ready"); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
}
#endif
class FaultSink final : public asset_zip::RandomAccessSink {
 public:
  std::shared_ptr<asset_zip::RandomAccessSink> inner;
  bool corrupt = false;
  Result<void> write_at(std::uint64_t offset, std::span<const std::byte> data) override {
    if (data.size() >= 2048) {
      if (!corrupt) return Error::make(Errc::insufficient_space, "Injected full volume").id("am.zip.write.insufficient_space");
      std::vector<std::byte> modified(data.begin(), data.end()); modified[0] ^= std::byte{1}; return inner->write_at(offset, modified);
    }
    return inner->write_at(offset, data);
  }
  Result<void> flush() override { return inner->flush(); } Result<void> close() override { return inner->close(); }
  Result<void> discard() override { return inner->discard(); } std::uint64_t size() const noexcept override { return inner->size(); }
};
}
TEST(CommitProtocol, CreateUpdateVerifyEvidenceAndCallbacks) {
  RecordProperty("req", "ADR-0006|ADR-0025");
  const auto root = fresh(); const auto asset = id(); asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget); int calls = 0;
  r.verifier = [&](const auto& archive) -> Result<void> { ++calls; EXPECT_EQ(archive.entries().size(), 2u); return {}; };
  r.on_committed = [&](const auto& row) -> Result<void> { ++calls; EXPECT_EQ(row.state, db::CommitState::committed); return {}; };
  auto created = commit_zip(r); ASSERT_TRUE(created) << created.error().ctx.detail; EXPECT_EQ(calls, 2); EXPECT_EQ(created->op_id, r.op_id); EXPECT_EQ(created->size, std::filesystem::file_size(root / "asset.zip"));
#ifdef _WIN32
  EXPECT_EQ(created->replacement, Replacement::posix_rename);
#else
  EXPECT_EQ(created->replacement, Replacement::rename);
#endif
  auto actual = value(inspect_zip(root / "asset.zip", budget)); EXPECT_EQ(actual.manifest_sha256, created->manifest_sha256); EXPECT_EQ(actual.mtime_ns, created->mtime_ns); valid(root / "asset.zip"); clean(root);
  auto update = request(root, asset, budget); update.producer = [](auto& w) -> Result<void> { produce(w, "two", 't'); return {}; };
  auto updated = commit_zip(update); ASSERT_TRUE(updated) << updated.error().ctx.detail; EXPECT_NE(updated->manifest_sha256, created->manifest_sha256); clean(root);
#ifndef _WIN32
  // B1-001: reject a changed source identity while the old target still exists.
  const auto before_swap = bytes(root / "asset.zip");
  auto swapped = request(root, asset, budget);
  const auto foreign = root / ".am/.am-tmp" / (asset + "." + swapped.op_id + ".zip");
  swapped.hooks.point = [&](FaultPoint p) -> Result<void> {
    if (p == FaultPoint::before_replace) {
      const auto size = std::filesystem::file_size(foreign);
      std::filesystem::rename(foreign, root / "displaced.zip");
      write_version(foreign, "new", 'q');
      EXPECT_EQ(std::filesystem::file_size(foreign), size);
    }
    return {};
  };
  auto failed = commit_zip(swapped); ASSERT_FALSE(failed);
  EXPECT_EQ(failed.error().message_id, "am.commit.replace_failed");
  EXPECT_EQ(bytes(root / "asset.zip"), before_swap);
  valid(root / "asset.zip");
  const auto report = value(recover(root));
  ASSERT_EQ(report.size(), 1u);
  EXPECT_EQ(report.front().outcome, RecoveryOutcome::skipped);
  EXPECT_TRUE(std::filesystem::exists(foreign));
  EXPECT_TRUE(value(value(db::StateJournal::open(root))->list()).empty());
#endif
}

namespace {
CommitRequest unreadable_request(const Path& root, const std::string& asset, asset_zip::ReadBudget& budget) {
  CommitRequest r(budget);r.library_root=root;r.target_path=root/"asset.zip";r.asset_id=asset;r.op_id=id();
  r.estimated_size=6000;r.hooks.mid_write_after_bytes=2250;r.capabilities.mode=StorageMode::full;
  r.kind = "restore_backup"; r.allow_unreadable_restore = true;
  r.copy_source.emplace(); r.copy_source->path = root / "backup.zip";
  r.copy_source->expected = value(inspect_copy_source(r.copy_source->path));
  r.base = value(inspect_copy_source(r.target_path,true));
  return r;
}
void damaged_fixture(const Path& root) {
  write_version(root / "backup.zip");
  std::ofstream file(root / "asset.zip",std::ios::binary); file << std::string(8192,'d');
}
}
#ifdef _WIN32
TEST(CommitProtocol, ScannerHoldingTheTemporaryFileDelaysTheCommitOrItsCleanup) {
  RecordProperty("req", "ADR-0006|ADR-0025");
  for (const bool rollback : {false, true}) {
    SCOPED_TRACE(rollback);
    const auto root = fresh(); const auto asset = id(); asset_zip::ReadBudget budget(1000000);
    write_version(root / "asset.zip"); auto r = request(root, asset, budget);
    const auto temp = root / ".am/.am-tmp" / (asset + "." + r.op_id + ".zip");
    std::jthread scanner;
    r.hooks.point = [&](FaultPoint point) -> Result<void> {
      if (point != FaultPoint::after_finish) return {};
      // An antivirus scan: the handle does not allow deleting or renaming.
      const auto handle = CreateFileW(am::paths::native(temp).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
      EXPECT_NE(handle, INVALID_HANDLE_VALUE);
      scanner = std::jthread([handle] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); CloseHandle(handle); });
      if (rollback) return injected();
      return {};
    };
    auto written = commit_zip(r);
    if (rollback) {
      ASSERT_FALSE(written);
      EXPECT_EQ(written.error().message_id, "test.commit.injected");
    } else {
      ASSERT_TRUE(written) << written.error().ctx.detail;
    }
    valid(root / "asset.zip"); clean(root);
  }
}
#endif
TEST(CommitProtocol, UnreadableWholeFileBaseRequiresExplicitRestoreKind) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  const auto root=fresh();const auto asset=id(); damaged_fixture(root); const auto old=bytes(root/"asset.zip");
  asset_zip::ReadBudget budget(1000000);
  for(const auto kind:{"update","create","import_ready","restore_backup"}) {
    auto r=unreadable_request(root,asset,budget);r.kind=kind;r.allow_unreadable_restore=false;
    auto result=commit_zip(r);ASSERT_FALSE(result);EXPECT_EQ(result.error().message_id,"am.commit.invalid_operation");
    EXPECT_EQ(bytes(root/"asset.zip"),old);clean(root);
  }
  auto r=unreadable_request(root,asset,budget);r.kind="update";
  auto result=commit_zip(r);ASSERT_FALSE(result);EXPECT_EQ(result.error().message_id,"am.commit.invalid_operation");
}
TEST(CommitProtocol, UnreadableFaultsRecoverByJournalStateWithoutParsingTheOldZip) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  auto all=std::vector<FaultPoint>(points.begin(),points.end());all.push_back(FaultPoint::after_preserve);
  for(const auto point:all) {
    SCOPED_TRACE(point_name(point));const auto root=fresh();const auto asset=id();damaged_fixture(root);
    const auto old=bytes(root/"asset.zip"),incoming=bytes(root/"backup.zip");asset_zip::ReadBudget budget(1000000);
    auto r=unreadable_request(root,asset,budget);
    r.hooks.point=[point](FaultPoint at)->Result<void>{if(at==point)return injected();return {};};
    const auto saved=root/".am/damaged"/(asset+"."+r.op_id+".zip");
    auto result=commit_zip(r);ASSERT_FALSE(result);
    const auto report=value(recover(root));for(const auto& item:report)EXPECT_NE(item.outcome,RecoveryOutcome::failed);
    const bool completed=point==FaultPoint::after_verified_journal || point==FaultPoint::before_replace ||
      point==FaultPoint::after_replace || point==FaultPoint::after_committed_journal || point==FaultPoint::after_indexed_journal;
    EXPECT_EQ(bytes(root/"asset.zip"),completed?incoming:old);
    EXPECT_EQ(std::filesystem::exists(saved),completed);
    if(completed){EXPECT_EQ(bytes(saved),old);}
    clean(root);
    if(!completed){auto retry=unreadable_request(root,asset,budget);ASSERT_TRUE(commit_zip(retry));EXPECT_EQ(bytes(root/"asset.zip"),incoming);clean(root);}
  }
}
#ifndef _WIN32
// A1-009 / B1-004: a newly created directory name needs its parent's sync.
TEST(CommitProtocol, NewDirectoryParentMustSyncBeforePublication) {
  RecordProperty("req","ADR-0006|ADR-0030");
  for (const bool damaged : {false,true}) {
    const auto root = fresh(), parent = damaged ? root/".am" : root/"assets";
    const auto directory = parent / (damaged ? "damaged" : "aa");
    asset_zip::ReadBudget budget(1000000);
    if (damaged) damaged_fixture(root);
    auto r = damaged ? unreadable_request(root,id(),budget) : request(root,id(),budget);
    if (!damaged) r.target_path = directory/"asset.zip";
    bool refused = false;
    r.hooks.before_directory_sync = [&](const Path& p) -> Result<void> {
      if (p == parent && std::filesystem::is_directory(directory)) { refused = true; return injected(); }
      return {};
    };
    EXPECT_FALSE(commit_zip(r));
    EXPECT_TRUE(refused);
    if (damaged) { EXPECT_EQ(bytes(r.target_path).size(),8192u); }
    else { EXPECT_FALSE(std::filesystem::exists(r.target_path)); }
    for (const auto& row : value(value(db::StateJournal::open(root))->list()))
      EXPECT_EQ(row.state,db::CommitState::prepared);
    value(recover(root));
  }
}
// A1-012: an already visible ZIP does not prove the rename is durable.
TEST(CommitProtocol, RecoveryRetriesDirectorySyncBeforeIndexing) {
  RecordProperty("req","ADR-0006");
  for (bool source_directory : {false, true}) {
    SCOPED_TRACE(source_directory);
    const auto root = fresh();
    const auto failing = source_directory ? root / ".am/.am-tmp" : root;
    asset_zip::ReadBudget budget(1000000);
    auto r = request(root,id(),budget);
    auto journal = value(db::StateJournal::open(root));
    r.hooks.before_directory_sync = [&](const Path& dir) -> Result<void> {
      if (dir == failing && std::filesystem::exists(r.target_path)) return injected();
      return {};
    };
    EXPECT_FALSE(commit_zip(r));
    auto rows = value(journal->list());
    ASSERT_EQ(rows.size(),1u);
    EXPECT_EQ(rows.front().state,db::CommitState::verified);
    RecoveryOptions options;
    options.hooks = r.hooks;
    auto report = value(recover(root,options));
    ASSERT_EQ(report.size(),1u);
    EXPECT_EQ(report[0].outcome,RecoveryOutcome::failed);
    ASSERT_EQ(value(journal->list()).size(),1u);
    report = value(recover(root));
    ASSERT_EQ(report.size(),1u);
    EXPECT_EQ(report[0].outcome,RecoveryOutcome::already_committed);
    clean(root);
  }
}
#endif
TEST(CommitProtocol, UnreadablePreservationCopyVerifiesBytesAndCleansSpaceFailures) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  for(const int mode:{0,1,2}) {
    SCOPED_TRACE(mode);const auto root=fresh();const auto asset=id();damaged_fixture(root);const auto old=bytes(root/"asset.zip");
    asset_zip::ReadBudget budget(1000000);auto r=unreadable_request(root,asset,budget);
#ifdef _WIN32
    r.hooks.preserve_link_error=ERROR_NOT_SUPPORTED;
#else
    r.hooks.preserve_link_error=EXDEV;
#endif
    if(mode)r.hooks.create_preserve_sink=[mode](const Path& path)->Result<std::shared_ptr<asset_zip::RandomAccessSink>>{
      auto sink=std::make_shared<FaultSink>();sink->inner=value(asset_zip::file_sink(path));sink->corrupt=mode==2;
      return std::shared_ptr<asset_zip::RandomAccessSink>(sink);
    };
    auto result=commit_zip(r);const auto saved=root/".am/damaged"/(asset+"."+r.op_id+".zip");
    if(!mode){ASSERT_TRUE(result)<<result.error().ctx.detail;EXPECT_EQ(result->preserve_kind,"copy");EXPECT_EQ(bytes(saved),old);}
    else {
      ASSERT_FALSE(result);EXPECT_EQ(result.error().code,mode==1?Errc::insufficient_space:Errc::conflict);
      if(mode==1){EXPECT_EQ(result.error().message_id,"am.storage.insufficient_space");}
      EXPECT_EQ(bytes(root/"asset.zip"),old);EXPECT_TRUE(std::filesystem::is_empty(root/".am/damaged"));
    }
    clean(root);
  }
}

TEST(CommitProtocol, UnreadableProcessDiesAfterPreserveAndAfterReplace) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  for(const auto point:{FaultPoint::after_preserve,FaultPoint::after_replace}) {
    SCOPED_TRACE(point_name(point));const auto root=fresh();const auto asset=id(),op=id();damaged_fixture(root);
    const auto old=bytes(root/"asset.zip"),incoming=bytes(root/"backup.zip");
#ifdef _WIN32
    Child child("unreadable",root,asset,op,point_name(point));EXPECT_EQ(child.wait(),91u);
#else
    const auto forked=::fork();ASSERT_GE(forked,0);
    if(!forked){const auto checkpoint=std::string(point_name(point));::execl(AM_COMMIT_HELPER,AM_COMMIT_HELPER,"unreadable",root.c_str(),asset.c_str(),op.c_str(),checkpoint.c_str(),static_cast<char*>(nullptr));std::_Exit(99);}
    int status=0;ASSERT_EQ(::waitpid(forked,&status,0),forked);ASSERT_TRUE(WIFEXITED(status));EXPECT_EQ(WEXITSTATUS(status),91);
#endif
    const auto report=value(recover(root));ASSERT_EQ(report.size(),1u);EXPECT_NE(report[0].outcome,RecoveryOutcome::failed);
    const bool completed=point==FaultPoint::after_replace;
    EXPECT_EQ(bytes(root/"asset.zip"),completed?incoming:old);
    const auto saved=root/".am/damaged"/(asset+"."+op+".zip");EXPECT_EQ(std::filesystem::exists(saved),completed);
    if(completed){EXPECT_EQ(bytes(saved),old);}
    clean(root);
  }
}

TEST(CommitProtocol, ChangedTargetAfterReplaceRecoversAlikeInBothBaseForms) {
  RecordProperty("req","K-119|ADR-0006");
  // T-054 item 5: after the replacement, an external change of the target is
  // reported identically by the manifest base and the whole-file base.
  for(const auto point:{FaultPoint::after_committed_journal,FaultPoint::after_indexed_journal}) {
    std::vector<std::pair<RecoveryOutcome,std::string>> outcomes;
    for(const bool whole:{false,true}) {
      SCOPED_TRACE(std::string(point_name(point))+(whole?" whole-file":" manifest"));
      const auto root=fresh();const auto asset=id();asset_zip::ReadBudget budget(1000000);
      if(whole)damaged_fixture(root);else write_version(root/"asset.zip");
      const auto old=bytes(root/"asset.zip");
      auto r=whole?unreadable_request(root,asset,budget):request(root,asset,budget);
      r.hooks.point=[point](FaultPoint at)->Result<void>{if(at==point)return injected();return {};};
      ASSERT_FALSE(commit_zip(r));
      write_version(r.target_path,"foreign",'z');const auto foreign=bytes(r.target_path);
      const auto report=value(recover(root));ASSERT_EQ(report.size(),1u);
      outcomes.emplace_back(report[0].outcome,report[0].error?report[0].error->message_id:std::string());
      EXPECT_EQ(bytes(r.target_path),foreign);
      if(whole){
        // The preserved damaged bytes survive: the target no longer holds them.
        const auto saved=root/".am/damaged"/(asset+"."+r.op_id+".zip");
        ASSERT_TRUE(std::filesystem::exists(saved));EXPECT_EQ(bytes(saved),old);
      }
      EXPECT_TRUE(value(recover(root)).empty());
      clean(root);
    }
    ASSERT_EQ(outcomes.size(),2u);EXPECT_EQ(outcomes[0],outcomes[1]);
    if(point==FaultPoint::after_committed_journal){EXPECT_EQ(outcomes[0].first,RecoveryOutcome::failed);EXPECT_EQ(outcomes[0].second,"am.commit.base_changed");}
    else {EXPECT_EQ(outcomes[0].first,RecoveryOutcome::cleaned);}
  }
}

TEST(CommitProtocol, UnreadableHundredMiBWholeFileChecksAreMeasured) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  const auto root=fresh();const auto asset=id();damaged_fixture(root);
  const auto target=root/"asset.zip";std::filesystem::remove(target);
  {
    auto writer=value(asset_zip::ZipWriter::create(value(asset_zip::file_sink(target))));
    add(writer,"manifest.json",manifest("large old"));
    asset_zip::EntryOptions o;o.method=asset_zip::CompressionMethod::stored;o.uncompressed_size=100ULL*1024*1024;
    auto entry=value(writer.begin_entry("content/large",o));const std::string block(1024*1024,'d');
    for(int i=0;i<100;++i)value(entry.write(std::as_bytes(std::span(block))));
    value(entry.finish());value(writer.finish());
  }
  {
    std::fstream file(target,std::ios::in|std::ios::out|std::ios::binary);
    file.seekp(-22,std::ios::end);file.put('Q');ASSERT_TRUE(file);
  }
  asset_zip::ReadBudget budget(1000000);auto r=unreadable_request(root,asset,budget);
  const auto start=std::chrono::steady_clock::now();auto result=commit_zip(r);ASSERT_TRUE(result)<<result.error().ctx.detail;
  const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
  RecordProperty("whole_file_restore_seconds",std::to_string(seconds));RecordProperty("old_zip_bytes",std::to_string(r.base->size));
  std::cout<<"T-041 100 MiB ZIP: "<<r.base->size<<" bytes, "<<seconds<<" seconds\n";
  EXPECT_EQ(value(inspect_copy_source(root/result->preserved,true)).file_sha256,r.base->file_sha256);clean(root);
}

TEST(CommitProtocol, UnreadableRecoveryRejectsChangedEvidenceAndKeepsTheLastDamagedBytes) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  for(const int changed:{0,1,2}) {
    SCOPED_TRACE(changed);const auto root=fresh();const auto asset=id();damaged_fixture(root);
    asset_zip::ReadBudget budget(1000000);auto r=unreadable_request(root,asset,budget);
    r.hooks.point=[](FaultPoint point)->Result<void>{if(point==FaultPoint::after_verified_journal)return injected();return {};};
    const auto old=bytes(r.target_path);ASSERT_FALSE(commit_zip(r));
    const auto saved=root/".am/damaged"/(asset+"."+r.op_id+".zip");
    if(!changed){std::filesystem::remove(r.target_path);std::ofstream(r.target_path,std::ios::binary)<<std::string(8192,'x');}
    if(changed==1){const auto temporary=root/".am/.am-tmp"/(asset+"."+r.op_id+".zip");std::ofstream(temporary,std::ios::binary)<<"Different temporary bytes";}
    if(changed==2)std::filesystem::last_write_time(r.target_path,std::filesystem::last_write_time(r.target_path)+std::chrono::seconds(10));
    const auto current=bytes(r.target_path);const auto report=value(recover(root));ASSERT_EQ(report.size(),1u);
    EXPECT_EQ(report[0].outcome,RecoveryOutcome::rolled_back);EXPECT_EQ(bytes(r.target_path),current);
    EXPECT_EQ(std::filesystem::exists(saved),changed==0);
    if(!changed){EXPECT_EQ(bytes(saved),old);}
    clean(root);
  }
}
TEST(CommitProtocol, EveryPreReplaceInjectedErrorRollsBackWithoutChangingTarget) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); const auto original = bytes(root / "asset.zip");
  for (const auto point : points) {
    if (point == FaultPoint::after_replace || point == FaultPoint::after_committed_journal || point == FaultPoint::after_indexed_journal) continue;
    SCOPED_TRACE(point_name(point)); asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget);
    r.hooks.point = [=](FaultPoint p) -> Result<void> { if (p == point) return injected(); return {}; };
    auto result = commit_zip(r); ASSERT_FALSE(result); EXPECT_EQ(bytes(root / "asset.zip"), original); clean(root);
  }
}
TEST(CommitProtocol, ProducerWriterVerifierAndBuiltinFailuresPreserveTarget) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); const auto original = bytes(root / "asset.zip");
  for (int failure = 0; failure < 7; ++failure) {
    asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget);
    if (failure == 0) r.producer = [](auto&) -> Result<void> { return injected(); };
    if (failure == 1) r.producer = [](auto& w) -> Result<void> { asset_zip::EntryOptions o; o.uncompressed_size = 1; auto entry = value(w.begin_entry("manifest.json", o)); return entry.finish().error(); };
    if (failure == 2) r.verifier = [](const auto&) -> Result<void> { return injected(); };
    if (failure == 3) r.producer = [](auto& w) -> Result<void> { add(w, "manifest.json", "{}"); return {}; };
    if (failure == 4) r.hooks.create_sink = [](const Path& p) -> Result<std::shared_ptr<asset_zip::RandomAccessSink>> { auto s = std::make_shared<FaultSink>(); s->inner = value(asset_zip::file_sink(p)); s->corrupt = true; return std::shared_ptr<asset_zip::RandomAccessSink>(s); };
    if (failure == 5) r.verifier = [](const auto&) -> Result<void> { throw std::runtime_error("Injected verifier exception"); };
    if (failure == 6) r.verifier = [](const auto&) -> Result<void> { throw 42; };
    auto result = commit_zip(r); ASSERT_FALSE(result); EXPECT_EQ(bytes(root / "asset.zip"), original); clean(root);
    if (failure >= 2) { EXPECT_EQ(result.error().message_id, "am.commit.verification_failed"); EXPECT_TRUE(result.error().cause); }
  }
}
TEST(CommitProtocol, BaseChangesAndInvalidPathsAreRejected) {
  RecordProperty("req", "ADR-0006|ADR-0025");
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); asset_zip::ReadBudget budget(1000000);
  auto before = request(root, asset, budget); write_version(root / "asset.zip", "two", 't'); auto changed = bytes(root / "asset.zip");
  auto result = commit_zip(before); ASSERT_FALSE(result); EXPECT_EQ(result.error().message_id, "am.commit.base_changed"); EXPECT_EQ(bytes(root / "asset.zip"), changed);
  auto during = request(root, asset, budget); during.hooks.point = [&](FaultPoint p) -> Result<void> { if (p == FaultPoint::after_verify) write_version(root / "asset.zip", "out", 'x'); return {}; };
  result = commit_zip(during); ASSERT_FALSE(result); EXPECT_EQ(result.error().message_id, "am.commit.base_changed"); valid(root / "asset.zip"); EXPECT_NE(bytes(root / "asset.zip"), changed); clean(root);
  auto outside = request(root, asset, budget); outside.target_path = root.parent_path() / "outside.zip"; result = commit_zip(outside); ASSERT_FALSE(result); EXPECT_EQ(result.error().message_id, "am.commit.invalid_path");
}
TEST(CommitProtocol, PostReplaceCallbackErrorsRemainRecoverable) {
  RecordProperty("req", "ADR-0006|ADR-0025");
  for (int phase = 0; phase < 3; ++phase) {
    const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); const auto old = bytes(root / "asset.zip");
    asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget);
    if (phase == 0) r.hooks.point = [](FaultPoint p) -> Result<void> { if (p == FaultPoint::after_replace) throw 42; return {}; };
    else r.on_committed = [](const auto&) -> Result<void> { return injected(); };
    auto failed = commit_zip(r); ASSERT_FALSE(failed); valid(root / "asset.zip"); EXPECT_NE(bytes(root / "asset.zip"), old);
    auto journal = value(db::StateJournal::open(root)); ASSERT_EQ(value(journal->list()).size(), 1u);
    RecoveryOptions options; int calls = 0;
    options.on_committed = [&](const auto&) -> Result<void> { ++calls; if (phase == 2) throw 42; return {}; };
    auto report = value(recover(root, options)); ASSERT_EQ(report.size(), 1u); EXPECT_EQ(calls, 1);
    EXPECT_EQ(report[0].outcome, phase == 0 ? RecoveryOutcome::already_committed : phase == 1 ? RecoveryOutcome::completed : RecoveryOutcome::failed);
    if (phase == 2) { ASSERT_EQ(value(journal->list()).size(), 1u); options.on_committed = {}; report = value(recover(root, options)); EXPECT_EQ(report[0].outcome, RecoveryOutcome::completed); }
    clean(root);
  }
}
TEST(CommitProtocol, SpaceBeforeAndDuringWriteLeavesNoOperation) {
  RecordProperty("req", "K-117|ADR-0033");
  for (int phase = 0; phase < 2; ++phase) {
    const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); const auto old = bytes(root / "asset.zip"); asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget);
    if (phase == 0) r.hooks.free_space = [](const Path&) -> Result<std::uint64_t> { return std::uint64_t{0}; };
    else r.hooks.create_sink = [](const Path& p) -> Result<std::shared_ptr<asset_zip::RandomAccessSink>> { auto s = std::make_shared<FaultSink>(); s->inner = value(asset_zip::file_sink(p)); return std::shared_ptr<asset_zip::RandomAccessSink>(s); };
    auto result = commit_zip(r); ASSERT_FALSE(result); EXPECT_EQ(result.error().code, Errc::insufficient_space); EXPECT_EQ(bytes(root / "asset.zip"), old);
    if (phase == 0) { EXPECT_FALSE(std::filesystem::exists(root / ".am/state.sqlite")); }
    clean(root);
  }
}
TEST(CommitProtocol, FallbackOnlyForUnsupportedAndChecksTheMovedIdentity) {
  RecordProperty("req", "ADR-0006|ADR-0025");
#ifdef _WIN32
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); asset_zip::ReadBudget budget(1000000);
  auto r = request(root, asset, budget); r.hooks.rename_ex_error = ERROR_NOT_SUPPORTED;
  auto result = commit_zip(r); ASSERT_TRUE(result) << result.error().ctx.detail; EXPECT_EQ(result->replacement, Replacement::move_file_ex); clean(root);
  auto denied = request(root, asset, budget); denied.hooks.rename_ex_error = ERROR_ACCESS_DENIED; bool fallback = false; const auto old = bytes(root / "asset.zip");
  denied.hooks.before_fallback = [&](const Path&) -> Result<void> { fallback = true; return {}; }; result = commit_zip(denied); ASSERT_FALSE(result); EXPECT_FALSE(fallback); EXPECT_EQ(result.error().message_id, "am.commit.replace_failed"); EXPECT_EQ(bytes(root / "asset.zip"), old); clean(root);
  auto swapped = request(root, asset, budget); swapped.hooks.rename_ex_error = ERROR_NOT_SUPPORTED;
  const auto foreign = root / ".am/.am-tmp" / (asset + "." + swapped.op_id + ".zip");
  swapped.hooks.before_fallback = [&](const Path& temp) -> Result<void> {
    std::filesystem::rename(temp, root / "displaced.zip");
    write_version(temp, "new", 'q');
    return {};
  };
  // B1-001: the failed fallback must leave the previous target intact.
  result = commit_zip(swapped); ASSERT_FALSE(result); EXPECT_EQ(result.error().message_id, "am.commit.replace_failed");
  EXPECT_EQ(bytes(root / "asset.zip"), old);
  const auto report = value(recover(root));
  ASSERT_EQ(report.size(), 1u);
  EXPECT_EQ(report.front().outcome, RecoveryOutcome::skipped);
  EXPECT_TRUE(std::filesystem::exists(foreign));
  EXPECT_TRUE(value(value(db::StateJournal::open(root))->list()).empty());
#else
  GTEST_SKIP() << "Win32 fallback test";
#endif
}
TEST(CommitProtocol, ProtectedTemporaryFileDeniesAnotherWriter) {
  RecordProperty("req", "ADR-0006");
#ifdef _WIN32
  const auto root = fresh(); const auto asset = id(); asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget); unsigned checks = 0;
  r.hooks.point = [&](FaultPoint p) -> Result<void> {
    if (p == FaultPoint::after_verify || p == FaultPoint::after_verified_journal || p == FaultPoint::before_replace) {
      auto path = am::paths::native(root / ".am/.am-tmp" / (asset + "." + r.op_id + ".zip"));
      auto handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    EXPECT_EQ(handle, INVALID_HANDLE_VALUE);
    if (handle == INVALID_HANDLE_VALUE) { EXPECT_EQ(GetLastError(), ERROR_SHARING_VIOLATION); }
    else CloseHandle(handle);
    ++checks;
    } return {};
  };
  auto result = commit_zip(r); ASSERT_TRUE(result) << result.error().ctx.detail; EXPECT_EQ(checks, 3u); clean(root);
#else
  GTEST_SKIP() << "Win32 sharing test";
#endif
}
TEST(CommitProtocol, LockHeldByAnotherProcessIsReleasedByKill) {
  RecordProperty("req", "ADR-0025");
#ifdef _WIN32
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); const auto marker = root / "holder.ready";
  Child holder("hold", root, asset, marker.string()); ready(marker); asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget);
  auto blocked = commit_zip(r); ASSERT_FALSE(blocked); EXPECT_EQ(blocked.error().message_id, "am.commit.locked"); EXPECT_FALSE(std::filesystem::exists(root / ".am/state.sqlite"));
  holder.kill(); r.lock_timeout = std::chrono::seconds(2); auto result = commit_zip(r); ASSERT_TRUE(result) << result.error().ctx.detail; clean(root);
#else
  GTEST_SKIP() << "Win32 child process test";
#endif
}
TEST(CommitProtocol, KillEveryCheckpointThreeTimesAndRecover) {
  RecordProperty("req", "ADR-0006|ADR-0025");
#ifdef _WIN32
  for (const auto point : points) for (int repeat = 0; repeat < 3; ++repeat) {
    SCOPED_TRACE(std::string(point_name(point)) + " " + std::to_string(repeat));
    const auto root = fresh(); const auto asset = id(), op = id(); write_version(root / "asset.zip"); const auto old = bytes(root / "asset.zip");
    Child child("crash", root, asset, op, point_name(point)); ASSERT_EQ(child.wait(), 91u); valid(root / "asset.zip");
    RecoveryOptions options; options.lock_timeout = std::chrono::seconds(2); auto report = value(recover(root, options));
    const bool rollback = point == FaultPoint::after_lock || point == FaultPoint::after_prepared || point == FaultPoint::mid_write || point == FaultPoint::after_finish || point == FaultPoint::after_verify;
    if (point == FaultPoint::after_lock) { EXPECT_TRUE(report.empty()); }
    else {
      ASSERT_EQ(report.size(), 1u); const auto expected = rollback ? RecoveryOutcome::rolled_back : point == FaultPoint::after_replace ? RecoveryOutcome::already_committed : point == FaultPoint::after_indexed_journal ? RecoveryOutcome::cleaned : RecoveryOutcome::completed;
      EXPECT_EQ(report[0].outcome, expected); EXPECT_FALSE(report[0].verifier_skipped);
      std::cout << "KILL " << point_name(point) << " outcome=" << outcome_name(report[0].outcome) << " run=" << repeat + 1 << '\n';
    }
    if (point == FaultPoint::after_lock) std::cout << "KILL after_lock outcome=no_pending_operation run=" << repeat + 1 << '\n';
    if (rollback) { EXPECT_EQ(bytes(root / "asset.zip"), old); } else EXPECT_NE(bytes(root / "asset.zip"), old);
    valid(root / "asset.zip"); clean(root); EXPECT_TRUE(AssetLock::acquire(root, asset, std::chrono::seconds(2)));
  }
#else
  GTEST_SKIP() << "Win32 kill matrix";
#endif
}
TEST(CommitProtocol, RecoveryUsesWholeFileIdentityNotOnlyManifest) {
  RecordProperty("req", "ADR-0006");
#ifdef _WIN32
  for (int mode = 0; mode < 4; ++mode) {
    const auto root = fresh(); const auto asset = id(), op = id(); write_version(root / "asset.zip"); const auto old = bytes(root / "asset.zip");
    const auto point = mode < 2 ? FaultPoint::after_verified_journal : mode == 2 ? FaultPoint::after_replace : FaultPoint::after_committed_journal;
    Child child("crash", root, asset, op, point_name(point)); ASSERT_EQ(child.wait(), 91u);
    const auto path = mode < 2 ? root / ".am/.am-tmp" / (asset + "." + op + ".zip") : root / "asset.zip";
    if (mode == 0) { auto data = bytes(path); data[200] ^= std::byte{1}; std::ofstream out(path, std::ios::binary); out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size())); }
    else write_version(path, "new", 'q');
    const auto foreign = mode >= 2 ? bytes(path) : std::vector<std::byte>{}; auto report = value(recover(root)); ASSERT_EQ(report.size(), 1u);
    EXPECT_EQ(report[0].outcome, mode == 3 ? RecoveryOutcome::failed : RecoveryOutcome::rolled_back);
    if (mode == 3) { ASSERT_TRUE(report[0].error); EXPECT_EQ(report[0].error->message_id, "am.commit.base_changed"); }
    EXPECT_FALSE(report[0].verifier_skipped); EXPECT_EQ(bytes(root / "asset.zip"), mode < 2 ? old : foreign); clean(root);
  }
#else
  GTEST_SKIP() << "Win32 crash identity test";
#endif
}
TEST(CommitProtocol, OpenReaderKeepsOldBytesAndNewReadersSeeNewVersion) {
  RecordProperty("req", "ADR-0025");
#ifdef _WIN32
  for (const bool crash : {false, true}) {
    const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip");
    auto source = value(asset_zip::file_source(root / "asset.zip", true)); auto archive = value(asset_zip::ZipArchive::open(source));
    const auto old = bytes(root / "asset.zip"); asset_zip::ReadBudget budget(1000000); const auto old_hash = value(archive.verify_entry(1, budget, true)).sha256;
    if (crash) { Child child("crash", root, asset, id(), "after_replace"); ASSERT_EQ(child.wait(), 91u); auto report = value(recover(root)); ASSERT_EQ(report.size(), 1u); EXPECT_EQ(report[0].outcome, RecoveryOutcome::already_committed); }
    else { auto r = request(root, asset, budget); auto result = commit_zip(r); ASSERT_TRUE(result) << result.error().ctx.detail; }
    for (const auto& e : archive.entries()) EXPECT_TRUE(archive.verify_entry(e.index, budget, true));
    EXPECT_EQ(value(archive.verify_entry(1, budget, true)).sha256, old_hash); EXPECT_NE(bytes(root / "asset.zip"), old); valid(root / "asset.zip"); clean(root);
  }
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); const auto old = bytes(root / "asset.zip");
  auto no_delete = value(asset_zip::file_source(root / "asset.zip")); asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget); auto failed = commit_zip(r);
  ASSERT_FALSE(failed); EXPECT_EQ(failed.error().message_id, "am.commit.replace_failed"); EXPECT_EQ(bytes(root / "asset.zip"), old); clean(root);
#else
  GTEST_SKIP() << "Win32 open reader replacement";
#endif
}
#ifndef _WIN32
// On WSL drvfs a descriptor opened while commit_zip renames the new
// version over the name can report the old version's length and return the new
// version's bytes. That race is
// not reproducible step by step; its deterministic sign on the same filesystem is
// that fstat of a held descriptor follows the name after a rename.
bool held_descriptor_follows_name(const std::filesystem::path& root) {
  const auto bin = root / "follow-probe.bin", next = root / "follow-probe.next", old = root / "follow-probe.old";
  { std::ofstream(bin, std::ios::binary) << "a"; std::ofstream(next, std::ios::binary) << "bb"; }
  const int fd = ::open(bin.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd == -1) throw std::runtime_error("Probe open failed");
  std::filesystem::rename(bin, old); std::filesystem::rename(next, bin);
  struct stat info {};
  const bool follows = ::fstat(fd, &info) != 0 || info.st_size != 1; ::close(fd);
  std::error_code ignored; for (const auto& path : {bin, next, old}) std::filesystem::remove(path, ignored);
  return follows;
}
#endif
TEST(CommitProtocol, ConcurrentReadersNeverObserveAnIntermediateZip) {
  RecordProperty("req", "ADR-0025");
  const auto root = fresh(); const auto asset = id(); write_version(root / "asset.zip"); std::atomic<unsigned> reads = 0, failed = 0;
#ifndef _WIN32
  if (held_descriptor_follows_name(root)) { clean(root); GTEST_SKIP() << "A held descriptor follows its name after a rename on this filesystem (WSL drvfs)"; }
#endif
  std::vector<std::vector<std::byte>> versions{bytes(root / "asset.zip")};
  for (int i = 0; i < 3; ++i) {
    auto sink = std::make_shared<asset_zip::MemorySink>(); auto writer = value(asset_zip::ZipWriter::create(sink));
    produce(writer, "version-" + std::to_string(i), static_cast<char>('a' + i)); value(writer.finish()); versions.emplace_back(sink->bytes().begin(), sink->bytes().end());
  }
  // T-054 item 7: an invalid observation records what the reader saw, so a rare
  // failure can be classified (product protocol or filesystem) rather than guessed.
  std::mutex details_mutex; std::vector<std::string> details;
  auto hex = [](std::span<const std::byte> data) {
    static constexpr char digits[] = "0123456789abcdef"; std::string out;
    for (const auto b : data) { const auto v = std::to_integer<unsigned>(b); out += digits[v >> 4]; out += digits[v & 15]; }
    return out;
  };
  auto record = [&](const std::string& stage, const std::string& what, std::optional<std::uint64_t> size, const std::vector<std::byte>& observed) {
    std::ostringstream line;
    line << "stage=" << stage << " error=" << what << " size_at_open=" << (size ? std::to_string(*size) : std::string("-"))
         << " observed=" << observed.size();
    if (!observed.empty())
      line << " head=" << hex(std::span(observed).first(std::min<std::size_t>(8, observed.size())))
           << " tail=" << hex(std::span(observed).last(std::min<std::size_t>(22, observed.size())));
    // Offset of the last EOCD signature in the observed bytes, then the sizes of the
    // known versions, so a mixed descriptor (size of one version, bytes of another) shows.
    std::optional<std::size_t> eocd;
    for (std::size_t i = observed.size() >= 4 ? observed.size() - 4 + 1 : 0; i-- > 0;)
      if (observed[i] == std::byte{0x50} && observed[i + 1] == std::byte{0x4b} && observed[i + 2] == std::byte{0x05} && observed[i + 3] == std::byte{0x06}) { eocd = i; break; }
    line << " last_eocd=" << (eocd ? std::to_string(*eocd) : std::string("-")) << " versions=";
    for (std::size_t v = 0; v < versions.size(); ++v) line << (v ? "," : "") << versions[v].size();
    std::error_code ignored;
    line << " size_now=" << std::filesystem::file_size(root / "asset.zip", ignored);
    std::lock_guard lock(details_mutex); details.push_back(line.str());
  };
  std::jthread observer([&](std::stop_token token) { while (!token.stop_requested()) {
    std::string stage = "open"; std::optional<std::uint64_t> size; std::vector<std::byte> observed;
    std::shared_ptr<const asset_zip::RandomAccessSource> held;
    // When the archive cannot be parsed, keep the bytes the held descriptor returns
    // within its open-time length: where their last EOCD signature sits tells which
    // version the descriptor actually reads.
    auto keep_bytes = [&] {
      if (!held || !observed.empty()) return;
      observed.resize(static_cast<std::size_t>(held->size())); std::size_t offset = 0;
      while (offset < observed.size()) { auto count = held->read_at(offset, std::span(observed).subspan(offset)); if (!count || !*count) break; offset += *count; }
      observed.resize(offset);
    };
    try {
    auto source = value(asset_zip::file_source(root / "asset.zip", true)); held = source; size = source->size(); stage = "zip_open";
    auto archive = value(asset_zip::ZipArchive::open(source)); asset_zip::ReadBudget budget(1000000); stage = "verify_entry";
    for (const auto& e : archive.entries()) value(archive.verify_entry(e.index, budget, true));
    stage = "read"; observed.resize(static_cast<std::size_t>(source->size())); std::size_t offset = 0;
    while (offset < observed.size()) { auto count = value(source->read_at(offset, std::span(observed).subspan(offset))); if (!count) throw std::runtime_error("Intermediate EOF at " + std::to_string(offset)); offset += count; }
    stage = "compare";
    if (std::find(versions.begin(), versions.end(), observed) == versions.end()) throw std::runtime_error("Intermediate ZIP bytes");
    ++reads;
  } catch (const am::Error& e) {
    ++failed; keep_bytes(); record(stage, e.message_id + " " + e.ctx.detail, size, observed);
  } catch (const std::exception& e) {
    ++failed; keep_bytes(); record(stage, e.what(), size, observed);
  } catch (...) { ++failed; record(stage, "unknown", size, observed); } } });
  for (int i = 0; i < 3; ++i) {
    asset_zip::ReadBudget budget(1000000); auto r = request(root, asset, budget); r.hooks.point = [](FaultPoint p) -> Result<void> { if (p == FaultPoint::before_replace) std::this_thread::sleep_for(std::chrono::milliseconds(20)); return {}; };
    r.producer = [i](auto& writer) -> Result<void> { produce(writer, "version-" + std::to_string(i), static_cast<char>('a' + i)); return {}; };
    auto result = commit_zip(r); EXPECT_TRUE(result) << (result ? "" : result.error().ctx.detail);
  }
  observer.request_stop(); observer.join();
  for (const auto& detail : details) std::cout << "ATOMIC invalid " << detail << '\n';
  EXPECT_GT(reads, 0u); EXPECT_EQ(failed, 0u); std::cout << "ATOMIC observations=" << reads << " invalid=" << failed << '\n'; clean(root);
}
// A1-005 / B1-003: use the same reader and writer that the application uses.
TEST(CommitProtocol, HeldOrphanSourceAndSinkSurviveCleanup) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(), dir = root / ".am/.am-tmp";
  std::filesystem::create_directories(dir);
  write_version(dir / "source.zip");
  RecoveryOptions later;
  later.now += std::chrono::hours(26);
  {
    auto source = value(asset_zip::file_source(dir / "source.zip"));
    auto sink = value(asset_zip::file_sink(dir / "sink.zip"));
    const auto report = value(recover(root, later));
    EXPECT_TRUE(std::filesystem::exists(dir / "source.zip"));
    EXPECT_TRUE(std::filesystem::exists(dir / "sink.zip"));
    EXPECT_EQ(std::count_if(report.begin(), report.end(), [](const auto& item) {
      return item.outcome == RecoveryOutcome::cleaned;
    }), 0);
    value(sink->close());
  }
  value(recover(root, later));
  EXPECT_TRUE(std::filesystem::is_empty(dir));
}
// A1-001: a concurrently occupied name cannot be replaced by a create.
TEST(CommitProtocol, CreateConflictRetainsBothFiles) {
  RecordProperty("req", "ADR-0006|ADR-0025");
  const auto root = fresh();
  asset_zip::ReadBudget budget(1000000);
  auto r = request(root, id(), budget);
  const auto temp = root / ".am/.am-tmp" / (r.asset_id + "." + r.op_id + ".zip");
  std::vector<std::byte> existing, verified;
  r.hooks.point = [&](FaultPoint p) -> Result<void> {
    if (p == FaultPoint::after_finish) verified = bytes(temp);
    if (p == FaultPoint::before_replace) {
      write_version(r.target_path);
      existing = bytes(r.target_path);
    }
    return {};
  };
  auto result = commit_zip(r);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.commit.target_exists");
  EXPECT_EQ(result.error().code, Errc::conflict);
  EXPECT_EQ(bytes(r.target_path), existing);
  EXPECT_EQ(bytes(temp), verified);
  EXPECT_TRUE(value(value(db::StateJournal::open(root))->list()).empty());
}
// A1-003: a live attempt owns only the file it created exclusively.
TEST(CommitProtocol, TempCollisionPreservesThePreviousFile) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh();
  asset_zip::ReadBudget budget(1000000);
  auto r = request(root, id(), budget);
  const auto temp = root / ".am/.am-tmp" / (r.asset_id + "." + r.op_id + ".zip");
  std::filesystem::create_directories(temp.parent_path());
  write_version(temp);
  const auto before = bytes(temp);
  auto result = commit_zip(r);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, Errc::conflict);
  EXPECT_EQ(result.error().message_id, "am.commit.temp_exists");
  EXPECT_EQ(bytes(temp), before);
  EXPECT_FALSE(std::filesystem::exists(r.target_path));
  EXPECT_TRUE(value(value(db::StateJournal::open(root))->list()).empty());
}
TEST(CommitProtocol, OrphanAgeAndBusyHandleProtectCleanup) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(); const auto dir = root / ".am/.am-tmp"; std::filesystem::create_directories(dir);
  write_version(dir / "young.zip"); write_version(dir / "old.zip"); write_version(dir / "busy.zip");
  const auto old_time = std::filesystem::file_time_type::clock::now() - std::chrono::hours(25); std::filesystem::last_write_time(dir / "old.zip", old_time); std::filesystem::last_write_time(dir / "busy.zip", old_time);
  auto held = value(asset_zip::file_source(dir / "busy.zip"));
  auto report = value(recover(root));
  EXPECT_TRUE(std::filesystem::exists(dir / "young.zip")); EXPECT_FALSE(std::filesystem::exists(dir / "old.zip")); EXPECT_TRUE(std::filesystem::exists(dir / "busy.zip"));
  EXPECT_EQ(std::count_if(report.begin(), report.end(), [](const auto& x) { return x.outcome == RecoveryOutcome::cleaned; }), 1);
}
TEST(CommitProtocol, OrphanImportAreasFollowAgeAndBusyRules) {
  RecordProperty("req", "ADR-0006|K-6");
  const auto root = fresh(); const auto areas = root / ".am/.am-tmp/import";
  for (const auto* name : {"young", "old", "busy"}) { std::filesystem::create_directories(areas / name / "deep"); write_version(areas / name / "deep/n.zip"); }
  std::filesystem::create_directories(areas / "empty-old");
  const auto old_time = std::filesystem::file_time_type::clock::now() - std::chrono::hours(25);
  for (const auto* name : {"old", "busy"}) {
    std::filesystem::last_write_time(areas / name / "deep/n.zip", old_time);
    std::filesystem::last_write_time(areas / name / "deep", old_time); std::filesystem::last_write_time(areas / name, old_time);
  }
  std::filesystem::last_write_time(areas / "empty-old", old_time);
  // A young file keeps an otherwise old area.
  std::filesystem::last_write_time(areas / "young" / "deep", old_time); std::filesystem::last_write_time(areas / "young", old_time);
  {
    auto held = value(asset_zip::file_source(areas / "busy/deep/n.zip"));
    const auto report = value(recover(root));
    EXPECT_TRUE(std::filesystem::exists(areas / "young/deep/n.zip"));
    EXPECT_FALSE(std::filesystem::exists(areas / "old")); EXPECT_FALSE(std::filesystem::exists(areas / "empty-old"));
    EXPECT_TRUE(std::filesystem::exists(areas / "busy/deep/n.zip"));
    EXPECT_EQ(std::count_if(report.begin(), report.end(), [](const auto& x) { return x.outcome == RecoveryOutcome::cleaned; }), 2);
    EXPECT_EQ(std::count_if(report.begin(), report.end(), [](const auto& x) { return x.outcome == RecoveryOutcome::failed; }), 0);
  }
  // The shared parent itself is never removed; a later open with a shifted clock cleans the young area.
  RecoveryOptions later; later.now = std::chrono::system_clock::now() + std::chrono::hours(25);
  value(recover(root, later));
  EXPECT_TRUE(std::filesystem::exists(areas)); EXPECT_FALSE(std::filesystem::exists(areas / "young")); EXPECT_FALSE(std::filesystem::exists(areas / "busy"));
}
TEST(CommitProtocol, MixedRecoveryOperationsAndBusyAssetAreIndependent) {
  RecordProperty("req", "ADR-0006|ADR-0025");
  const auto root = fresh(); auto journal = value(db::StateJournal::open(root)); std::vector<std::string> assets;
  for (int n = 0; n < 4; ++n) {
    db::PendingOperation row; row.op_id = id(); row.asset_id = id(); row.kind = "create"; assets.push_back(row.asset_id); row.target_path = root / (std::to_string(n) + ".zip"); row.temp_path = root / ".am/.am-tmp" / (row.asset_id + "." + row.op_id + ".zip");
    std::filesystem::create_directories(row.temp_path.parent_path()); write_version(row.temp_path); value(journal->insert(row));
    if (n == 1 || n == 2) { db::NewFileEvidence evidence{0, std::string(64, 'a'), std::string(64, 'b')}; value(journal->advance(row.op_id, db::CommitState::prepared, db::CommitState::verified, evidence)); value(journal->advance(row.op_id, db::CommitState::verified, db::CommitState::committed)); if (n == 2) value(journal->advance(row.op_id, db::CommitState::committed, db::CommitState::indexed)); std::filesystem::remove(row.temp_path); }
  }
  auto held = value(AssetLock::acquire(root, assets[3])); auto report = value(recover(root));
  EXPECT_EQ(std::count_if(report.begin(), report.end(), [](const auto& x) { return x.outcome == RecoveryOutcome::skipped_locked; }), 1);
  EXPECT_EQ(value(journal->list()).size(), 1u);
}
TEST(CommitProtocol, RawCopyPreservesDosTimeAndNewEntryOptionsStillApply) {
  RecordProperty("req", "ADR-0006");
  auto a = std::make_shared<asset_zip::MemorySink>(); asset_zip::WriterOptions o; o.dos_time = {0x5432, 0x3456}; auto w = value(asset_zip::ZipWriter::create(a, o)); add(w, "manifest.json", manifest("old")); auto summary = value(w.finish());
  auto source = value(asset_zip::memory_source({a->bytes().begin(), a->bytes().end()})); auto archive = value(asset_zip::ZipArchive::open(source));
  auto b = std::make_shared<asset_zip::MemorySink>(); o.dos_time = {0x2222, 0x1111}; auto out = value(asset_zip::ZipWriter::create(b, o)); asset_zip::ReadBudget budget(1000000); value(out.copy_raw(archive, 0, budget));
  asset_zip::EntryOptions entry; entry.dos_time = asset_zip::DosTime{0x3333, 0x1234}; auto e = value(out.begin_entry("content/empty", entry)); value(e.finish()); value(out.finish());
  auto copy = value(asset_zip::ZipArchive::open(value(asset_zip::memory_source({b->bytes().begin(), b->bytes().end()}))));
  EXPECT_EQ(copy.entries()[0].dos_time, 0x3456); EXPECT_EQ(copy.entries()[0].dos_date, 0x5432); EXPECT_EQ(copy.entries()[1].dos_time, 0x1234); EXPECT_EQ(copy.entries()[1].dos_date, 0x3333);
}
TEST(CommitProtocol, OneGiBVerificationMemoryAndWholeFileHashTiming) {
  RecordProperty("req", "K-116|ADR-0006");
  const auto root = fresh(); asset_zip::ReadBudget budget(2ULL * 1024 * 1024 * 1024); auto r = request(root, id(), budget); r.estimated_size = 16 * 1024 * 1024;
  r.producer = [](auto& writer) -> Result<void> {
    add(writer, "manifest.json", manifest("new")); asset_zip::EntryOptions o; o.uncompressed_size = 1024ULL * 1024 * 1024;
    auto entry = value(writer.begin_entry("content/zeros", o)); std::array<std::byte, 65536> zeros{};
    for (std::uint64_t n = 0; n < o.uncompressed_size; n += zeros.size()) { value(entry.write(zeros)); }
    value(entry.finish()); return {};
  };
  const auto started = std::chrono::steady_clock::now(); auto result = commit_zip(r); ASSERT_TRUE(result) << result.error().ctx.detail;
  std::cout << "COMMIT 1GiB: seconds=" << std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() << " file_hash_seconds=" << result->file_hash_seconds << " zip_bytes=" << result->size;
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX memory{}; memory.cb = sizeof(memory); ASSERT_TRUE(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
  std::cout << " peak_working_set_bytes=" << memory.PeakWorkingSetSize << " peak_commit_bytes=" << memory.PeakPagefileUsage;
#endif
  std::cout << '\n'; clean(root);
}
TEST(CommitProtocol, WindowsAndFilesystemEvidence) {
  RecordProperty("req", "ADR-0025");
#ifdef _WIN32
  const auto root = fresh(); std::array<wchar_t, 32768> volume{}; std::array<wchar_t, 64> filesystem{};
  ASSERT_TRUE(GetVolumePathNameW(root.c_str(), volume.data(), static_cast<DWORD>(volume.size()))); ASSERT_TRUE(GetVolumeInformationW(volume.data(), nullptr, 0, nullptr, nullptr, nullptr, filesystem.data(), static_cast<DWORD>(filesystem.size())));
  EXPECT_EQ(std::wstring(filesystem.data()), L"NTFS"); OSVERSIONINFOW version{}; version.dwOSVersionInfoSize = sizeof(version);
  using Version = LONG(WINAPI*)(OSVERSIONINFOW*); Version query = nullptr; auto address = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"); std::memcpy(&query, &address, sizeof(query)); ASSERT_NE(query, nullptr); ASSERT_EQ(query(&version), 0);
  std::wcout << L"ENV Windows=" << version.dwMajorVersion << L'.' << version.dwMinorVersion << L" build=" << version.dwBuildNumber << L" filesystem=" << filesystem.data() << L" volume=" << volume.data() << L'\n';
#else
  GTEST_SKIP() << "Win32 OS and NTFS evidence APIs";
#endif
}

TEST(CommitProtocol, CancellationRollsBackBeforePublicationAndIgnoresLateStop) {
  RecordProperty("req","ADR-0006|K-121");
  for(const auto point:points) {
    SCOPED_TRACE(point_name(point));
    const auto root=fresh(); const auto asset=id(); asset_zip::ReadBudget budget(1000000);
    auto r=request(root,asset,budget); std::stop_source stop; r.stop=stop.get_token(); unsigned indexed=0;
    r.hooks.point=[&](FaultPoint p)->Result<void>{ if(p==point) stop.request_stop(); return {}; };
    r.on_committed=[&](const auto&)->Result<void>{ ++indexed; return {}; };
    const auto result=commit_zip(r);
    const bool late=point==FaultPoint::after_replace || point==FaultPoint::after_committed_journal || point==FaultPoint::after_indexed_journal;
    if(late) { ASSERT_TRUE(result)<<to_log_string(result.error()); EXPECT_EQ(indexed,1u); valid(r.target_path); }
    else { ASSERT_FALSE(result); EXPECT_EQ(result.error().code,Errc::cancelled); EXPECT_EQ(result.error().message_id,"am.commit.cancelled"); EXPECT_FALSE(std::filesystem::exists(r.target_path)); EXPECT_EQ(indexed,0u); }
    clean(root);
    auto lock=AssetLock::acquire(root,asset); EXPECT_TRUE(lock);
  }
}

#include "am/services/import/zip_support.hpp"
// T-080 D-1 / B1-003: no open payload is required to protect a living area.
TEST(CommitProtocol, AuditLiveAndAbandonedImportAreaLeases) {
  RecordProperty("req","ADR-0006|K-6");
  const auto root=fresh();
  RecoveryOptions later;
  later.now=std::chrono::system_clock::now()+std::chrono::hours(1000);
  {
    am::import::TempArea area(root);
    std::filesystem::create_directories(area.path);
    const auto report=value(recover(root,later));
    EXPECT_TRUE(std::filesystem::is_directory(area.path));
    EXPECT_TRUE(std::any_of(report.begin(),report.end(),[](const auto& item){
      return item.outcome==RecoveryOutcome::skipped;
    }));
  }
  const auto areas=root/".am/.am-tmp/import";
#ifdef _WIN32
  // GoogleTest re-executes this test on Windows. Pass the parent's unique path.
  std::wstring inherited(32768, L'\0');
  inherited.resize(GetEnvironmentVariableW(L"AM_TEST_ORPHAN_ROOT",inherited.data(),32768));
  if(inherited.empty()) {
    inherited=root.native();
    ASSERT_TRUE(SetEnvironmentVariableW(L"AM_TEST_ORPHAN_ROOT",inherited.c_str()));
  }
  const Path orphan_root(inherited);
#else
  const auto& orphan_root=root;
#endif
  EXPECT_EXIT({
    am::import::TempArea abandoned(orphan_root);
    std::filesystem::create_directories(abandoned.path);
    std::_Exit(0);
  },testing::ExitedWithCode(0),"");
#ifdef _WIN32
  SetEnvironmentVariableW(L"AM_TEST_ORPHAN_ROOT",nullptr);
#endif
  ASSERT_FALSE(std::filesystem::is_empty(areas));
  value(recover(root));
  EXPECT_FALSE(std::filesystem::is_empty(areas));
  value(recover(root,later));
  EXPECT_TRUE(std::filesystem::is_empty(areas));
}
