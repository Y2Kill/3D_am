#pragma once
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
