// Internal process harness. No capabilities or fault switches enter the product CLI.
#include "fault_world.hpp"
#include "fault_import.hpp"
#include "am/application/library_service.hpp"
#include "am/application/job_service.hpp"
#include "am/storage/export/prepare.hpp"
#include "am/storage/fs/publish.hpp"
#include "am/storage/library/backup.hpp"
#include <chrono>
#include <iostream>
#include <random>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace {
using namespace fault_test;
fs::path path(const char* value) {return fs::path(std::u8string(reinterpret_cast<const char8_t*>(value)));}
std::uint64_t process_memory(bool peak=true) {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS counters{};counters.cb=sizeof(counters);
  if(!K32GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof(counters)))throw std::runtime_error("Memory sample failed");
  return peak?counters.PeakWorkingSetSize:counters.WorkingSetSize;
#else
  struct rusage usage{};if(::getrusage(RUSAGE_SELF,&usage))throw std::runtime_error("Memory sample failed");
  if(peak)return static_cast<std::uint64_t>(usage.ru_maxrss)*1024;
  std::ifstream input("/proc/self/status");std::string key;
  while(input>>key){if(key=="VmRSS:"){std::uint64_t kib=0;input>>kib;return kib*1024;}std::string rest;std::getline(input,rest);}
  throw std::runtime_error("Resident memory sample failed");
#endif
}
std::uint64_t peak_memory(){return process_memory();}
// T-056: stage markers print current and peak memory to stderr (MiB) for attribution;
// T-057: and the monotonic time since the first marker (seconds).
void trace_stage(std::string_view stage) {
  static const auto origin=std::chrono::steady_clock::now();
  const auto elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-origin).count();
  std::cerr<<"STAGE "<<stage<<" current="<<process_memory(false)/1048576.0<<" peak="<<process_memory(true)/1048576.0
           <<" elapsed="<<elapsed<<std::endl;
}
std::uint64_t handles() {
#ifdef _WIN32
  DWORD count=0;if(!GetProcessHandleCount(GetCurrentProcess(),&count))throw std::runtime_error("Handle sample failed");return count;
#else
  return static_cast<std::uint64_t>(std::distance(fs::directory_iterator("/proc/self/fd"),fs::directory_iterator()));
#endif
}
void barrier(const fs::path& marker) {
  write(marker,"ready");
  const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(120); // hypothesis: stalled-child guard
  while(!fs::exists(marker.string()+".release")) {
    if(std::chrono::steady_clock::now()>until)std::_Exit(98);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}
}
int main(int argc,char** argv) {
  try {
    if(argc<4)return 2;
    const std::string mode=argv[1];const auto root=path(argv[2]),target=path(argv[3]);
    if(mode=="warm") {
      auto catalog=take(am::catalog::Catalog::open(root,writable()));
      std::cout<<Json{{"opened",true}}.dump()<<'\n';return 0;
    }
    if(mode=="measure-epoch") {
      fs::create_directories(target);auto library=take(am::library::Library::open(root,writable()));
      const auto baseline=handles();am::repository::BackupEpochOptions capture;
      capture.max_sources=(std::numeric_limits<std::size_t>::max)();
      std::optional<am::repository::BackupEpoch> epoch(take(library.assets().begin_backup_epoch(capture)));
      const auto capture_ns=epoch->pause_nanoseconds();const auto held=handles();std::uint64_t source_bytes=0;
      for(const auto& source:epoch->sources())if(source.source)source_bytes+=source.source->size();
      take(am::library::backup_database_epoch(library.database(am::library::DatabaseKind::userdata),target/"userdata.sqlite"));
      epoch->release();
      Json sample{{"sources",epoch->sources().size()},{"retained_sources",epoch->retained_sources()},{"fallback",epoch->fallback()},
        {"source_bytes",source_bytes},{"capture_pause_ns",capture_ns},{"pause_ns",epoch->pause_nanoseconds()},
        {"baseline_handles",baseline},{"held_handles",held},{"peak_bytes",peak_memory()}};
      epoch.reset();sample["released_handles"]=handles();sample["resident_after_bytes"]=process_memory(false);
      sample["filesystem"]=take(am::repository::detect_storage_capabilities(root)).filesystem;
      const auto media=am::repository::detect_media(root).kind;
      sample["media"]=media==am::repository::MediaKind::ssd?"ssd":media==am::repository::MediaKind::hdd?"hdd":
        media==am::repository::MediaKind::removable?"removable":media==am::repository::MediaKind::network?"network":"unknown";
      std::cout<<sample.dump()<<'\n';return 0;
    }
    if(mode=="measure-userdata"||mode=="measure-assets") {
      const auto start=std::chrono::steady_clock::now();
      am::Result<am::application::AssetOutcome> measured=am::Error::make(am::Errc::internal,"Missing measurement");
      if(mode=="measure-userdata") {
        am::backup::RestoreUserdataOptions o;o.storage=writable();o.on_conflict="backup";o.yes=true;o.hooks.stage=trace_stage;
        measured=am::application::restore_backup_userdata(root,target,o);
      }else {
        am::backup::RestoreAssetsOptions o;o.storage=writable();o.on_conflict="replace";o.yes=true;o.all=true;o.with_userdata=true;o.hooks.stage=trace_stage;
        measured=am::application::restore_backup_assets(root,target,o);
      }
      const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
      trace_stage("facade.returned");
      if(!measured){std::cout<<Json{{"seconds",seconds},{"peak_bytes",peak_memory()},{"message_id",measured.error().message_id}}.dump()<<'\n';return 4;}
      Json result{{"seconds",seconds},{"peak_bytes",peak_memory()},{"exit_code",static_cast<int>(measured->status)}};
      if(measured->value.contains("userdata")) {
        const auto& user=measured->value["userdata"];
        for(const auto key:{"inserted","updated","committed","tables"})if(user.contains(key))result[key]=user[key];
      }
      if(measured->value.contains("assets"))result["assets"]=measured->value["assets"].size();
      if(measured->value.contains("error"))result["error"]=measured->value["error"];
      measured->value=Json::object();measured->diagnostics.clear();result["resident_after_bytes"]=process_memory(false);
      std::cout<<result.dump()<<'\n';return static_cast<int>(measured->status);
    }
    if(mode=="probe") {
      const auto result=am::backup::probe_directory_publication(root);
      if(result){std::cout<<Json{{"supported",true}}.dump()<<'\n';return 0;}
      const auto& error=result.error();
      auto encoded=take(am::application::error_json(error));
      if(error.cause)encoded["cause"]=take(am::application::error_json(*error.cause));
      std::cout<<Json{{"supported",false},{"error",encoded}}.dump()<<'\n';
      return error.code==am::Errc::unsupported && error.message_id=="am.backup.target_unsupported" ? 0 : 4;
    }
    if(mode=="seed") {
      take(am::library::Library::init(root));
      auto catalog=take(am::catalog::Catalog::open(root,writable()));
      Json fixture;import_fixture(catalog,root.parent_path(),"import_folder",fixture);const auto imported=import_result(catalog,fixture);
      std::mt19937 random(38);std::string data(1024*1024,'\0');for(auto& byte:data)byte=static_cast<char>(random()&255);
      write(root.parent_path()/"large.bin",data);
      const auto asset=take(catalog.create(request(root.parent_path()/"large.bin"))).change;
      auto user=am::db::Connection::borrow(catalog.library().database(am::library::DatabaseKind::userdata));
      take(user.exec("INSERT INTO collections(coll_id,name,kind,created_at) VALUES('large',hex(zeroblob(262144)),'favorites','2026-11-29T00:00:00Z')"));
      std::cout<<Json{{"library_id",catalog.library().config().library_id},{"asset_id",asset.ref.asset_id},{"import",imported}}.dump()<<'\n';return 0;
    }
    if(mode=="clear") {
      auto catalog=take(am::catalog::Catalog::open(root,writable()));std::vector<am::repository::AssetRef> refs;
      for(const auto& file:fs::recursive_directory_iterator(root/"assets"))if(file.path().extension()==".zip")refs.push_back({catalog.library().config().library_id,file.path().stem().string()});
      for(const auto& ref:refs){take(catalog.trash(ref));take(catalog.purge(ref));}
      std::cout<<Json{{"cleared",refs.size()}}.dump()<<'\n';return 0;
    }
    if(mode=="rebuild") {
      auto catalog=take(am::catalog::Catalog::open(root,writable()));take(catalog.indexer().rebuild());std::cout<<Json{{"rebuilt",true}}.dump()<<'\n';return 0;
    }
    if(mode=="hold") {auto owner=take(am::catalog::Catalog::open(root,writable()));barrier(target);return 0;}
    if(mode=="damage") {
      const auto id=target.string();const auto zip=asset_path(root,id);std::uint64_t offset=0;
      {
        auto o=writable();o.mode=am::library::Mode::read_only;auto library=take(am::library::Library::open(root,o));
        auto snapshot=take(library.assets().snapshot({library.config().library_id,id}));
        const auto& entry=snapshot.archive().entries()[1];offset=entry.data_offset+entry.compressed_size/2;
      }
      auto data=bytes(zip);data.at(static_cast<std::size_t>(offset))^=1;write(zip,data);
      std::cout<<Json{{"damaged",id},{"offset",offset}}.dump()<<'\n';return 0;
    }
    if(mode=="check") {
      auto o=writable();o.mode=am::library::Mode::read_only;auto catalog=take(am::catalog::Catalog::open(root,o));
      am::catalog::LibraryVerifyOptions checking;checking.level=am::catalog::LibraryVerifyLevel::full;const auto report=take(catalog.verify(checking));
      std::cout<<Json{{"corrupt",report.corrupt},{"unreadable",report.unreadable},{"assets",report.total}}.dump()<<'\n';
      return report.corrupt||report.unreadable?1:0;
    }
    if(mode=="export") {
      auto o=writable();o.mode=am::library::Mode::read_only;auto library=take(am::library::Library::open(root,o));
      fs::create_directories(target);Json exports=Json::object();
      for(const auto& entry:fs::recursive_directory_iterator(root/"assets"))if(entry.path().extension()==".zip"){
        const auto id=entry.path().stem().string();auto snapshot=take(library.assets().snapshot({library.config().library_id,id}));
        am::storage::exporting::PrepareOptions preparing;preparing.target_dir=target;
        auto prepared=take(am::storage::exporting::prepare(snapshot,preparing));
        take(am::storage::fs::publish_no_replace(prepared.temporary,target/(id+".zip")));prepared.owned=false;
        exports[id]=prepared.sha256;
      }
      std::cout<<exports.dump()<<'\n';return 0;
    }
    am::backup::CommonOptions common;common.storage=writable();
    if(argc>=6) {
      const std::string point=argv[4];const auto marker=path(argv[5]);
      common.hooks.stage=[point,marker](std::string_view stage){if(stage==point)barrier(marker);};
      common.hooks.point=[point,marker](am::backup::Point current,const fs::path&,std::uint64_t)->am::Result<void>{
        if(point==am::backup::point_name(current))barrier(marker);
        return {};
      };
    }
    am::Result<am::application::AssetOutcome> result=am::Error::make(am::Errc::invalid_argument,"Unknown harness command");
    if(mode=="enqueue") {
      am::backup::BackupOptions o;static_cast<am::backup::CommonOptions&>(o)=common;o.enqueue_only=true;
      result=am::application::backup_library(root,target,o);
    }
    if(mode=="jobs") {
      am::application::JobServiceOptions o;static_cast<am::backup::CommonOptions&>(o.backup)=common;o.auto_retries=0;
      auto service=take(am::application::JobService::open(root,o,writable()));const auto summary=take(service.run());
      Json jobs=Json::array();for(const auto& record:summary.jobs)jobs.push_back({{"job_id",record.job_id},{"state",am::contracts::job_state_name(record.state)}});
      std::cout<<Json{{"processed",summary.processed},{"failed",summary.failed},{"jobs",jobs}}.dump()<<'\n';return summary.failed?1:0;
    }
    if(mode=="backup") {am::backup::BackupOptions o;static_cast<am::backup::CommonOptions&>(o)=common;result=am::application::backup_library(root,target,o);}
    if(mode=="restore") {am::backup::RestoreOptions o;static_cast<am::backup::CommonOptions&>(o)=common;result=am::application::restore_backup(root,target,o);}
    if(mode=="selective") {am::backup::RestoreAssetsOptions o;static_cast<am::backup::CommonOptions&>(o)=common;o.all=true;result=am::application::restore_backup_assets(root,target,o);}
    if(mode=="selective-userdata") {
      am::backup::RestoreAssetsOptions o;static_cast<am::backup::CommonOptions&>(o)=common;
      o.all=true;o.with_userdata=true;result=am::application::restore_backup_assets(root,target,o);
    }
    if(mode=="userdata") {
      am::backup::RestoreUserdataOptions o;static_cast<am::backup::CommonOptions&>(o)=common;
      result=am::application::restore_backup_userdata(root,target,o);
    }
    if(mode=="selective-replace") {am::backup::RestoreAssetsOptions o;static_cast<am::backup::CommonOptions&>(o)=common;o.all=true;o.on_conflict="replace";o.yes=true;result=am::application::restore_backup_assets(root,target,o);}
    if(!result){std::cerr<<am::to_log_string(result.error())<<'\n';return 4;}
    std::cout<<result->value.dump()<<'\n';return static_cast<int>(result->status);
  } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 99;}
  catch(...){return 99;}
}
