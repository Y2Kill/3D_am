#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include <array>
#include <set>
#include <zlib.h>
#include "am/foundation/uuid.hpp"
#include "am/application/import_service.hpp"
#include "am/services/import/run.hpp"
#include "am/storage/archive/input_archive.hpp"
#include "zip_builder.hpp"
namespace {
namespace fs=std::filesystem;
namespace zip=am::asset_zip;
template<class T>T take(am::Result<T> r){if(!r)throw std::runtime_error(am::to_log_string(r.error()));return std::move(*r);}
class ImportArchiveRun : public testing::Test {
 protected:
  fs::path work,source,library,plan_file;
  am::import::ImportPlan plan;
  std::optional<am::catalog::Catalog> catalog;
  void SetUp() override {
    work=fs::path(test_scratch::directory(AM_IMPORT_SCAN_ROOT))/"archive-run"/am::Uuid::v4().to_string();
    source=work/"source"; library=work/"library"; plan_file=work/"plan.json";
    fs::create_directories(source);
    take(am::library::Library::init(library));
    am::library::OpenOptions options; options.application_version="test";
    options.capabilities.emplace(); options.capabilities->mode=am::repository::StorageMode::full;
    options.capabilities->filesystem="synthetic unit-test capabilities";
    catalog.emplace(take(am::catalog::Catalog::open(library,options)));
  }
  fs::path fixture(const std::vector<zip_test::Entry>& entries,std::string name="model.zip") {
    const auto target=source/name; fs::create_directories(target.parent_path());
    const auto built=zip_test::build(entries);
    std::ofstream out(target,std::ios::binary); out.write(reinterpret_cast<const char*>(built.bytes.data()),static_cast<std::streamsize>(built.bytes.size()));
    return target;
  }
  void scan(const fs::path& root,bool hash=false) {
    am::import::ScanRequest r; r.roots={root}; r.hash_inputs=hash; r.profile=take(am::application::load_import_profile());
    plan=take(am::import::scan(r));
  }
  void include() {
    for(auto& c:plan.value["candidates"]) {
      c["action"]="import";
      for(auto& e:c["entries"]) if(e["decision"]=="ask") e["decision"]="include";
    }
  }
  am::import::QueuedRun enqueue() {
    std::ofstream(plan_file,std::ios::binary)<<am::import::serialize_plan(plan);
    return take(am::import::enqueue_run(*catalog,plan_file));
  }
  am::import::PlanJson execute(const am::import::QueuedRun& q,am::import::RunHooks hooks={},int retries=0) {
    am::jobs::HandlerRegistry registry;
    if(auto r=am::import::register_import_jobs(registry,*catalog,"synthetic-test",std::move(hooks));!r) throw std::runtime_error(am::to_log_string(r.error()));
    am::jobs::ExecutorOptions options; options.auto_retries=retries;
    am::jobs::ResourceManager resources(options.limits);
    am::jobs::Executor executor(catalog->job_store(),resources,registry,options);
    take(executor.run_until_idle());
    return take(am::import::run_summary(*catalog,q))["candidates"][0];
  }
  am::repository::AssetRef ref(const am::import::PlanJson& row) {return {catalog->library().config().library_id,row.at("asset_id")};}
  am::import::PlanJson manifest(const am::import::PlanJson& row) {
    const auto snapshot=take(catalog->library().assets().snapshot(ref(row)));
    return am::import::PlanJson::parse(snapshot.manifest().known().dump());
  }
  std::multiset<std::string> payloads(const am::import::PlanJson& row) {
    const auto snapshot=take(catalog->library().assets().snapshot(ref(row)));
    zip::ReadBudget budget(10000000); std::multiset<std::string> result;
    for(const auto& e:snapshot.archive().entries()) if(e.raw_name.starts_with("content/")) {
      auto stream=take(snapshot.archive().open_entry(e.index,budget,true)); std::string bytes; std::array<std::byte,65536> block{};
      for(;;) {const auto n=take(stream.read(block)); if(!n) break; bytes.append(reinterpret_cast<const char*>(block.data()),n);}
      result.insert(std::move(bytes));
    }
    return result;
  }
  void clean(bool empty=false) {
    const auto tmp=library/".am/.am-tmp";
    // T-032: the shared parent of temporary areas may remain, but it must be empty.
    if(fs::exists(tmp/"import")) {EXPECT_TRUE(fs::is_empty(tmp/"import"));}
    if(fs::exists(tmp)) {for(const auto& item:fs::directory_iterator(tmp)) {EXPECT_EQ(item.path().filename(),"import");}}
    if(empty) {
      EXPECT_TRUE(take(catalog->indexer().list()).empty());
      EXPECT_TRUE(take(take(am::db::StateJournal::open(library))->list()).empty());
    }
    am::catalog::LibraryVerifyOptions options; options.level=am::catalog::LibraryVerifyLevel::full;
    const auto report=take(catalog->verify(options)); EXPECT_EQ(report.corrupt,0u); EXPECT_EQ(report.unreadable,0u); EXPECT_FALSE(report.database_failed);
  }
};
}

namespace {
std::vector<fs::path> archive_fixture(std::string_view name) {
  std::ifstream in(fs::path(AM_ARCHIVE_FIXTURES)/"cases.json");
  auto data=nlohmann::json::parse(in);
  for(const auto index:{"cases-t043.json","cases-t044.json"}) {
    std::ifstream extra(fs::path(AM_ARCHIVE_FIXTURES)/index);
    for(const auto& item:nlohmann::json::parse(extra).at("cases").get<nlohmann::json::array_t>())data["cases"].push_back(item);
  }
  for(const auto& item:data.at("cases"))if(item.at("name").get<std::string>()==name) {
    std::vector<fs::path> paths;for(const auto& path:item.at("volumes"))paths.push_back(fs::path(AM_ARCHIVE_FIXTURES)/path.get<std::string>());return paths;
  }
  throw std::runtime_error("Archive fixture missing");
}
}
TEST_F(ImportArchiveRun, Rar5AndSevenZipImportAllVerifiedFilesAndLeaveNoTemporaryFiles) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  for(const auto name:{"rar5","7z"}) {
    const auto target=source/(std::string(name)+".zip");fs::copy_file(archive_fixture(std::string_view(name)=="7z"?"7z-solid":name).front(),target);
    scan(target);ASSERT_EQ(plan.value["version"],6);
    auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
    ASSERT_EQ(plan.value["archives"].size(),1u);EXPECT_EQ(plan.value["archives"][0]["container"],name);
    for(const auto& e:plan.value["archive_entries"]) {EXPECT_FALSE(e.contains("path_raw"));EXPECT_FALSE(e.contains("method"));EXPECT_TRUE(e.contains("method_name"));}
    include();const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
    const auto m=manifest(row);EXPECT_EQ(m["inputs"][0]["objects"][0]["container"],name);
    for (const auto& f : m["files"]) {
      ASSERT_TRUE(f.contains("type")) << f.dump();
      EXPECT_EQ(f["type"]["by"], "extension");
      EXPECT_EQ(f["type"]["id"], f["storage_path"].get<std::string>().ends_with(".txt") ? "txt" : "stl");
    }
    EXPECT_FALSE(payloads(row).empty());clean();
  }
}
TEST_F(ImportArchiveRun, VolumeHeadersConfirmSetsAndManifestContainsUsedVolumeHashes) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  for(const auto& part:archive_fixture("7z-split"))fs::copy_file(part,source/part.filename());
  scan(source);auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  ASSERT_EQ(plan.value["archives"].size(),1u);const auto& a=plan.value["archives"][0];EXPECT_EQ(a["container"],"7z");EXPECT_TRUE(a.contains("volume_set"));
  EXPECT_TRUE(plan.value["candidates"][0]["volume_sets"][0]["confirmed"]);
  include();const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
  const auto m=manifest(row);const auto& object=m["inputs"][0]["objects"].back();EXPECT_EQ(object["kind"],"multivolume_archive");EXPECT_EQ(object["name"],plan.value["candidates"][0]["volume_sets"][0]["base"]);
  EXPECT_FALSE(object.contains("sha256"));EXPECT_FALSE(object.contains("size_bytes"));
  ASSERT_GT(object["volumes"].size(),1u);std::size_t index=0;
  for(const auto& v:object["volumes"]) {EXPECT_EQ(v["index"],index++);EXPECT_EQ(v["sha256"].get<std::string>().size(),64u);}
  clean();
}
TEST_F(ImportArchiveRun, TelegramCopySuffixPartitionsReuseEachOpeningAndImportExactPayloads) {
  RecordProperty("req","SC-6|SC-13|ADR-0040");
  struct Case {const char* name;std::size_t opens,sets,archives;bool failed;};
  for(const auto& c:std::vector<Case>{{"t044-copy-set",1,1,1,false},{"t044-copy-duplicates",2,0,2,false},
      {"t044-copy-mixed",2,1,2,false},{"t044-copy-gap",1,1,1,true},
      {"t044-copy-two-sets",2,2,2,false},{"t044-copy-zip",0,0,2,false}}) {
    SCOPED_TRACE(c.name);
    // Each partition fixture is an independent import, without matches from previous fixtures.
    catalog.reset();library=work/(std::string("library-")+c.name);
    take(am::library::Library::init(library));
    am::library::OpenOptions opening;opening.application_version="test";opening.capabilities.emplace();
    opening.capabilities->mode=am::repository::StorageMode::full;
    opening.capabilities->filesystem="synthetic unit-test capabilities";
    catalog.emplace(take(am::catalog::Catalog::open(library,opening)));
    const auto folder=source/c.name;fs::create_directories(folder);
    for(const auto& path:archive_fixture(c.name))fs::copy_file(path,folder/path.filename());
    am::import::ScanRequest request;request.roots={folder};request.library=library;
    request.profile=take(am::application::load_import_profile("telegram"));
    std::size_t opens=0;request.hooks.on_archive_open=[&](const auto&){++opens;};
    plan=take(am::import::scan(request));
    EXPECT_EQ(opens,c.opens);
    auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
    ASSERT_EQ(plan.value["candidates"].size(),1u);
    const auto& candidate=plan.value["candidates"][0];
    EXPECT_EQ(candidate["volume_sets"].size(),c.sets);EXPECT_EQ(plan.value["archives"].size(),c.archives);
    EXPECT_EQ(candidate["action"],c.failed?"ask":"import")<<candidate.dump();
    for(const auto& set:candidate["volume_sets"]) {EXPECT_EQ(set["confirmed"],!c.failed);EXPECT_TRUE(set["missing_indices"].empty());}
    EXPECT_EQ(plan.value["scan"]["completeness"],c.failed?"incomplete":"complete");
    if(c.failed) {
      EXPECT_EQ(plan.value["archives"][0]["problem"]["code"],"volume_missing");
      EXPECT_NE(std::find(candidate["reasons"].begin(),candidate["reasons"].end(),"volume_set_incomplete"),candidate["reasons"].end());
      continue;
    }
    if(c.archives>c.sets) { EXPECT_NE(std::find(candidate["reasons"].begin(),candidate["reasons"].end(),"volume_hint_rejected"),candidate["reasons"].end()); }
    const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
    const auto m=manifest(row);
    std::multiset<std::pair<std::uint64_t,std::string>> expected,actual;
    std::ifstream index(fs::path(AM_ARCHIVE_FIXTURES)/"cases-t044.json");
    for(const auto& item:nlohmann::json::parse(index).at("cases").get<nlohmann::json::array_t>())if(item["name"]==c.name)
      for(const auto& file:item["files"])for(unsigned copy=0;copy<(std::string_view(c.name)=="t044-copy-zip"?2u:1u);++copy)
        expected.emplace(file["size"].get<std::uint64_t>(),file["sha256"].get<std::string>());
    for(const auto& file:m["files"])actual.emplace(std::stoull(file["size_bytes"].get<std::string>()),file["sha256"].get<std::string>());
    EXPECT_EQ(actual,expected)<<m.dump();
    std::size_t objects=0,sets=0;
    for(const auto& input:m["inputs"])for(const auto& object:input["objects"]) {
      if(object["kind"]=="archive" || object["kind"]=="multivolume_archive")++objects;
      if(object["kind"]=="multivolume_archive") {
        ++sets;for(const auto& volume:object["volumes"])EXPECT_EQ(volume["sha256"].get<std::string>().size(),64u);
      }
    }
    EXPECT_EQ(objects,c.archives);EXPECT_EQ(sets,c.sets);clean();
    if(c.sets==2 || std::string_view(c.name)=="t044-copy-mixed") {
      std::set<std::string> prefixes;
      for(const auto& file:m["files"]) {
        const fs::path stored=file["storage_path"].get<std::string>();
        prefixes.insert(stored.parent_path().filename().string());
      }
      EXPECT_EQ(prefixes.size(),2u);EXPECT_TRUE(prefixes.contains("X"));
    }
  }
}
TEST_F(ImportArchiveRun, TelegramUnavailableHostRetainsTheEntireCopySuffixHypothesis) {
  RecordProperty("req","SC-6|SC-13|ADR-0040");
  for(const auto& path:archive_fixture("t044-copy-mixed"))fs::copy_file(path,source/path.filename());
  am::import::ScanRequest request;request.roots={source};request.profile=take(am::application::load_import_profile("telegram"));
  request.hooks.archive_host.executable=work/"missing-host.exe";
  std::size_t opens=0;request.hooks.on_archive_open=[&](const auto&){++opens;};
  plan=take(am::import::scan(request));EXPECT_EQ(opens,1u);
  const auto& candidate=plan.value["candidates"][0];ASSERT_EQ(candidate["volume_sets"].size(),1u);
  EXPECT_EQ(candidate["volume_sets"][0]["members"].size(),3u);EXPECT_FALSE(candidate["volume_sets"][0]["confirmed"]);
  EXPECT_EQ(candidate["action"],"ask");ASSERT_EQ(plan.value["archives"].size(),1u);
  EXPECT_EQ(plan.value["archives"][0]["problem"]["message_id"],"am.archive.host_unavailable");
}
TEST_F(ImportArchiveRun, TelegramNumberedCopyReasonDoesNotAskOrMergeTheCopy) {
  RecordProperty("req","SC-6|SC-13|ADR-0029");
  const auto whole=archive_fixture("t044-copy-duplicates");
  fs::copy_file(whole[0],source/"X.part1.rar");fs::copy_file(whole[1],source/"X.part1 (2).rar");
  am::import::ScanRequest request;request.roots={source};request.profile=take(am::application::load_import_profile("telegram"));
  plan=take(am::import::scan(request));ASSERT_EQ(plan.value["candidates"].size(),2u);
  std::size_t copies=0;
  for(const auto& candidate:plan.value["candidates"]) {
    EXPECT_EQ(candidate["action"],"import");EXPECT_TRUE(candidate["volume_sets"].empty());
    if(std::find(candidate["reasons"].begin(),candidate["reasons"].end(),"volume_copy_unmerged")!=candidate["reasons"].end())++copies;
  }
  EXPECT_EQ(copies,1u);ASSERT_EQ(plan.value["archives"].size(),2u);
}
TEST_F(ImportArchiveRun, TelegramForeignSignatureIsNeverPresentedToTheHost) {
  RecordProperty("req","SC-6|SC-13|ADR-0040");
  const auto rar=archive_fixture("t044-copy-duplicates");
  for(const bool zipped:{true,false}) {
    const auto folder=source/(zipped?"zip":"png");fs::create_directories(folder);
    fs::copy_file(rar[0],folder/"X.rar");
    const auto foreign=folder/"X (2).rar";
    if(zipped)fs::copy_file(archive_fixture("t044-copy-zip")[0],foreign);
    else {std::ofstream out(foreign,std::ios::binary);out<<"\x89PNG\r\n\x1a\n";}
    fs::copy_file(rar[1],folder/"X (3).rar");
    am::import::ScanRequest request;request.roots={folder};request.profile=take(am::application::load_import_profile("telegram"));
    std::size_t opens=0;
    request.hooks.on_archive_open=[&](const auto& paths) {
      ++opens;EXPECT_EQ(paths.size(),1u);EXPECT_EQ(std::count(paths.begin(),paths.end(),foreign),0);
    };
    plan=take(am::import::scan(request));EXPECT_EQ(opens,2u);
    ASSERT_EQ(plan.value["candidates"].size(),1u);EXPECT_EQ(plan.value["candidates"][0]["action"],"import");
    EXPECT_TRUE(plan.value["candidates"][0]["volume_sets"].empty());EXPECT_EQ(plan.value["archives"].size(),zipped?3u:2u);
  }
}
TEST_F(ImportArchiveRun, HostUnavailableDefersWithoutChildJobOrAttempt) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"model.rar";fs::copy_file(archive_fixture("rar5").front(),target);scan(target);include();
  const auto q=enqueue();am::import::RunHooks hooks;hooks.archive_host.executable=work/"missing-host.exe";
  const auto row=execute(q,hooks);EXPECT_EQ(row["status"],"deferred");EXPECT_EQ(row["message_id"],"am.import.run.archive_host_unavailable");EXPECT_FALSE(row.contains("job_id"));
  am::contracts::JobFilter filter;filter.parent_id=q.job_id;EXPECT_TRUE(take(catalog->job_store().list(filter)).empty());clean(true);
}

TEST_F(ImportArchiveRun, AllNestedBackendPairsExpandAndPreserveVerifiedBytes) {
  RecordProperty("req","SC-4|SC-10|ADR-0040");
  for(const auto name:{"t043-zip-in-rar5","t043-zip-in-7z","t043-rar5-in-zip","t043-7z-in-zip","t043-rar5-in-7z","t043-7z-in-rar5"}) {
    const auto original=archive_fixture(name).front();const auto target=source/(std::string(name)+original.extension().string());fs::copy_file(original,target);
    am::import::ScanRequest request;request.roots={target};request.library=library;request.profile=take(am::application::load_import_profile());
    std::size_t root_hashes=0;request.hooks.on_archive_hash=[&](const auto& path){if(path==target)++root_hashes;};
    plan=take(am::import::scan(request));
    ASSERT_EQ(plan.value["archives"].size(),2u)<<name<<plan.value.dump();
    auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<name<<am::to_log_string(parsed.error());
    EXPECT_EQ(plan.value["archives"][1]["status"],"listed");
    EXPECT_EQ(plan.value["archives"][1]["access"],"temp");
    EXPECT_EQ(root_hashes,0u)<<"Different sizes must not hash the filesystem ancestor";
    include();const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<name<<row.dump();
    const auto m=manifest(row);const auto& objects=m["inputs"][0]["objects"];ASSERT_EQ(objects.size(),2u)<<m.dump();
    EXPECT_EQ(objects[1]["nested_action"],"extract");EXPECT_TRUE(objects[1].contains("parent_entry_id"));
    for (const auto& file : m["files"])
      if (file.contains("type")) { EXPECT_EQ(file["type"]["by"], "extension"); }
    auto contents=payloads(row);ASSERT_EQ(contents.size(),2u);EXPECT_TRUE(contents.contains("plain bytes"));
    std::string model;for(int i=0;i<4;++i)model+="facet normal 0 0 1\nvertex 1 2 3\n";EXPECT_TRUE(contents.contains(model));clean();
  }
}
TEST_F(ImportArchiveRun, HostNestedPreserveAndExcludeNeverCreateExtractedChildObjects) {
  RecordProperty("req","SC-4|SC-7|ADR-0040");
  for(const auto action:{"preserve","exclude"})for(const auto name:{"t043-zip-in-rar5","t043-zip-in-7z","t043-rar5-in-zip","t043-7z-in-zip","t043-rar5-in-7z","t043-7z-in-rar5"}) {
    const auto original=archive_fixture(name).front();
    const auto target=source/(std::string(name)+original.extension().string());
    fs::copy_file(original,target,fs::copy_options::overwrite_existing);
    am::import::ScanRequest request;request.roots={target};request.library=library;
    request.profile=take(am::application::load_import_profile());request.profile.settings["nested"]["action"]=action;
    plan=take(am::import::scan(request));include();
    const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<name<<action<<row.dump();
    const auto m=manifest(row);ASSERT_EQ(m["inputs"][0]["objects"].size(),2u)<<m.dump();
    const auto& nested=m["inputs"][0]["objects"][1];
    EXPECT_EQ(nested["nested_action"],std::string_view(action)=="preserve"?"preserve":"exclude");
    EXPECT_EQ(m["files"].size(),std::string_view(action)=="preserve"?2u:1u);
    EXPECT_TRUE(payloads(row).contains("plain bytes"));clean();
  }
}

TEST_F(ImportArchiveRun, StoredSevenZipDurableParametersStayConstantForTenAndTenThousandRecords) {
  RecordProperty("req","SC-4|K-5|K-121|ADR-0040");
  std::size_t small=0;
  for(const auto count:{10,10000}) {
    const auto target=source/"records.7z";
    fs::copy_file(archive_fixture("t043-parameters-"+std::to_string(count)).front(),target,fs::copy_options::overwrite_existing);
    scan(target);ASSERT_EQ(plan.value["archive_entries"].size(),static_cast<std::size_t>(count));include();
    const auto q=enqueue();am::import::RunHooks hooks;
    // Stop at storage preflight: durable child parameters already exist, and
    // measuring them does not require writing ten thousand temporary files.
    hooks.archive_space=[](auto)->am::Result<std::uint64_t>{return 0;};
    const auto row=execute(q,hooks);EXPECT_EQ(row["error"]["message_id"],"am.import.archive.insufficient_space");
    am::contracts::JobFilter filter;filter.parent_id=q.job_id;
    const auto children=take(catalog->job_store().list(filter));ASSERT_EQ(children.size(),1u);
    if(count==10)small=children[0].params_json.size();else EXPECT_EQ(children[0].params_json.size(),small);
    clean(true);
  }
}
TEST_F(ImportArchiveRun, ChangedSevenZipRecordListWithTheSameSizeAndMtimeFailsFreshness) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"records.7z";fs::copy_file(archive_fixture("t043-parameters-10").front(),target);
  scan(target);include();const auto original_time=fs::last_write_time(target);
  std::ifstream in(target,std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(in)),{});in.close();
  const auto name=bytes.find(std::string("f\0" "0\0" "0\0" "0\0" "0\0" "0\0",12));ASSERT_NE(name,std::string::npos);
  bytes[name]='g';
  auto read=[&](std::size_t at){std::uint64_t n=0;for(unsigned i=0;i<8;++i)n|=std::uint64_t(static_cast<unsigned char>(bytes[at+i]))<<(i*8);return n;};
  auto put=[&](std::size_t at,std::uint32_t n){for(unsigned i=0;i<4;++i)bytes[at+i]=static_cast<char>(n>>(i*8));};
  const auto offset=static_cast<std::size_t>(read(12)),size=static_cast<std::size_t>(read(20));
  ASSERT_EQ(32+offset+size,bytes.size());
  put(28,static_cast<std::uint32_t>(::crc32(0,reinterpret_cast<const Bytef*>(bytes.data()+32+offset),static_cast<uInt>(size))));
  put(8,static_cast<std::uint32_t>(::crc32(0,reinterpret_cast<const Bytef*>(bytes.data()+12),20)));
  {std::ofstream out(target,std::ios::binary|std::ios::trunc);out<<bytes;}
  fs::last_write_time(target,original_time);
  const auto row=execute(enqueue());EXPECT_EQ(row["status"],"failed");EXPECT_EQ(row["error"]["message_id"],"am.import.source_changed");clean(true);
}

TEST_F(ImportArchiveRun, HostEdgeHonorsTheSharedNestedDepthLimitBeforeMaterialization) {
  RecordProperty("req","SC-4|SC-7|ADR-0040");
  std::ifstream in(archive_fixture("t043-rar5-in-zip").front(),std::ios::binary);
  zip_test::Entry inner;inner.name="inner.zip";inner.data=std::string((std::istreambuf_iterator<char>(in)),{});
  const auto target=fixture({inner});
  am::import::ScanRequest request;request.roots={target};request.library=library;request.profile=take(am::application::load_import_profile());
  request.profile.settings["nested"]["max_depth"]=1;plan=take(am::import::scan(request));
  EXPECT_EQ(plan.value["scan"]["completeness"],"incomplete");
  const auto& hit=plan.value["scan"]["limits_hit"];EXPECT_NE(std::find(hit.begin(),hit.end(),"max_depth"),hit.end());
  bool found=false;
  for(const auto& candidate:plan.value["candidates"])for(const auto& entry:candidate["entries"])
    if(entry.value("explanation_id",std::string{})=="nested_archive_depth_limit") {found=true;EXPECT_EQ(entry["decision"],"ask");}
  EXPECT_TRUE(found);clean(true);
}
TEST_F(ImportArchiveRun, AppleDoubleIsExcludedAndSpecializedContainerIsVerifiedWithoutExpansion) {
  RecordProperty("req","SC-4|SC-10|ADR-0011|ADR-0040");
  for(const auto name:{"t043-appledouble-rar5","t043-specialized-rar5"}) {
    const auto target=source/(std::string(name)+".rar");fs::copy_file(archive_fixture(name).front(),target);
    am::import::ScanRequest request;request.roots={target};request.library=library;request.profile=take(am::application::load_import_profile());plan=take(am::import::scan(request));
    auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
    bool found=false;
    for(const auto& decision:plan.value["candidates"][0]["entries"])if(decision.contains("archive_entry")) {
      const auto id=decision["archive_entry"];
      for(const auto& entry:plan.value["archive_entries"])if(entry["id"]==id && (entry["path"]=="model.3mf" || entry["path"]=="._model.3mf")) {
        found=true;
        if(entry["path"]=="._model.3mf") { EXPECT_EQ(decision["decision"],"exclude"); }
        else {EXPECT_EQ(decision["explanation_id"],"specialized_container_verified");EXPECT_EQ(decision["decision"],"include");}
      }
    }
    EXPECT_TRUE(found);include();const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();clean();
  }
}
TEST_F(ImportArchiveRun, DamagedEntryStrictFailsAndPartialKeepsOnlyVerifiedRecords) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"damaged.rar";fs::copy_file(archive_fixture("rar5-store-damaged").front(),target);
  scan(target);include();auto row=execute(enqueue());ASSERT_EQ(row["status"],"failed")<<row.dump();clean(true);
  plan.value["mode"]="partial";row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
  const auto m=manifest(row);EXPECT_EQ(m["inputs"][0]["completeness"],"incomplete");
  EXPECT_TRUE(std::any_of(m["inputs"][0]["entries"].begin(),m["inputs"][0]["entries"].end(),[](const auto& e){return e["result"]=="failed";}));clean();
}
TEST_F(ImportArchiveRun, EncryptedEntriesAreUnavailableAndHeadersAreUnreadable) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"encrypted.rar";fs::copy_file(archive_fixture("rar5-data-encrypted").front(),target);scan(target);
  EXPECT_GT(plan.value["archives"][0]["encrypted_entries"].get<unsigned>(),0u);
  include();auto row=execute(enqueue());EXPECT_EQ(row["status"],"failed");clean(true);
  plan.value["mode"]="partial";row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();EXPECT_EQ(manifest(row)["inputs"][0]["completeness"],"incomplete");clean();
  const auto headers=source/"headers.rar";fs::copy_file(archive_fixture("rar5-headers-encrypted").front(),headers);scan(headers);
  EXPECT_EQ(plan.value["archives"][0]["status"],"unreadable");EXPECT_EQ(plan.value["archives"][0]["problem"]["code"],"encrypted_headers");
}
TEST_F(ImportArchiveRun, TemporaryQuotaAndFreeSpaceFailBeforeExtractionAndDoNotPublish) {
  RecordProperty("req","SC-4|K-37|NFR-14.4.3");
  const auto target=source/"model.rar";fs::copy_file(archive_fixture("rar5").front(),target);scan(target);include();
  plan.value["profile"]["limits"]["max_temp_bytes"]="1";auto row=execute(enqueue());ASSERT_EQ(row["status"],"failed")<<row.dump();
  EXPECT_EQ(row["problem"]["limit"],"max_temp_bytes");EXPECT_EQ(row["error"]["code"],"am.unsupported");clean(true);
  plan.value["profile"]["limits"]["max_temp_bytes"]="10000000";am::import::RunHooks hooks;std::size_t reads=0;
  hooks.archive_space=[](const auto&)->am::Result<std::uint64_t>{return 0;};hooks.before_archive_read=[&](auto,auto)->am::Result<void>{++reads;return {};};
  row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"failed");EXPECT_EQ(row["error"]["message_id"],"am.import.archive.insufficient_space");EXPECT_EQ(reads,0u);clean(true);
}

TEST_F(ImportArchiveRun, InvalidUnicodeIsOneAskAndLinksNeverRequestAStream) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"invalid.7z";
  {std::ofstream out(target,std::ios::binary);const std::array<unsigned char,8> magic{'7','z',0xbc,0xaf,0x27,0x1c,0,4};out.write(reinterpret_cast<const char*>(magic.data()),magic.size());}
  const auto fake=work/("invalid-path"+fs::path(AM_ARCHIVE_FAKE_PATH).extension().string());fs::copy_file(AM_ARCHIVE_FAKE_PATH,fake);
  am::import::ScanRequest request;request.roots={target};request.profile=take(am::application::load_import_profile());request.hooks.archive_host.executable=fake;
  std::size_t reads=0;request.hooks.on_archive_read=[&](auto,auto){++reads;};plan=take(am::import::scan(request));
  auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  ASSERT_EQ(plan.value["archive_entries"].size(),2u);EXPECT_EQ(plan.value["archive_entries"][0]["problem"]["code"],"name_invalid_unicode");
  const auto& decisions=plan.value["candidates"][0]["entries"];EXPECT_EQ(decisions[1]["decision"],"ask");EXPECT_EQ(decisions[2]["decision"],"skip");EXPECT_EQ(reads,0u);clean(true);
}
TEST_F(ImportArchiveRun, AllocationFailureUsesResourceStateAndCancellationLeavesNoAssetOrTemporaryFile) {
  RecordProperty("req","SC-4|K-37|NFR-14.4.3");
  const auto target=source/"model.rar";fs::copy_file(archive_fixture("rar5").front(),target);scan(target);include();
  am::import::RunHooks hooks;hooks.before_archive_read=[](auto,auto)->am::Result<void>{throw std::bad_alloc();};
  const auto q=enqueue();const auto row=execute(q,hooks);EXPECT_EQ(row["status"],"failed");
  am::contracts::JobFilter filter;filter.parent_id=q.job_id;const auto children=take(catalog->job_store().list(filter));ASSERT_EQ(children.size(),1u);EXPECT_EQ(children[0].state,am::contracts::JobState::resource_error);clean(true);
  plan.value["created_at"]="2026-12-03T11:00:00.000Z";
  hooks.before_archive_read=[](auto,auto)->am::Result<void>{return am::Error::make(am::Errc::cancelled,"Injected cancellation").id("am.archive.cancelled");};
  const auto cancelled=execute(enqueue(),hooks);EXPECT_NE(cancelled["status"],"created");clean(true);
}
namespace {
class ImportArchiveReal : public ImportArchiveRun {
 protected:
  void registered(std::string_view id,bool import) {
    RecordProperty("req","ADR-0040|SC-4|K-32|K-37|K-38");
    std::ifstream in(AM_ARCHIVE_REAL_REGISTRY);const auto registry=nlohmann::json::parse(in);
    const auto at=std::find_if(registry["entries"].begin(),registry["entries"].end(),[&](const auto& e){return e["id"].template get<std::string>()==id;});
    ASSERT_NE(at,registry["entries"].end());const auto& entry=*at;
    auto root=registry["roots"][entry["root"].get<std::string>()].get<std::string>();
#ifndef _WIN32
    if(root.starts_with("D:/"))root="/mnt/d/"+root.substr(3);
#endif
    const auto base=fs::path(std::u8string(root.begin(),root.end()));
    if(!fs::is_directory(base))GTEST_SKIP()<<"Registered real collection is unavailable; originals are not copied";
    am::import::ScanRequest request;request.profile=take(am::application::load_import_profile());request.single_candidate=true;
    std::vector<fs::file_time_type> times;
    for(const auto& volume:entry["volumes"]) {
      const auto text=volume["path"].get<std::string>();const auto path=base/fs::path(std::u8string(text.begin(),text.end()));
      if(!fs::exists(path))GTEST_SKIP()<<"Registered real volume is unavailable; originals are not copied";
      if(fs::file_size(path)!=volume["size_bytes"].get<std::uint64_t>())GTEST_SKIP()<<"Registered real source size changed";
      if(take(am::archive::hash_archive_file(path))!=volume["sha256"].get<std::string>())GTEST_SKIP()<<"Registered real source SHA changed";
      request.roots.push_back(path);times.push_back(fs::last_write_time(path));
    }
    if(import)request.library=library;
    std::uint64_t scan_temporary=0;request.hooks.on_archive_temporary=[&](auto bytes){scan_temporary=std::max(scan_temporary,bytes);};
    const auto start=std::chrono::steady_clock::now();plan=take(am::import::scan(request));
    RecordProperty("scan_temporary_peak_bytes",std::to_string(scan_temporary));
    RecordProperty("scan_ms",std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count()));
    const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
    ASSERT_FALSE(plan.value["archives"].empty());EXPECT_EQ(plan.value["archives"][0]["status"],"listed");EXPECT_EQ(plan.value["archives"][0]["entry_count"],entry["expected"]["entries"]);
    if(request.roots.size()>1) {EXPECT_TRUE(plan.value["candidates"][0]["volume_sets"][0]["confirmed"]);}
    if(import) {
      include();am::import::RunHooks hooks;std::uint64_t temporary=0;
      hooks.on_archive_temporary=[&](auto bytes){temporary=std::max(temporary,bytes);};
      const auto begin=std::chrono::steady_clock::now();const auto row=execute(enqueue(),hooks);ASSERT_EQ(row["status"],"created")<<row.dump();
      RecordProperty("run_ms",std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-begin).count()));
      RecordProperty("temporary_peak_bytes",std::to_string(temporary));clean();
    }
    for(std::size_t i=0;i<times.size();++i)EXPECT_EQ(fs::last_write_time(request.roots[i]),times[i]);
  }
};
}
TEST_F(ImportArchiveReal, Rar5ElevenVolumesScan) {registered("s1-rar5-eleven-volumes",false);}
TEST_F(ImportArchiveReal, SevenZipSplitScan) {registered("s1-sevenzip-split",false);}
TEST_F(ImportArchiveReal, Rar4ScanAndImport) {registered("s1-rar4",true);}
TEST_F(ImportArchiveReal, Rar5ZipTailScanAndImport) {registered("s1-rar5-zip-tail",true);}

TEST_F(ImportArchiveRun, NumericNamesWithoutSignatureStayCompleteAndZipSignatureIsUnsupported) {
  RecordProperty("req","SC-4|SC-6|ADR-0011|ADR-0040");
  const auto text=source/"text";fs::create_directory(text);
  {std::ofstream(text/"set.001")<<"ordinary text";std::ofstream(text/"set.002")<<"ordinary text";}
  scan(text);EXPECT_EQ(plan.value["scan"]["completeness"],"complete");EXPECT_TRUE(plan.value["archives"].empty());
  EXPECT_FALSE(plan.value["candidates"][0]["volume_sets"][0]["confirmed"]);EXPECT_EQ(execute(enqueue())["message_id"],"am.import.run.unresolved");clean(true);
  const auto zip=source/"zip";fs::create_directory(zip);zip_test::Entry entry;entry.name="x";entry.data="bytes";
  fixture({entry},"zip/set.001");{std::ofstream(zip/"set.002")<<"trailing part";}
  scan(zip);EXPECT_EQ(plan.value["scan"]["completeness"],"incomplete");ASSERT_EQ(plan.value["archives"].size(),1u);
  EXPECT_EQ(plan.value["archives"][0]["container"],"zip");EXPECT_EQ(plan.value["archives"][0]["problem"]["code"],"volume_set_unsupported");
  const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  include();const auto row=execute(enqueue());EXPECT_EQ(row["status"],"failed");EXPECT_EQ(row["error"]["message_id"],"am.import.run.archive_unreadable");clean(true);
}
TEST_F(ImportArchiveRun, UnusedTrailingVolumeIsReportedOmittedAndNotRecheckedAfterCommit) {
  RecordProperty("req","SC-4|SC-6|ADR-0040");
  const auto parts=archive_fixture("7z-split");for(const auto& part:parts)fs::copy_file(part,source/part.filename());
  auto unused=source/"set.7z.004";ASSERT_EQ(parts.size(),3u);{std::ofstream(unused)<<"not an archive part";}
  scan(source);const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  ASSERT_EQ(plan.value["archives"][0]["volumes"].size(),4u);EXPECT_FALSE(plan.value["archives"][0]["volumes"][3]["used"]);
  EXPECT_TRUE(std::find(plan.value["candidates"][0]["warnings"].begin(),plan.value["candidates"][0]["warnings"].end(),nlohmann::json("volume_unused"))!=plan.value["candidates"][0]["warnings"].end());
  include();am::import::RunHooks hooks;hooks.after_created=[&](auto)->am::Result<void>{std::ofstream(unused,std::ios::app)<<"changed";return {};};
  const auto row=execute(enqueue(),hooks);ASSERT_EQ(row["status"],"created")<<row.dump();ASSERT_EQ(row["warnings"].size(),1u);EXPECT_EQ(row["warnings"][0]["code"],"volume_unused");const auto m=manifest(row);
  const auto& volumes=m["inputs"][0]["objects"].back()["volumes"];ASSERT_EQ(volumes.size(),3u);for(const auto& v:volumes)EXPECT_EQ(v["sha256"].get<std::string>().size(),64u);clean();
}
TEST_F(ImportArchiveRun, UsedSourceStatChangeAfterCommitMovesTheCreatedAssetToTrash) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"model.rar";fs::copy_file(archive_fixture("rar5").front(),target);scan(target);include();
  am::import::RunHooks hooks;hooks.after_created=[&](auto)->am::Result<void>{std::ofstream(target,std::ios::app)<<"changed";return {};};
  const auto row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"failed");EXPECT_TRUE(row["in_trash"]);EXPECT_EQ(row["error"]["message_id"],"am.import.source_changed_during_import");
  EXPECT_TRUE(take(catalog->library().assets().snapshot(ref(row),true)).in_trash());clean();
}

TEST_F(ImportArchiveRun, FirstVolumeCopyInsideItsMultivolumeParentIsNotACycleAndNeverHashesTheParent) {
  RecordProperty("req","SC-4|SC-6|ADR-0040");
  for(const auto& part:archive_fixture("t043-first-volume-in-rar5"))fs::copy_file(part,source/part.filename());
  am::import::ScanRequest request;request.roots={source};request.library=library;request.profile=take(am::application::load_import_profile());
  std::size_t hashes=0;request.hooks.on_archive_hash=[&](auto){++hashes;};plan=take(am::import::scan(request));
  const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  ASSERT_EQ(plan.value["archives"].size(),2u)<<plan.value.dump();EXPECT_EQ(plan.value["archives"][0]["status"],"listed");
  EXPECT_EQ(plan.value["archives"][1]["status"],"unreadable");EXPECT_EQ(plan.value["archives"][1]["problem"]["code"],"volume_missing");
  EXPECT_EQ(hashes,0u);
  bool found=false;for(const auto& d:plan.value["candidates"][0]["entries"])if(d.value("explanation_id",std::string{})=="nested_volume_set_unsupported") {found=true;EXPECT_EQ(d["decision"],"ask");}
  EXPECT_TRUE(found);clean(true);
}

TEST_F(ImportArchiveRun, ExhaustedSampleBudgetKeepsTheDirectoryListedAndDetectionAbsent) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"sample.rar";fs::copy_file(archive_fixture("t043-appledouble-rar5").front(),target);
  am::import::ScanRequest request;request.roots={target};request.profile=take(am::application::load_import_profile());request.profile.settings["limits"]["max_unpacked_bytes"]=1;
  plan=take(am::import::scan(request));ASSERT_EQ(plan.value["archives"].size(),1u);EXPECT_EQ(plan.value["archives"][0]["status"],"listed");
  EXPECT_EQ(plan.value["scan"]["completeness"],"incomplete");EXPECT_TRUE(std::find(plan.value["scan"]["limits_hit"].begin(),plan.value["scan"]["limits_hit"].end(),nlohmann::json("max_unpacked_bytes"))!=plan.value["scan"]["limits_hit"].end());
  for(const auto& entry:plan.value["archive_entries"])EXPECT_FALSE(entry.contains("detected"));
  const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());clean(true);
}

TEST_F(ImportArchiveRun, WrongExtensionsEmptyArchivesAndDirectoryOnlyArchivesAreListedBySignature) {
  RecordProperty("req","SC-4|K-37|ADR-0011|ADR-0040");
  for(const auto name:{"rar5-wrong-extension","7z-wrong-extension","7z-empty","7z-directories"}) {
    const auto target=source/(std::string(name)+".zip");fs::copy_file(archive_fixture(name).front(),target);scan(target);
    auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<name<<am::to_log_string(parsed.error());
    ASSERT_EQ(plan.value["archives"].size(),1u);EXPECT_EQ(plan.value["archives"][0]["status"],"listed");
    EXPECT_EQ(plan.value["archives"][0]["container"],std::string_view(name).starts_with("rar5")?"rar5":"7z");
    if(std::string_view(name)=="7z-empty") {EXPECT_TRUE(plan.value["archive_entries"].empty());}
    include();const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<name<<row.dump();clean();
  }
}
TEST_F(ImportArchiveRun, VolumeSourceReferencesAndRecordMethodsAreValidatedBeforeEnqueue) {
  RecordProperty("req","SC-4|SC-6|ADR-0040");
  for(const auto& part:archive_fixture("7z-split"))fs::copy_file(part,source/part.filename());
  scan(source);
  auto reject=[&](const auto& bad,std::string_view prefix){auto result=am::import::parse_plan_view(bad.dump());ASSERT_FALSE(result);EXPECT_EQ(result.error().message_id,"am.import.plan_invalid");EXPECT_TRUE(result.error().ctx.detail.starts_with(prefix))<<result.error().ctx.detail;};
  auto bad=plan.value;bad["archives"][0]["volume_set"]="missing";reject(bad,"/archives/0/volume_set");
  bad=plan.value;bad["archives"][0]["volumes"][1]["index"]=0;reject(bad,"/archives/0/volumes/1/index");
  bad=plan.value;bad["archives"][0]["volumes"][1]["node"]="missing";reject(bad,"/archives/0/volumes/1/node");
  bad=plan.value;bad["archive_entries"][0]["method"]=0;reject(bad,"/archive_entries/0");
  bad=plan.value;bad["archives"][0].erase("container");reject(bad,"/archives/0");
  const auto before=take(catalog->job_store().list({}));EXPECT_TRUE(before.empty());clean(true);
}
TEST_F(ImportArchiveRun, TemporaryContentChangedBeforePackingFailsItsExpectedSha) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"model.rar";fs::copy_file(archive_fixture("rar5").front(),target);scan(target);include();
  am::import::RunHooks hooks;hooks.before_attempt=[&](auto& request){for(auto& add:request.files)for(auto& file:add.files)if(fs::file_size(file.source)>0) {
    EXPECT_TRUE(file.expected_sha256);std::fstream out(file.source,std::ios::binary|std::ios::in|std::ios::out);char byte=0;out.read(&byte,1);byte^=1;out.seekp(0);out.write(&byte,1);return;
  }};
  const auto row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"failed");EXPECT_EQ(row["error"]["message_id"],"am.import.source_changed");clean(true);
}
TEST_F(ImportArchiveRun, SevenZipSolidDecoderFailureStrictFailsAndPartialRecordsAllFailures) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"damaged.7z";fs::copy_file(archive_fixture("7z-damaged").front(),target);
  scan(target);include();auto row=execute(enqueue());ASSERT_EQ(row["status"],"failed")<<row.dump();clean(true);
  plan.value["mode"]="partial";row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
  const auto m=manifest(row);EXPECT_EQ(m["inputs"][0]["completeness"],"incomplete");
  EXPECT_TRUE(std::any_of(m["inputs"][0]["entries"].begin(),m["inputs"][0]["entries"].end(),[](const auto& e){return e["result"]=="failed";}));clean();
}

TEST_F(ImportArchiveRun, EqualSizedMiddleSevenZipPartsExposeTheHeaderOnlyScanBoundary) {
  RecordProperty("req","SC-4|SC-6|K-37|ADR-0040");
  std::ifstream in(archive_fixture("7z-solid").front(),std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(in)),{});
  std::vector<std::string> parts;
  for(std::size_t offset=0;offset<bytes.size();offset+=4096)parts.push_back(bytes.substr(offset,4096));
  ASSERT_EQ(parts.size(),6u);ASSERT_EQ(parts[1].size(),parts[2].size());
  std::swap(parts[1],parts[2]);
  for(std::size_t i=0;i<parts.size();++i) {
    std::ofstream out(source/("set.7z.00"+std::to_string(i+1)),std::ios::binary);out<<parts[i];
  }
  scan(source);
  // Known limitation (V-9): intact headers cannot detect reordered middle data.
  ASSERT_EQ(plan.value["archives"][0]["status"],"listed");
  EXPECT_TRUE(plan.value["candidates"][0]["volume_sets"][0]["confirmed"]);
  include();auto row=execute(enqueue());ASSERT_EQ(row["status"],"failed")<<row.dump();clean(true);
  plan.value["mode"]="partial";row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
  const auto m=manifest(row);EXPECT_EQ(m["inputs"][0]["completeness"],"incomplete");
  bool failed=false;
  for(const auto& entry:m["inputs"][0]["entries"])if(entry["result"]=="failed") {
    failed=true;EXPECT_TRUE(entry["problem"]["message_id"]=="am.archive.entry_corrupt" ||
      entry["problem"]["message_id"]=="am.archive.entry_truncated");
  }
  EXPECT_TRUE(failed);clean();
}

TEST_F(ImportArchiveRun, VolumeCrcFailureAlsoRejectsNonemptyEntriesWithoutTheirOwnCrc) {
  RecordProperty("req","SC-4|SC-6|K-37|ADR-0040");
  {std::ofstream out(source/"set.7z.001",std::ios::binary);out<<std::string("7z\xbc\xaf\x27\x1c\0\4",8);}
  {std::ofstream(source/"set.7z.002",std::ios::binary)<<"12345678";}
  const auto fake=work/("volume-crc"+fs::path(AM_ARCHIVE_FAKE_PATH).extension().string());
  fs::copy_file(AM_ARCHIVE_FAKE_PATH,fake);
  am::import::ScanRequest request;request.roots={source};request.profile=take(am::application::load_import_profile());
  request.hooks.archive_host.executable=fake;plan=take(am::import::scan(request));
  ASSERT_EQ(plan.value["archives"][0]["status"],"listed");include();
  am::import::RunHooks hooks;hooks.archive_host=request.hooks.archive_host;
  auto row=execute(enqueue(),hooks);ASSERT_EQ(row["status"],"failed")<<row.dump();clean(true);
  plan.value["mode"]="partial";row=execute(enqueue(),hooks);ASSERT_EQ(row["status"],"created")<<row.dump();
  const auto m=manifest(row);EXPECT_EQ(m["inputs"][0]["completeness"],"incomplete");
  std::map<std::string,nlohmann::json> entries;
  for(const auto& entry:m["inputs"][0]["entries"])entries.emplace(entry["path"],entry);
  EXPECT_EQ(entries.at("0.bin")["result"],"failed");EXPECT_EQ(entries.at("1.bin")["result"],"failed");
  EXPECT_EQ(entries.at("0.bin")["problem"],entries.at("1.bin")["problem"]);
  EXPECT_EQ(entries.at("2.bin")["result"],"included");EXPECT_EQ(entries.at("3.bin")["result"],"included");
  EXPECT_NE(entries.at("4.bin")["result"],"failed");
  EXPECT_EQ(payloads(row),(std::multiset<std::string>{"CCCC",""}));clean();
}

TEST_F(ImportArchiveRun, ActualHostLimitsArePermanentFailuresWithStructuredResultsInBothModes) {
  RecordProperty("req","SC-4|K-37|NFR-14.4.3");
  const auto normal=source/"normal.rar";fs::copy_file(archive_fixture("rar5").front(),normal);
  const auto ratio=source/"ratio.rar";fs::copy_file(archive_fixture("t043-ratio-rar5").front(),ratio);
  for(const auto mode:{"strict","partial"})for(const auto limit:{"max_entries","max_unpacked_bytes","max_ratio","max_seconds_per_container"}) {
    scan(std::string_view(limit)=="max_ratio"?ratio:normal);include();plan.value["mode"]=mode;
    plan.value["profile"]["limits"][limit]=std::string_view(limit)=="max_ratio"?nlohmann::json(1.0):nlohmann::json("1");
    am::import::RunHooks hooks;std::size_t clocks=0;const auto start=std::chrono::steady_clock::now();
    if(std::string_view(limit)=="max_seconds_per_container")hooks.archive_clock=[&]{return start+std::chrono::seconds(clocks++<2?0:2);};
    const auto q=enqueue();const auto row=execute(q,hooks,3);ASSERT_EQ(row["status"],"failed")<<mode<<limit<<row.dump();
    EXPECT_EQ(row["error"]["code"],"am.unsupported");EXPECT_EQ(row["problem"]["limit"],limit);EXPECT_EQ(row["problem"]["source"],"plan");EXPECT_TRUE(row["problem"].contains("effective_value"));
    am::contracts::JobFilter filter;filter.parent_id=q.job_id;const auto children=take(catalog->job_store().list(filter));ASSERT_EQ(children.size(),1u);EXPECT_EQ(children[0].attempt,1);EXPECT_TRUE(children[0].result_json);EXPECT_EQ(children[0].state,am::contracts::JobState::failed);clean(true);
  }
}

TEST_F(ImportArchiveRun, ScanWithMissingHostIsUnreadableAndRunDefersWithoutAChild) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"model.rar";fs::copy_file(archive_fixture("rar5").front(),target);
  am::import::ScanRequest request;request.roots={target};request.profile=take(am::application::load_import_profile());request.hooks.archive_host.executable=work/"missing-host";
  plan=take(am::import::scan(request));ASSERT_EQ(plan.value["archives"].size(),1u);EXPECT_EQ(plan.value["archives"][0]["status"],"unreadable");EXPECT_EQ(plan.value["archives"][0]["problem"]["code"],"archive_host_unavailable");
  am::import::RunHooks hooks;hooks.archive_host=request.hooks.archive_host;const auto q=enqueue();const auto row=execute(q,hooks);
  EXPECT_EQ(row["status"],"deferred");EXPECT_EQ(row["message_id"],"am.import.run.archive_host_unavailable");am::contracts::JobFilter filter;filter.parent_id=q.job_id;EXPECT_TRUE(take(catalog->job_store().list(filter)).empty());clean(true);
}

TEST_F(ImportArchiveRun, UnsafeDuplicateUnicodePathsOnlyBecomeNumericTemporaryFilesAndSafeDestinations) {
  RecordProperty("req","SC-4|K-37|ADR-0040|ADR-0012");
  const auto target=source/"unsafe.7z";{std::ofstream out(target,std::ios::binary);const std::array<unsigned char,8> magic{'7','z',0xbc,0xaf,0x27,0x1c,0,4};out.write(reinterpret_cast<const char*>(magic.data()),magic.size());}
  const auto fake=work/("unsafe-entries"+fs::path(AM_ARCHIVE_FAKE_PATH).extension().string());fs::copy_file(AM_ARCHIVE_FAKE_PATH,fake);
  am::import::ScanRequest request;request.roots={target};request.profile=take(am::application::load_import_profile());request.hooks.archive_host.executable=fake;plan=take(am::import::scan(request));
  const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  const auto& decisions=plan.value["candidates"][0]["entries"];EXPECT_EQ(decisions[1]["explanation_id"],"unsafe_entry_path");EXPECT_EQ(decisions[2]["explanation_id"],"duplicate_entry_name");EXPECT_EQ(decisions[3]["decision"],"skip");
  include();am::import::RunHooks hooks;hooks.archive_host=request.hooks.archive_host;std::set<std::size_t> reads;
  hooks.before_archive_read=[&](auto,auto index)->am::Result<void>{reads.insert(index);return {};};
  hooks.before_attempt=[&](auto& create){for(const auto& add:create.files)for(const auto& f:add.files) {
    const auto relative=f.source.lexically_relative(library/".am/.am-tmp/import");EXPECT_FALSE(relative.empty());EXPECT_FALSE(relative.is_absolute());for(const auto& component:relative) {EXPECT_NE(component,"..");}EXPECT_TRUE(f.source.filename()=="0.bin" || f.source.filename()=="1.bin");EXPECT_TRUE(f.expected_sha256);EXPECT_FALSE(f.archive_entry);
  }};
  const auto row=execute(enqueue(),hooks);ASSERT_EQ(row["status"],"created")<<row.dump();EXPECT_EQ(reads,(std::set<std::size_t>{0,1}));EXPECT_EQ(payloads(row),(std::multiset<std::string>{"AAAA","BBBB"}));
  const auto m=manifest(row);for(const auto& f:m["files"])EXPECT_EQ(f["storage_path"].get<std::string>().find(".."),std::string::npos);
  for(const auto& e:m["inputs"][0]["entries"]) {EXPECT_FALSE(e.contains("path_raw"));}
  clean();
}

TEST_F(ImportArchiveRun, RealFifoEntryIsKnownSkippedAndNeverRequestsAStream) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"fifo.7z";fs::copy_file(archive_fixture("t043-special-fifo").front(),target);scan(target);
  const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());
  ASSERT_EQ(plan.value["archive_entries"].size(),1u);EXPECT_EQ(plan.value["archive_entries"][0]["kind"],"other");EXPECT_EQ(plan.value["candidates"][0]["entries"][1]["decision"],"skip");EXPECT_EQ(plan.value["scan"]["completeness"],"complete");
  include();am::import::RunHooks hooks;std::size_t reads=0;hooks.before_archive_read=[&](auto,auto)->am::Result<void>{++reads;return {};};
  const auto row=execute(enqueue(),hooks);ASSERT_EQ(row["status"],"created")<<row.dump();EXPECT_EQ(reads,0u);
  const auto m=manifest(row);const auto& entry=m["inputs"][0]["entries"][0];EXPECT_EQ(entry["result"],"not_processed");EXPECT_EQ(entry["problem"]["code"],"special_not_materialized");EXPECT_EQ(m["inputs"][0]["completeness"],"complete");clean();
}

TEST_F(ImportArchiveRun, SelectedVolumeRootsUseOneSetObjectAndNoExtraStoragePrefix) {
  RecordProperty("req","SC-4|SC-6|ADR-0040");
  am::import::ScanRequest request;request.profile=take(am::application::load_import_profile());request.single_candidate=true;
  for(const auto& part:archive_fixture("7z-split")) {const auto target=source/part.filename();fs::copy_file(part,target);request.roots.push_back(target);}
  plan=take(am::import::scan(request));include();const auto row=execute(enqueue());ASSERT_EQ(row["status"],"created")<<row.dump();
  const auto m=manifest(row);ASSERT_EQ(m["inputs"][0]["objects"].size(),1u);EXPECT_EQ(m["inputs"][0]["objects"][0]["kind"],"multivolume_archive");
  const auto prefix="content/"+m["inputs"][0]["id"].get<std::string>()+"/";bool direct=false;
  for(const auto& f:m["files"])if(f["storage_path"]==prefix+"model.stl")direct=true;
  EXPECT_TRUE(direct);clean();
}

TEST_F(ImportArchiveRun, UnreadableHostInputCannotBecomeAnEmptyAssetByExclusionButCandidateSkipWorks) {
  RecordProperty("req","SC-4|K-37|ADR-0040");
  const auto target=source/"broken.rar";{std::ofstream out(target,std::ios::binary);out<<std::string("Rar!\x1a\x07\0",7);}
  scan(target);ASSERT_EQ(plan.value["archives"][0]["status"],"unreadable");
  plan.value["candidates"][0]["action"]="import";plan.value["candidates"][0]["entries"][0]["decision"]="exclude";
  for(const auto mode:{"strict","partial"}) {
    plan.value["mode"]=mode;am::import::RunHooks hooks;std::size_t opens=0;hooks.on_open=[&](auto){++opens;};
    const auto row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"failed");EXPECT_EQ(row["error"]["message_id"],"am.import.run.archive_unreadable");EXPECT_EQ(opens,0u);clean(true);
  }
  plan.value["candidates"][0]["action"]="skip";const auto q=enqueue();const auto row=execute(q);EXPECT_EQ(row["status"],"skipped");
  am::contracts::JobFilter filter;filter.parent_id=q.job_id;EXPECT_TRUE(take(catalog->job_store().list(filter)).empty());clean(true);
}

TEST_F(ImportArchiveRun, UnavailableVolumeIsNotOpenedByTheHostDuringScan) {
  RecordProperty("req","SC-6|K-130|ADR-0040");
  for(const auto& part:archive_fixture("7z-split"))fs::copy_file(part,source/part.filename());
  am::import::ScanRequest request;request.roots={source};request.profile=take(am::application::load_import_profile());
  request.hooks.node_data=[](const auto& path)->am::Result<am::paths::WindowsNodeData> {
    auto actual=am::paths::node_info(path);if(!actual)return actual.error();am::paths::WindowsNodeData raw;
    raw.attributes=actual->kind==am::paths::NodeKind::directory?0x10:0;raw.size=actual->size;raw.mtime_ns=actual->mtime_ns;
    if(path.filename()=="set.7z.002")raw.attributes|=0x400000;
    return raw;
  };
  std::size_t opens=0;request.hooks.on_open=[&](const auto& path,bool writable){EXPECT_FALSE(writable);if(path.filename()=="set.7z.002")++opens;};
  plan=take(am::import::scan(request));ASSERT_EQ(plan.value["archives"].size(),1u);EXPECT_EQ(plan.value["archives"][0]["status"],"unreadable");EXPECT_EQ(plan.value["archives"][0]["problem"]["message_id"],"am.import.cloud_placeholder");EXPECT_EQ(opens,0u);
  const auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());clean(true);
}
TEST_F(ImportArchiveRun, ExplicitImportOfANamingOnlySetNeverStoresItsOpaqueVolumesAsOrdinaryFiles) {
  RecordProperty("req","SC-6|ADR-0011|ADR-0040");
  {std::ofstream(source/"set.001")<<"plain bytes";std::ofstream(source/"set.002")<<"other bytes";}
  scan(source);ASSERT_TRUE(plan.value["archives"].empty());include();const auto q=enqueue();const auto row=execute(q);
  EXPECT_EQ(row["status"],"deferred");EXPECT_EQ(row["message_id"],"am.import.run.volume_set_unsupported");
  am::contracts::JobFilter filter;filter.parent_id=q.job_id;EXPECT_TRUE(take(catalog->job_store().list(filter)).empty());clean(true);
}

TEST_F(ImportArchiveRun, ManualSkipIsOnlyForWhollyUnreadableOrUnconfirmedV4CandidatesAndNeverLaunchesAHost) {
  RecordProperty("req","SC-4|SC-6|ADR-0040");
  auto legacy_v5=[&]{plan.value["version"]=5;plan.value["scan"].erase("matching");};
  const auto broken=source/"broken.rar";{std::ofstream out(broken,std::ios::binary);out<<std::string("Rar!\x1a\x07\0",7);}
  am::import::ScanRequest request;request.roots={broken};request.library=library;request.hash_inputs=true;request.skip_identical=true;request.profile=take(am::application::load_import_profile());
  plan=take(am::import::scan(request));legacy_v5();EXPECT_EQ(plan.value["candidates"][0]["action"],"ask");plan.value["candidates"][0]["action"]="skip";
  auto parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());EXPECT_TRUE(parsed->candidates()[0].manual_skip_allowed);
  const auto fake=work/("launch-marker"+fs::path(AM_ARCHIVE_FAKE_PATH).extension().string());fs::copy_file(AM_ARCHIVE_FAKE_PATH,fake);
  am::import::RunHooks hooks;hooks.archive_host.executable=fake;std::size_t opens=0;hooks.on_open=[&](auto){++opens;};
  auto row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"skipped");EXPECT_EQ(opens,0u);EXPECT_FALSE(fs::exists(work/"launched.marker"));clean(true);
  auto legacy=plan.value;legacy["version"]=3;legacy["archives"]=nlohmann::json::array();legacy["archive_entries"]=nlohmann::json::array();EXPECT_FALSE(am::import::parse_plan_view(legacy.dump()));
  const auto plain=source/"plain.txt";{std::ofstream(plain)<<"readable";}scan(source);legacy_v5();for(auto& c:plan.value["candidates"])c["action"]="skip";EXPECT_FALSE(am::import::parse_plan_view(am::import::serialize_plan(plan)));
  const auto set_root=source/"unconfirmed";fs::create_directory(set_root);{std::ofstream(set_root/"set.001")<<"one";std::ofstream(set_root/"set.002")<<"two";}
  request.roots={set_root};plan=take(am::import::scan(request));legacy_v5();EXPECT_EQ(plan.value["candidates"][0]["action"],"ask");plan.value["candidates"][0]["action"]="skip";
  parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"skipped");EXPECT_EQ(opens,0u);EXPECT_FALSE(fs::exists(work/"launched.marker"));clean(true);
  const auto confirmed=source/"confirmed";fs::create_directory(confirmed);for(const auto& part:archive_fixture("7z-split"))fs::copy_file(part,confirmed/part.filename());
  scan(confirmed);legacy_v5();ASSERT_TRUE(plan.value["candidates"][0]["volume_sets"][0]["confirmed"]);plan.value["candidates"][0]["action"]="skip";EXPECT_FALSE(am::import::parse_plan_view(am::import::serialize_plan(plan)));
  const auto missing=source/"missing";fs::create_directory(missing);for(const auto& part:archive_fixture("7z-split-missing"))fs::copy_file(part,missing/part.filename());
  request.roots={missing};plan=take(am::import::scan(request));legacy_v5();EXPECT_EQ(plan.value["candidates"][0]["action"],"ask");plan.value["candidates"][0]["action"]="skip";
  parsed=am::import::parse_plan_view(am::import::serialize_plan(plan));ASSERT_TRUE(parsed)<<am::to_log_string(parsed.error());row=execute(enqueue(),hooks);EXPECT_EQ(row["status"],"skipped");EXPECT_EQ(opens,0u);EXPECT_FALSE(fs::exists(work/"launched.marker"));clean(true);
}

TEST_F(ImportArchiveRun, V6ManualSkipWithUnresolvedEncodingAndMissingSourceNeverOpensHost) {
  RecordProperty("req","K-33|SC-15");
  zip_test::Entry entry;entry.name=std::string("\xe9")+".stl";entry.flags=0;
  const auto target=fixture({entry});scan(target);
  ASSERT_EQ(plan.value["version"],6);
  ASSERT_TRUE(plan.value["archives"][0].contains("name_encoding"));
  ASSERT_EQ(plan.value["archives"][0]["name_encoding"]["decision"],"ask");
  plan.value["candidates"][0]["action"]="skip";
  const auto parsed=take(am::import::parse_plan_view(am::import::serialize_plan(plan)));
  EXPECT_TRUE(parsed.candidates()[0].manual_skip_allowed);
  fs::remove(target);
  std::size_t opens=0;am::import::RunHooks hooks;hooks.on_open=[&](auto){++opens;};
  hooks.archive_host.executable=work/"must-not-launch";
  const auto row=execute(enqueue(),hooks);
  EXPECT_EQ(row["status"],"skipped");EXPECT_EQ(opens,0u);
}

TEST_F(ImportArchiveRun, RepackedArchiveUsesDistinctCrcSetsAndNeverAutoSkips) {
  RecordProperty("req","K-33|SC-15");
  zip_test::Entry entry;entry.name="original.bin";entry.data="same payload";
  const auto original=fixture({entry},"a.zip");scan(original,true);
  const auto imported=execute(enqueue());ASSERT_EQ(imported["status"],"created");clean();
  entry.name="renamed.bin";
  zip_test::Entry duplicate=entry;duplicate.name="copy.bin";
  const auto repacked=fixture({entry,duplicate},"b.zip");
  am::import::ScanRequest r;r.roots={repacked};r.library=library;r.hash_inputs=r.skip_identical=true;
  r.profile=take(am::application::load_import_profile());
  plan=take(am::import::scan(r));ASSERT_TRUE(am::import::validate_plan(plan));
  ASSERT_EQ(plan.value["candidates"][0]["matches"].size(),1u);
  const auto& evidence=plan.value["candidates"][0]["matches"][0]["evidence"];
  bool has_near=false;
  for(const auto& e:evidence)if(e["method"]=="crc32_size") {
    has_near=true;EXPECT_EQ(e["kind"],"set_near_weak");EXPECT_FALSE(e["exact"].get<bool>());EXPECT_DOUBLE_EQ(e["score"].get<double>(),1);
  }
  EXPECT_TRUE(has_near);EXPECT_EQ(plan.value["candidates"][0]["action"],"ask");
  zip_test::Entry different=entry;different.name="different.bin";different.data="unknown payload";
  fixture({entry,duplicate,different},"b.zip");plan=take(am::import::scan(r));
  bool overlap=false;
  for(const auto& m:plan.value["candidates"][0]["matches"])for(const auto& e:m["evidence"])
    if(e["method"]=="crc32_size") {overlap=true;EXPECT_EQ(e["kind"],"set_overlap_weak");EXPECT_DOUBLE_EQ(e["score"].get<double>(),0.5);}
  EXPECT_TRUE(overlap);
  r.min_crc_overlap=0.6;plan=take(am::import::scan(r));
  for(const auto& m:plan.value["candidates"][0]["matches"])for(const auto& e:m["evidence"])EXPECT_NE(e["method"],"crc32_size");
}


// A3-016: independent copy suffixes must not retain a fleet of live hosts.
static void audit_readers(unsigned count) {
  const auto root=fs::path(test_scratch::directory(AM_IMPORT_SCAN_ROOT))/am::Uuid::v4().to_string();
  for(unsigned i=0;i<count;++i) {
    const auto dir=root/std::to_string(i);
    fs::create_directories(dir);
    for(const auto& path:archive_fixture("t044-copy-duplicates")) fs::copy_file(path,dir/path.filename());
  }
  am::import::ScanRequest r;
  r.roots={root};
  r.profile=take(am::application::load_import_profile("telegram"));
  int live=0,peak=0;
  unsigned opens=0;
  r.hooks.archive_host.on_process_delta=[&](int delta){
    live+=delta;
    peak=std::max(peak,live);
    if(delta>0) ++opens;
  };
  const auto p=take(am::import::scan(r));
  EXPECT_EQ(p.value["scan"]["completeness"],"complete");
  EXPECT_EQ(p.value["archives"].size(),count*2u);
  EXPECT_EQ(opens,count*2u);
  EXPECT_EQ(peak,1);
  EXPECT_EQ(live,0);
  EXPECT_TRUE(am::import::parse_plan_view(am::import::serialize_plan(p)));
}
TEST_F(ImportArchiveRun, AuditBoundsLiveCopySuffixReaders) {
  RecordProperty("req","SC-6|SC-13|ADR-0040");
  audit_readers(2);
}
TEST(ImportAuditPeriodic, CopySuffixReaders) {
  RecordProperty("req","SC-6|SC-13|ADR-0040");
  audit_readers(48);
}
