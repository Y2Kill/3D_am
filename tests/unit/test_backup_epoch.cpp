#include "../support/repository_callbacks.hpp"
#include <gtest/gtest.h>
#include <atomic>
#include <future>
#include <sqlite3.h>
#include "fault_world.hpp"
#include "am/storage/library/backup.hpp"
#include "am/services/backup/backup.hpp"
#include "am/application/export_service.hpp"
#include "am/application/job_service.hpp"
#include "am/application/import_service.hpp"
#include "am/services/import/run.hpp"
#include <set>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
using namespace fault_test;
using namespace std::chrono_literals;
using am::library::DatabaseKind;
std::string scalar(am::db::Connection& db,std::string_view sql) {
  auto q=take(db.prepare(sql));if(take(q.step())!=am::db::Step::row)throw std::runtime_error("Missing scalar");return take(q.text(0));
}
std::string retained(const am::repository::BackupSource& source) {
  std::string result(static_cast<std::size_t>(source.source->size()),'\0');std::size_t offset=0;
  while(offset<result.size()){const auto n=take(source.source->read_at(offset,std::as_writable_bytes(std::span(result)).subspan(offset)));if(!n)throw std::runtime_error("Retained EOF");offset+=n;}
  take(source.check_identity());return result;
}
am::test::ScopedRepositoryCallbacks repository(World& world,am::repository::RepositoryTestHooks hooks={}) {
  am::repository::RepositoryOptions options;options.library_id=world.asset.ref.library_id;
  options.capabilities=static_cast<am::repository::StorageCapabilities>(*writable().capabilities);options.test_hooks=std::move(hooks);
  return {world.root,std::move(options)};
}
#ifndef _WIN32
// WSL drvfs (9p) answers fstat() of an open descriptor by its current name: after
// a rename-replace it reports the new file's size, after a plain rename ENOENT,
// while pread() still returns the retained bytes. Identity checks therefore fail
// closed there; the positive retained-generation scenario runs on NTFS and ext4.
bool retained_fstat_follows_name(const fs::path& dir) {
  fs::create_directories(dir);const auto name=dir/"probe.bin",next=dir/"probe.next";
  {std::ofstream(name,std::ios::binary)<<"a";std::ofstream(next,std::ios::binary)<<"bb";}
  const int fd=::open(name.c_str(),O_RDONLY|O_CLOEXEC);if(fd==-1)throw std::runtime_error("Probe open failed");
  struct stat info{};fs::rename(name,dir/"probe.old");fs::rename(next,name);
  const bool follows=::fstat(fd,&info)!=0||info.st_size!=1;::close(fd);fs::remove_all(dir);return follows;
}
#endif
TEST(BackupEpoch, RetainedGenerationSurvivesTwoChangesTrashAndPurgeWithoutReopeningItsName) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;
#ifndef _WIN32
  if(retained_fstat_follows_name(world.root/"retained-probe"))GTEST_SKIP()<<"fstat of a retained descriptor follows its name on this filesystem";
#endif
  auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
  const auto original=bytes(world.zip());const auto before=take(catalog.library().assets().snapshot(world.asset.ref));
  auto epoch=take(catalog.library().assets().begin_backup_epoch());ASSERT_FALSE(epoch.fallback());ASSERT_EQ(epoch.sources().size(),1u);
  EXPECT_EQ(epoch.retained_sources(),1u);epoch.release();
  for(std::uint64_t revision=1;revision<=2;++revision) {
    am::repository::ChangeRequest change;change.ref=world.asset.ref;change.expected_rev=revision;
    change.ops.push_back(am::repository::SetMetadata{"asset","title",std::optional<Json>{std::in_place,"After epoch "+std::to_string(revision)}});
    EXPECT_EQ(take(catalog.change(change)).change.revision,revision+1);
  }
  const auto snapshot=take(catalog.library().assets().snapshot(epoch.sources().front()));
  EXPECT_EQ(snapshot.revision(),1u);EXPECT_EQ(snapshot.base().manifest_sha256,before.base().manifest_sha256);
  am::repository::ContainerVerifyOptions quick;quick.level=am::repository::VerifyLevel::quick;
  const auto verified=take(am::repository::verify_snapshot(snapshot,quick));
  EXPECT_EQ(verified.v1,am::repository::CheckStatus::passed);EXPECT_EQ(verified.v2,am::repository::CheckStatus::passed);EXPECT_EQ(verified.v3,am::repository::CheckStatus::passed);
  take(catalog.trash(world.asset.ref));take(catalog.purge(world.asset.ref));
  take(catalog.create(request(world.source,"Created after epoch")));
  EXPECT_EQ(retained(epoch.sources().front()),original);EXPECT_FALSE(fs::exists(world.zip()));
  EXPECT_TRUE(fs::is_empty(world.root/".am/.am-tmp"));
}
TEST(BackupEpoch, ExistingCommitFinishesBeforeEpochAndNewCommitsWaitUntilRelease) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;std::promise<void> prepared,resume;
  auto reached=prepared.get_future();auto released=resume.get_future().share();std::atomic<bool> first=true;
  am::repository::RepositoryTestHooks hooks;
  hooks.commit.point=[&](am::commit::FaultPoint point)->am::Result<void>{
    if(point==am::commit::FaultPoint::after_prepared&&first.exchange(false)){prepared.set_value();if(released.wait_for(5s)!=std::future_status::ready)return am::Error::make(am::Errc::internal,"Test barrier timeout");}return {};
  };
  auto callbacks=repository(world,hooks); auto& repo=callbacks.assets();
  auto committing=std::async(std::launch::async,[&]{return repo.create(request(world.source));});
  EXPECT_EQ(reached.wait_for(5s),std::future_status::ready);
  auto acquiring=std::async(std::launch::async,[&]{return repo.begin_backup_epoch();});
  EXPECT_EQ(acquiring.wait_for(50ms),std::future_status::timeout);resume.set_value();take(committing.get());
  auto epoch=take(acquiring.get());EXPECT_EQ(epoch.sources().size(),2u);
  auto waiting=std::async(std::launch::async,[&]{return repo.create(request(world.source));});
  EXPECT_EQ(waiting.wait_for(50ms),std::future_status::timeout);epoch.release();take(waiting.get());
}
TEST(BackupEpoch, CancellationAndRaiiReleaseWaitersAndFallbackKeepsThePause) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;auto callbacks=repository(world); auto& repo=callbacks.assets();
  am::repository::BackupEpochOptions limited;limited.max_sources=0;
  std::optional<am::repository::BackupEpoch> epoch(take(repo.begin_backup_epoch(limited)));
  EXPECT_TRUE(epoch->fallback());EXPECT_EQ(epoch->retained_sources(),0u);
  std::stop_source stop;auto input=request(world.source);input.stop=stop.get_token();
  auto cancelled=std::async(std::launch::async,[&]{return repo.create(input);});
  EXPECT_EQ(cancelled.wait_for(50ms),std::future_status::timeout);stop.request_stop();
  const auto result=cancelled.get();ASSERT_FALSE(result);EXPECT_EQ(result.error().code,am::Errc::cancelled);
  std::stop_source next_stop;am::repository::BackupEpochOptions next;next.stop=next_stop.get_token();
  auto next_epoch=std::async(std::launch::async,[&]{return repo.begin_backup_epoch(next);});
  EXPECT_EQ(next_epoch.wait_for(50ms),std::future_status::timeout);next_stop.request_stop();
  const auto rejected=next_epoch.get();ASSERT_FALSE(rejected);EXPECT_EQ(rejected.error().code,am::Errc::cancelled);
  auto waiting=std::async(std::launch::async,[&]{return repo.create(request(world.source));});
  EXPECT_EQ(waiting.wait_for(50ms),std::future_status::timeout);epoch.reset();take(waiting.get());
  try {auto scoped=take(repo.begin_backup_epoch());throw std::runtime_error("Injected epoch exception");}
  catch(const std::runtime_error&) {}
  take(repo.create(request(world.source)));EXPECT_TRUE(fs::is_empty(world.root/".am/.am-tmp"));
}
// A1-010: recovery shares the same owner's backup gate as ordinary commits.
TEST(BackupEpoch, RecoveryWaitsForTheLibraryOwnersEpoch) {
  RecordProperty("req","ADR-0030|ADR-0031");
  World world;
  auto library = take(am::library::Library::open(world.root,writable()));
  am::repository::BackupEpochOptions options;
  options.max_sources = 0;
  auto epoch = take(library.assets().begin_backup_epoch(options));
  ASSERT_TRUE(epoch.fallback());
  std::promise<void> started;
  auto recovery = std::async(std::launch::async,[&] {
    started.set_value();
    return library.assets().recover();
  });
  started.get_future().wait();
  EXPECT_EQ(recovery.wait_for(50ms),std::future_status::timeout);
  epoch.release();
  EXPECT_TRUE(recovery.get());
}
TEST(BackupEpoch, AcquisitionDoesNotParseZipOrTrustTheIndex) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;write(world.zip(),"not a ZIP");auto callbacks=repository(world); auto& repo=callbacks.assets();
  // Retained-source mode is forced: acquisition itself is under test, not the probe (T-054).
  am::repository::BackupEpochOptions retaining;retaining.identity_follows_name=[]{return am::Result<bool>(false);};
  auto epoch=take(repo.begin_backup_epoch(retaining));ASSERT_EQ(epoch.sources().size(),1u);
  EXPECT_FALSE(epoch.sources().front().error);EXPECT_EQ(epoch.sources().front().source->size(),9u);
  epoch.release();EXPECT_FALSE(repo.snapshot(epoch.sources().front()));EXPECT_EQ(retained(epoch.sources().front()),"not a ZIP");
}
TEST(BackupEpoch, PublishedBackupContainsOnlyTheEpochGenerationAndUserdata) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;const auto destination=world.work/"backups";fs::create_directory(destination);
  am::backup::BackupOptions options;options.storage=writable();
  const auto probe=am::backup::probe_directory_publication(destination,options);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
  const auto original=bytes(world.zip());std::string created;bool changed=false;
  am::library::BackupSchedule scheduled;scheduled.to=destination.generic_string();scheduled.interval_seconds=3600;
  take(am::library::set_backup_schedule(catalog.library().database(DatabaseKind::state),scheduled));
  options.hooks.point=[&](am::backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==am::backup::Point::epoch_released) {
      changed=true;am::repository::ChangeRequest change;change.ref=world.asset.ref;change.expected_rev=1;
      change.ops.push_back(am::repository::SetMetadata{"asset","title",std::optional<Json>{std::in_place,"After snapshot"}});take(catalog.change(change));
      created=take(catalog.create(request(world.source,"New after snapshot"))).change.ref.asset_id;take(catalog.trash(world.asset.ref));
      auto db=am::db::Connection::borrow(catalog.library().database(DatabaseKind::userdata));take(db.exec("UPDATE collections SET name='After snapshot'"));
    }return {};
  };
  const auto out=take(am::backup::create(catalog,destination,options));ASSERT_TRUE(changed);ASSERT_EQ(out.status,am::backup::Status::success);
  const auto path=fs::path(out.value["path"].get<std::string>());const auto manifest=Json::parse(bytes(path/"backup-manifest.json"));
  ASSERT_EQ(manifest["assets"].size(),1u);const auto& row=manifest["assets"][0];EXPECT_EQ(row["asset_id"],world.asset.ref.asset_id);EXPECT_EQ(row["revision"],1);
  EXPECT_EQ(row["placement"],"assets");EXPECT_EQ(bytes(path/fs::path(row["path"].get<std::string>())),original);
  auto user=take(am::db::Connection::open(path/"library/.am/userdata.sqlite",true));EXPECT_EQ(scalar(user,"SELECT name FROM collections"),"Favorite");
  auto old=take(am::repository::verify_container(path/fs::path(row["path"].get<std::string>())));
  EXPECT_EQ(old.v1,am::repository::CheckStatus::passed);EXPECT_EQ(old.v2,am::repository::CheckStatus::passed);EXPECT_EQ(old.v3,am::repository::CheckStatus::passed);
  EXPECT_EQ(take(catalog.library().assets().snapshot(world.asset.ref,true)).revision(),2u);EXPECT_TRUE(fs::exists(asset_path(world.root,created)));
  EXPECT_EQ(out.value["epoch"]["mode"],"retained_sources");EXPECT_EQ(out.value["epoch"]["retained_sources"],1);
  am::backup::RestoreOptions restoring;restoring.storage=writable();const auto restored=world.work/"restored";
  take(am::backup::restore(path,restored,restoring));EXPECT_TRUE(take(am::backup::show_schedule(restored,restoring)).value["schedule"].is_null());
}
TEST(BackupEpoch, FallbackAndFailuresReleaseWaitingCommitsAndRemoveTheStage) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;const auto destination=world.work/"backups";fs::create_directory(destination);
  am::backup::BackupOptions options;options.storage=writable();
  const auto probe=am::backup::probe_directory_publication(destination,options);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
  std::future<am::Result<am::catalog::CatalogChange>> writer;bool observed=false;options.max_epoch_sources=0;
  options.hooks.point=[&](am::backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==am::backup::Point::epoch_opened)writer=std::async(std::launch::async,[&]{return catalog.create(request(world.source));});
    if(point==am::backup::Point::zip_block&&!observed){observed=true;EXPECT_EQ(writer.wait_for(50ms),std::future_status::timeout);}return {};
  };
  auto copied=take(am::backup::create(catalog,destination,options));take(writer.get());EXPECT_TRUE(observed);
  EXPECT_EQ(copied.value["epoch"]["mode"],"owner_lock");EXPECT_TRUE(std::any_of(copied.diagnostics.begin(),copied.diagnostics.end(),[](const auto& e){return e.message_id=="am.backup.epoch_unavailable"&&e.severity==am::Severity::info;}));
  for(const auto mode:{0,1,2}) {
    std::stop_source stop;options.stop=stop.get_token();options.max_epoch_sources=(std::numeric_limits<std::size_t>::max)();
    options.hooks.point=[&](am::backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
      if(point==am::backup::Point::epoch_opened) {
        writer=std::async(std::launch::async,[&]{return catalog.create(request(world.source));});
        EXPECT_EQ(writer.wait_for(50ms),std::future_status::timeout);
        if(mode==0)return am::Error::make(am::Errc::insufficient_space,"Injected epoch ENOSPC");
        if(mode==1)stop.request_stop();else throw std::bad_alloc();
      }return {};
    };
    auto failed=am::backup::create(catalog,destination,options);ASSERT_FALSE(failed);take(writer.get());
    EXPECT_EQ(failed.error().code,mode==0?am::Errc::insufficient_space:mode==1?am::Errc::cancelled:am::Errc::resource_exhausted);
    std::size_t published=0;for(const auto& e:fs::directory_iterator(destination)){EXPECT_FALSE(e.path().filename().string().starts_with(".am-"));++published;}
    EXPECT_EQ(published,1u);EXPECT_TRUE(fs::is_empty(world.root/".am/.am-tmp"));
  }
}
TEST(BackupEpoch, IdentityProbeSelectsOwnerLockOnlyWhereFstatFollowsTheName) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;auto callbacks=repository(world); auto& repo=callbacks.assets();
  // T-054 item 4: NTFS and ext4 keep retained sources; WSL drvfs answers fstat by name.
#ifdef _WIN32
  const bool follows=false;
#else
  const bool follows=retained_fstat_follows_name(world.work/"identity-probe");
#endif
  auto epoch=take(repo.begin_backup_epoch());ASSERT_EQ(epoch.sources().size(),1u);
  EXPECT_EQ(epoch.fallback(),follows);
  EXPECT_EQ(epoch.fallback_reason(),follows?am::repository::BackupEpochFallback::identity_follows_name:am::repository::BackupEpochFallback::none);
  EXPECT_EQ(epoch.retained_sources(),follows?0u:1u);
  epoch.release();EXPECT_TRUE(fs::is_empty(world.root/".am/.am-tmp"));
  // A failing probe selects the safe owner-lock side.
  am::repository::BackupEpochOptions failing;
  failing.identity_follows_name=[]{return am::Result<bool>(am::Error::make(am::Errc::io_error,"Injected probe failure"));};
  auto safe=take(repo.begin_backup_epoch(failing));
  EXPECT_EQ(safe.fallback_reason(),am::repository::BackupEpochFallback::identity_follows_name);
}
TEST(BackupEpoch, OwnerLockModeCopiesEverythingWhileCommitsWait) {
  RecordProperty("req","K-119|K-120|K-123|ADR-0030");
  for(const bool contend:{false,true}) {
  World world;const auto destination=world.work/"backups";fs::create_directory(destination);
  am::backup::BackupOptions options;options.storage=writable();
  const auto probe=am::backup::probe_directory_publication(destination,options);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
  const auto original=bytes(world.zip());
  // The drvfs probe result is injected so the mode is exercised on every filesystem.
  options.hooks.identity_follows_name=[]{return am::Result<bool>(true);};
  std::future<am::Result<am::catalog::CatalogChange>> writer;bool observed=false;
  struct LogBarrier {
    std::future<am::Result<am::catalog::CatalogChange>>& writer;
    bool waited=false;
    static void updated(void* context,int operation,const char*,const char* table,sqlite3_int64) noexcept {
      auto& self=*static_cast<LogBarrier*>(context);
      if(operation==SQLITE_INSERT && std::string_view(table)=="op_log") {
        try { self.waited=self.writer.valid() && self.writer.wait_for(200ms)==std::future_status::timeout; }
        catch(...) { self.waited=false; }
      }
    }
  } barrier{writer};
  struct ClearHook { sqlite3* db;~ClearHook(){sqlite3_update_hook(db,nullptr,nullptr);} } clear{catalog.library().database(DatabaseKind::state)};
  if(contend)sqlite3_update_hook(clear.db,LogBarrier::updated,&barrier);
  options.hooks.point=[&](am::backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==am::backup::Point::epoch_opened)writer=std::async(std::launch::async,[&]{
      am::repository::ChangeRequest change;change.ref=world.asset.ref;change.expected_rev=1;
      change.ops.push_back(am::repository::SetMetadata{"asset","title",std::optional<Json>{std::in_place,"Committed after the copy"}});
      return catalog.change(change);
    });
    if(point==am::backup::Point::zip_block&&!observed){observed=true;EXPECT_EQ(writer.wait_for(50ms),std::future_status::timeout);}
    return {};
  };
  const auto copied=take(am::backup::create(catalog,destination,options));
  if(contend){EXPECT_TRUE(barrier.waited);}
  ASSERT_TRUE(observed);ASSERT_TRUE(take(writer.get()).change.revision==2u);
  EXPECT_EQ(copied.status,am::backup::Status::success);
  EXPECT_EQ(copied.value["epoch"]["mode"],"owner_lock");EXPECT_EQ(copied.value["epoch"]["pause_complete"],true);
  EXPECT_TRUE(std::any_of(copied.diagnostics.begin(),copied.diagnostics.end(),[](const auto& e){return e.message_id=="am.backup.owner_lock_mode"&&e.severity==am::Severity::warning;}));
  EXPECT_FALSE(std::any_of(copied.diagnostics.begin(),copied.diagnostics.end(),[](const auto& e){return e.message_id=="am.backup.epoch_unavailable";}));
  const auto path=fs::path(copied.value["path"].get<std::string>());const auto manifest=Json::parse(bytes(path/"backup-manifest.json"));
  ASSERT_EQ(manifest["assets"].size(),1u);EXPECT_EQ(manifest["assets"][0]["revision"],1);EXPECT_EQ(manifest["completeness"],"complete");
  EXPECT_EQ(bytes(path/fs::path(manifest["assets"][0]["path"].get<std::string>())),original);
  }
}
am::contracts::JobSpec backup_job(const fs::path& destination) {
  am::contracts::JobSpec job;job.type="library.backup";
  job.params_json=Json{{"to",destination.generic_string()},{"include_trash",true},{"verify_source",false},{"scheduled",false}}.dump();return job;
}
// A4-002: a synchronous export must not run unrelated queued work.
TEST(BackupEpoch, AuditA4002OnlyRequestedExportRuns) {
  RecordProperty("req","K-10|K-46|K-118");
  World w;const auto dest=w.work/"output";fs::create_directory(dest);
  am::application::ExportOptions o;o.library=writable();o.request.target_dir=dest;
  o.request.asset_ids={w.asset.ref.asset_id};o.request.name="Requested";
  const auto plan=w.work/"plan.json";
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));
    const auto input=w.work/"incoming/model.stl";write(input,"solid sample\nendsolid sample\n");
    am::import::ScanRequest scan;scan.roots={input};scan.hash_inputs=true;
    scan.profile=take(am::application::load_import_profile("default"));
    write(plan,am::import::serialize_plan(take(am::import::scan(scan))));
    take(am::import::enqueue_run(c,plan));
    auto other=o.request;other.name="Other";take(am::exporting::enqueue_export(c,other));
    am::library::BackupSchedule s;s.interval_seconds=3600;s.to=(w.work/"offline").generic_string();
    take(am::library::set_backup_schedule(c.library().database(DatabaseKind::state),s));
    auto db=am::db::Connection::borrow(c.library().database(DatabaseKind::state));
    take(db.exec("UPDATE jobs SET state='waiting_resources' WHERE type='export.run'"));
  }
  const auto original=bytes(plan);const auto result=take(am::application::export_assets(w.root,o));
  EXPECT_EQ(result.status,am::application::ExitCode::success);EXPECT_EQ(bytes(plan),original);
  EXPECT_EQ(bytes(dest/"Requested.zip"),bytes(w.zip()));EXPECT_FALSE(fs::exists(dest/"Other.zip"));
  auto c=take(am::catalog::Catalog::open(w.root,writable()));
  EXPECT_EQ(take(c.indexer().count()),1);
  auto db=am::db::Connection::borrow(c.library().database(DatabaseKind::state));
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM jobs WHERE type LIKE 'import.%' AND (state!='queued' OR attempt!=0)"),"0");
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM jobs WHERE type='export.run' AND state='waiting_resources'"),"1");
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM jobs WHERE type='library.backup'"),"0");
}

// A4-017: resume both durable intents and confirmed publications.
TEST(BackupEpoch, AuditA4017RecoveredPauseIsComplete) {
  RecordProperty("req","K-118|K-120");
  for(bool prepared:{true,false}) {
    World w;const auto dest=w.work/"copies";fs::create_directory(dest);
    const auto probe=am::backup::probe_directory_publication(dest);
    if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
    take(probe);
    am::application::JobServiceOptions o;o.auto_retries=0;o.backup.max_epoch_sources=0;
    o.backup.hooks.point=[](am::backup::Point p,const fs::path&,std::uint64_t)->am::Result<void>{
      if(p==am::backup::Point::after_publish)return am::Error::make(am::Errc::io_error,"Injected crash");
      return {};
    };
    auto service=take(am::application::JobService::open(w.root,o,writable()));
    const auto id=take(service.enqueue(backup_job(dest))).job_id;take(service.run());
    const auto failed=*take(service.store().get(id));ASSERT_TRUE(failed.result_json);
    auto cp=Json::parse(*failed.result_json)["checkpoint"];
    ASSERT_EQ(cp["phase"],"published");ASSERT_EQ(cp["result"]["epoch"]["mode"],"owner_lock");
    EXPECT_EQ(cp["result"]["epoch"]["pause_complete"],true);
    auto db=am::db::Connection::borrow(service.catalog().library().database(DatabaseKind::state));
    if(prepared)take(db.exec("UPDATE jobs SET result_json=json_set(result_json,'$.checkpoint.phase','prepared',"
      "'$.checkpoint.result.epoch.pause_complete',json('false')) WHERE job_id='"+id+"'"));
    take(service.control("retry",id));take(service.run());
    const auto done=*take(service.store().get(id));ASSERT_EQ(done.state,am::contracts::JobState::succeeded);
    const auto epoch=Json::parse(*done.result_json)["epoch"];
    EXPECT_EQ(epoch["pause_complete"],true);EXPECT_EQ(epoch.at("pause_ns").is_null(),prepared);
    EXPECT_EQ(scalar(db,"SELECT count(*) FROM op_log WHERE code='backup' AND job_id='"+id+"'"),"1");
    EXPECT_EQ(Json::parse(scalar(db,"SELECT detail FROM op_log WHERE code='backup' AND job_id='"+id+"'")).at("epoch").dump(),epoch.dump());
    EXPECT_EQ(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}),1);
  }
}

TEST(BackupEpoch, JobRunsBesideImportAfterThePauseAndReportsStagesBytesAndAssets) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;const auto destination=world.work/"backups";fs::create_directory(destination);
  const auto probe=am::backup::probe_directory_publication(destination);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
  const auto input=world.work/"incoming/model.stl";write(input,"solid fixture\nendsolid fixture\n");
  am::import::ScanRequest scan;scan.roots={input};scan.hash_inputs=true;scan.profile=take(am::application::load_import_profile("default"));
  const auto plan=take(am::import::scan(scan));const auto plan_file=world.work/"plan.json";write(plan_file,am::import::serialize_plan(plan));
  const auto queued=take(catalog.job_store().enqueue(backup_job(destination)));take(am::import::enqueue_run(catalog,plan_file));
  am::jobs::ExecutorOptions execution;execution.limits={4,4,1,4,4,4,4,4};execution.auto_retries=0;execution.report_interval=0ms;
  am::jobs::ResourceManager resources(execution.limits);am::jobs::HandlerRegistry handlers;
  std::promise<void> released,committed;auto may_import=released.get_future().share();auto imported=committed.get_future();
  am::import::RunHooks hooks;hooks.before_attempt=[&](auto&){if(may_import.wait_for(5s)!=std::future_status::ready)throw std::runtime_error("Import barrier timeout");};
  hooks.after_created=[&](std::string_view)->am::Result<void>{committed.set_value();return {};};
  take(am::import::register_import_jobs(handlers,catalog,am::repository::detect_media(world.root).device_id,hooks));
  std::set<std::string> stages;am::backup::BackupOptions options;bool while_copying=false;
  options.hooks.progress=[&](std::string_view stage,std::uint64_t,std::uint64_t){stages.insert(std::string(stage));};
  options.hooks.point=[&](am::backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==am::backup::Point::epoch_released){released.set_value();while_copying=imported.wait_for(5s)==std::future_status::ready;}
    return {};
  };
  take(am::backup::register_backup_jobs(handlers,catalog,resources,options));
  am::jobs::Executor executor(catalog.job_store(),resources,handlers,execution);const auto summary=take(executor.run_until_idle());
  EXPECT_EQ(summary.failed,0u);EXPECT_TRUE(while_copying);for(const auto stage:{"epoch","userdata","copy","copy_bytes","verify","publish"})EXPECT_TRUE(stages.contains(stage))<<stage;
  const auto record=*take(catalog.job_store().get(queued.job_id));ASSERT_EQ(record.state,am::contracts::JobState::succeeded);ASSERT_TRUE(record.result_json);
  const auto result=Json::parse(*record.result_json);EXPECT_FALSE(result.contains("checkpoint"));EXPECT_EQ(result["exit_code"],0);
  const auto manifest=Json::parse(bytes(fs::path(result["path"].get<std::string>())/"backup-manifest.json"));EXPECT_EQ(manifest["assets"].size(),1u);
  EXPECT_EQ(take(catalog.indexer().count()),2);auto q=am::db::Connection::borrow(catalog.library().database(DatabaseKind::state));
  EXPECT_EQ(scalar(q,"SELECT count(*) FROM op_log WHERE code='backup' AND job_id='"+queued.job_id+"'"),"1");
}
TEST(BackupEpoch, PauseRestartsWithNewEpochAndCancellationRemovesPrivateStage) {
  RecordProperty("req","K-119|K-120|ADR-0030");
  for(const int mode:{0,1,2}) {
    const bool cancel=mode==1,shutdown=mode==2;
    World world;const auto destination=world.work/"backups";fs::create_directory(destination);
    const auto probe=am::backup::probe_directory_publication(destination);
    if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
    take(probe);std::promise<void> copied,resume;auto reached=copied.get_future();auto release=resume.get_future().share();
    std::atomic<bool> first=true;std::atomic<int> epochs=0;am::application::JobServiceOptions options;options.auto_retries=0;options.report_interval=0ms;
    options.backup.hooks.point=[&](am::backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
      if(point==am::backup::Point::epoch_opened)++epochs;
      if(point==am::backup::Point::zip_block&&first.exchange(false)){copied.set_value();if(release.wait_for(5s)!=std::future_status::ready)return am::Error::make(am::Errc::internal,"Test barrier timeout");}return {};
    };
    auto service=take(am::application::JobService::open(world.root,options,writable()));const auto job=take(service.enqueue(backup_job(destination)));
    std::stop_source stopping;
    auto running=std::async(std::launch::async,[&]{return service.run(stopping.get_token());});EXPECT_EQ(reached.wait_for(5s),std::future_status::ready);
    if(shutdown)stopping.request_stop();else take(service.control(cancel?"cancel":"pause",job.job_id));resume.set_value();take(running.get());
    EXPECT_EQ((*take(service.store().get(job.job_id))).state,cancel?am::contracts::JobState::cancelled:shutdown?am::contracts::JobState::queued:am::contracts::JobState::paused);
    EXPECT_TRUE(fs::is_empty(destination));
    if(!cancel) {
      if(!shutdown)take(service.control("resume",job.job_id));
      take(service.run());EXPECT_EQ(epochs,2);
      const auto done=*take(service.store().get(job.job_id));EXPECT_EQ(done.state,am::contracts::JobState::succeeded);ASSERT_TRUE(done.result_json);
      EXPECT_FALSE(Json::parse(*done.result_json).contains("checkpoint"));
      EXPECT_EQ(std::distance(fs::directory_iterator(destination),fs::directory_iterator()),1);
    }else EXPECT_EQ(epochs,1);
  }
}
struct RejectCheckpoint final : am::contracts::IJobStore {
  am::contracts::IJobStore& store;
  explicit RejectCheckpoint(am::contracts::IJobStore& s):store(s){}
  am::Result<am::contracts::JobRecord> enqueue(const am::contracts::JobSpec& s)override{return store.enqueue(s);}
  am::Result<std::optional<am::contracts::JobRecord>> get(std::string_view s)override{return store.get(s);}
  am::Result<std::vector<am::contracts::JobRecord>> list(const am::contracts::JobFilter& f={})override{return store.list(f);}
  am::Result<am::contracts::JobRecord> transition(std::string_view s,am::contracts::JobState a,am::contracts::JobState b,const am::contracts::JobPatch& p={})override{return store.transition(s,a,b,p);}
  am::Result<void> report(std::string_view s,const am::contracts::JobProgress& p)override{return store.report(s,p);}
  am::Result<void> checkpoint(std::string_view,std::string_view)override{return am::Error::make(am::Errc::io_error,"Injected checkpoint failure").id("am.backup.checkpoint_invalid");}
  am::Result<void> move_before(std::string_view s,std::optional<std::string_view> b)override{return store.move_before(s,b);}
  am::Result<void> remove(std::string_view id) override { return store.remove(id); }
  am::Result<std::size_t> remove_finished(std::string_view at, am::contracts::HistoryPolicy policy) override {
    return store.remove_finished(at, policy);
  }
};
TEST(BackupEpoch, CheckpointWriteFailurePreventsPublicationAndReleasesCommitPause) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;const auto destination=world.work/"backups";fs::create_directory(destination);
  const auto probe=am::backup::probe_directory_publication(destination);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);auto catalog=take(am::catalog::Catalog::open(world.root,writable()));RejectCheckpoint store(catalog.job_store());
  const auto job=take(store.enqueue(backup_job(destination)));am::jobs::ExecutorOptions options;options.auto_retries=0;
  am::jobs::ResourceManager resources(options.limits);am::jobs::HandlerRegistry handlers;take(am::backup::register_backup_jobs(handlers,catalog,resources));
  am::jobs::Executor executor(store,resources,handlers,options);take(executor.run_until_idle());
  EXPECT_EQ((*take(store.get(job.job_id))).state,am::contracts::JobState::failed);EXPECT_TRUE(fs::is_empty(destination));
  take(catalog.create(request(world.source)));EXPECT_TRUE(fs::is_empty(world.root/".am/.am-tmp"));
}
TEST(BackupEpoch, UserdataWriterWaitsAndSnapshotExcludesLaterChanges) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;
  auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::userdata);
  const auto destination=world.work/"epoch.sqlite";std::promise<void> inside,release;
  auto arrived=inside.get_future();auto resume=release.get_future().share();std::atomic<bool> signalled=false;
  am::library::DatabaseCopyOptions options;
  options.after_step=[&](int,int)->am::Result<void>{
    if(!signalled.exchange(true)){inside.set_value();if(resume.wait_for(5s)!=std::future_status::ready)return am::Error::make(am::Errc::internal,"Test barrier timeout");}return {};
  };
  auto copying=std::async(std::launch::async,[&]{return am::library::backup_database_epoch(raw,destination,options);});
  const auto ready=arrived.wait_for(5s);EXPECT_EQ(ready,std::future_status::ready);
  std::promise<void> writer_started;auto started=writer_started.get_future();
  auto writing=std::async(std::launch::async,[&]{writer_started.set_value();return am::db::Connection::borrow(raw).exec("UPDATE collections SET name='After epoch'");});
  started.wait();EXPECT_EQ(writing.wait_for(50ms),std::future_status::timeout);
  release.set_value();take(copying.get());take(writing.get());
  auto before=take(am::db::Connection::open(destination,true));auto after=am::db::Connection::borrow(raw);
  EXPECT_EQ(scalar(before,"SELECT name FROM collections"),"Favorite");EXPECT_EQ(scalar(after,"SELECT name FROM collections"),"After epoch");
}
TEST(BackupEpoch, UserdataWaitsForPreviousTransactionAndCancellationReleasesTheConnection) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;
  auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::userdata);
  auto db=am::db::Connection::borrow(raw);take(db.exec("BEGIN IMMEDIATE; UPDATE collections SET name='Committed before epoch'"));
  std::stop_source stop;am::library::DatabaseCopyOptions options;options.stop=stop.get_token();
  const auto cancelled_path=world.work/"cancelled.sqlite";
  auto waiting=std::async(std::launch::async,[&]{return am::library::backup_database_epoch(raw,cancelled_path,options);});
  EXPECT_EQ(waiting.wait_for(50ms),std::future_status::timeout);stop.request_stop();
  auto cancelled=waiting.get();ASSERT_FALSE(cancelled);EXPECT_EQ(cancelled.error().code,am::Errc::cancelled);
  EXPECT_FALSE(fs::exists(cancelled_path));take(db.exec("COMMIT"));
  take(am::library::backup_database_epoch(raw,world.work/"committed.sqlite"));
  auto before=take(am::db::Connection::open(world.work/"committed.sqlite",true));
  EXPECT_EQ(scalar(before,"SELECT name FROM collections"),"Committed before epoch");
  options.stop={};options.after_step=[](int,int)->am::Result<void>{return am::Error::make(am::Errc::insufficient_space,"Injected SQLITE_FULL");};
  auto full=am::library::backup_database_epoch(raw,world.work/"full.sqlite",options);ASSERT_FALSE(full);EXPECT_EQ(full.error().code,am::Errc::insufficient_space);
  take(db.exec("BEGIN IMMEDIATE; UPDATE collections SET name='After failure'; COMMIT"));
  EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"After failure");EXPECT_EQ(scalar(db,"PRAGMA integrity_check"),"ok");
}
} // namespace
