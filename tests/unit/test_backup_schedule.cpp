#include <gtest/gtest.h>
#include <sqlite3.h>
#include <atomic>
#include "fault_world.hpp"
#include "am/storage/library/backup.hpp"
#include "am/services/backup/backup.hpp"
#include "am/application/library_service.hpp"
#include "am/automation/command_registry.hpp"
#include "am/application/job_service.hpp"
#include "am/application/window_owner.hpp"
#include "am/storage/db/job_store.hpp"

namespace {
using namespace fault_test;
using am::library::DatabaseKind;
std::string scalar(am::db::Connection& db,std::string_view sql) {
  auto q=take(db.prepare(sql));if(take(q.step())!=am::db::Step::row)throw std::runtime_error("Missing scalar");return take(q.text(0));
}
void state_v1(const fs::path& root,bool collision=false) {
  auto db=take(am::db::Connection::open(root/".am/state.sqlite"));
  take(db.exec("ALTER TABLE pending_ops DROP COLUMN base_file_sha256; DROP TABLE backup_schedule; PRAGMA user_version=1; INSERT INTO op_log(at,level,code,message) VALUES('2026-11-30T00:00:00Z','info','preserved','Migration evidence')"));
  if(collision)take(db.exec("CREATE INDEX backup_schedule ON op_log(seq)"));
}
// A4-010: publication and a clean recovery point have distinct meanings.
TEST(BackupSchedule, AuditA4010PreservesLastGoodCopy) {
  RecordProperty("req","K-118");
  World w;
  {
    auto library=take(am::library::Library::open(w.root,writable()));
    auto* raw=library.database(DatabaseKind::state);auto db=am::db::Connection::borrow(raw);
    am::library::BackupSchedule s;s.to="dest";s.interval_seconds=3600;take(am::library::set_backup_schedule(raw,s));
    for(int i=0;i<3;++i) {
      const int time=10000+4000*i;
      const auto id=*take(am::library::queue_backup_schedule(raw,time));
      Json result={{"exit_code",i?3:0},{"completeness",i==1?"partial":"complete"}};
      if(i==2)result["known_source_damage"]={w.asset.ref.asset_id};
      take(db.exec("UPDATE jobs SET state='succeeded',result_json='"+result.dump()+"' WHERE job_id='"+id+"'"));
      EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,time+1)));
      EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,time+2)));
      const auto current=*take(am::library::backup_schedule(raw));
      EXPECT_EQ(current.last_success,10001);
      if(i) {
        EXPECT_EQ(current.last_failure,time+1);
        EXPECT_EQ(current.last_error,i==1?"am.backup.partial":"am.backup.source_damaged");
      }
    }
  }
  am::backup::CommonOptions o;o.storage=writable();
  const auto show=take(am::backup::show_schedule(w.root,o)).value;
  EXPECT_EQ(show.at("schedule").at("last_completeness"),"complete");
  EXPECT_EQ(show.at("schedule").at("last_outcome"),"source_damaged");
}

TEST(BackupSchedule, MigrationPreservesOldRowsAndReadOnlyNeverMigrates) {
  RecordProperty("req","K-118|K-119|K-120|ADR-0030");World world;state_v1(world.root);
  const auto old=bytes(world.root/".am/state.sqlite");
  {
    auto ro=writable();ro.mode=am::library::Mode::read_only;auto library=take(am::library::Library::open(world.root,ro));
    auto* raw=library.database(DatabaseKind::state);auto db=am::db::Connection::borrow(raw);
    EXPECT_EQ(scalar(db,"PRAGMA user_version"),"1");
    const auto schedule=am::library::backup_schedule(raw);ASSERT_FALSE(schedule);EXPECT_EQ(schedule.error().message_id,"am.backup.schedule_unavailable");
  }
  EXPECT_EQ(bytes(world.root/".am/state.sqlite"),old);
  {
    auto library=take(am::library::Library::open(world.root,writable()));auto db=am::db::Connection::borrow(library.database(DatabaseKind::state));
    EXPECT_EQ(scalar(db,"PRAGMA user_version"),"3");EXPECT_EQ(scalar(db,"SELECT count(*) FROM backup_schedule"),"0");
    EXPECT_EQ(scalar(db,"SELECT message FROM op_log WHERE code='preserved'"),"Migration evidence");
    EXPECT_EQ(scalar(db,"PRAGMA integrity_check"),"ok");
  }
  std::size_t backups=0;
  for(const auto& e:fs::directory_iterator(world.root/".am/backup")) {
    if(!e.path().filename().string().starts_with("state-v1-"))continue;
    auto db=take(am::db::Connection::open(e.path(),true));EXPECT_EQ(scalar(db,"PRAGMA user_version"),"1");
    EXPECT_EQ(scalar(db,"SELECT count(*) FROM op_log WHERE code='preserved'"),"1");++backups;
  }
  EXPECT_EQ(backups,1u);
}
TEST(BackupSchedule, MigrationFailureRollsBackAndKeepsRecoveryPoint) {
  RecordProperty("req","K-119|K-120|ADR-0030");World world;state_v1(world.root,true);
  auto opened=am::library::Library::open(world.root,writable());ASSERT_FALSE(opened);
  auto db=take(am::db::Connection::open(world.root/".am/state.sqlite",true));
  EXPECT_EQ(scalar(db,"PRAGMA user_version"),"1");EXPECT_EQ(scalar(db,"SELECT count(*) FROM op_log WHERE code='preserved'"),"1");
  EXPECT_EQ(scalar(db,"SELECT type FROM sqlite_schema WHERE name='backup_schedule'"),"index");
  EXPECT_EQ(scalar(db,"PRAGMA integrity_check"),"ok");EXPECT_FALSE(fs::is_empty(world.root/".am/backup"));
}
TEST(BackupSchedule, DueDatesCatchUpOnceAndFailuresWaitForNextInterval) {
  RecordProperty("req","K-118|K-119|ADR-0030");World world;
  auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::state);
  auto db=am::db::Connection::borrow(raw);am::library::BackupSchedule setting;setting.to="synthetic-target";setting.interval_seconds=3600;
  take(am::library::set_backup_schedule(raw,setting));
  auto first=take(am::library::queue_backup_schedule(raw,10000));ASSERT_TRUE(first);
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,10000+10*3600)));
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM jobs WHERE type='library.backup'"),"1");
  take(db.exec("UPDATE jobs SET state='failed',error_json='{\"message_id\":\"am.backup.target_invalid\"}' WHERE type='library.backup'"));
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,10001)));
  auto observed=*take(am::library::backup_schedule(raw));EXPECT_EQ(observed.last_error,"am.backup.target_invalid");EXPECT_EQ(observed.last_failure,10001);
  auto second=take(am::library::queue_backup_schedule(raw,10000+10*3600));ASSERT_TRUE(second);EXPECT_NE(first,second);
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,10000+10*3600)));
  take(db.exec("UPDATE jobs SET state='succeeded' WHERE state='queued'"));
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,46001)));
  observed=*take(am::library::backup_schedule(raw));EXPECT_EQ(observed.last_success,46001);EXPECT_FALSE(observed.last_error);
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,49600)));
  EXPECT_TRUE(take(am::library::queue_backup_schedule(raw,49601)));
  take(am::library::clear_backup_schedule(raw));EXPECT_FALSE(take(am::library::backup_schedule(raw)));
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,100000)));
}

TEST(BackupSchedule, ReadOnlyV2AndMigratedCurrentStateExposeTheSameSchedule) {
  RecordProperty("req","K-119|K-120|ADR-0030"); World world;
  {
    auto db=take(am::db::Connection::open(world.root/".am/state.sqlite"));
    take(db.exec("ALTER TABLE pending_ops DROP COLUMN base_file_sha256; PRAGMA user_version=2; INSERT INTO backup_schedule(singleton,target_path,interval_seconds,include_trash,verify_source) VALUES(1,'target',3600,1,0)"));
  }
  const auto old=bytes(world.root/".am/state.sqlite");
  {
    auto o=writable();o.mode=am::library::Mode::read_only;
    auto library=take(am::library::Library::open(world.root,o));auto* raw=library.database(DatabaseKind::state);
    auto schedule=take(am::library::backup_schedule(raw));ASSERT_TRUE(schedule);EXPECT_EQ(schedule->to,"target");
    auto db=am::db::Connection::borrow(raw);EXPECT_EQ(scalar(db,"PRAGMA user_version"),"2");
  }
  EXPECT_EQ(bytes(world.root/".am/state.sqlite"),old);
  {
    auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::state);
    auto schedule=take(am::library::backup_schedule(raw));ASSERT_TRUE(schedule);EXPECT_EQ(schedule->to,"target");
    auto db=am::db::Connection::borrow(raw);EXPECT_EQ(scalar(db,"PRAGMA user_version"),std::to_string(am::db::state_schema_version));
  }
}
TEST(BackupSchedule, FreshStateHasNoScheduleAndRejectsTooShortIntervals) {
  RecordProperty("req","K-118|K-119|ADR-0030");World world;
  auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::state);
  EXPECT_FALSE(take(am::library::backup_schedule(raw)));am::library::BackupSchedule s;s.to="target";s.interval_seconds=3599;
  auto refused=am::library::set_backup_schedule(raw,s);ASSERT_FALSE(refused);EXPECT_EQ(refused.error().message_id,"am.backup.schedule_invalid");
  EXPECT_FALSE(take(am::library::backup_schedule(raw)));
}
TEST(BackupSchedule, ServiceValidatesIntervalsAndPreservesConfigurationAndUserdata) {
  RecordProperty("req","K-118|K-119|ADR-0030");World world;
  const auto target=world.work/"backups";fs::create_directory(target);
  const auto config=bytes(world.root/"am-library.toml"),userdata=bytes(world.root/".am/userdata.sqlite");
  am::backup::BackupOptions o;o.storage=writable();o.include_trash=false;o.verify_source=true;
  for(const auto every:{"0h","-1h","1m","1.5h","1","","999999999999999999999999h"}) {
    const auto r=am::backup::set_schedule(world.root,target,every,o);ASSERT_FALSE(r)<<every;
    EXPECT_EQ(r.error().message_id,"am.backup.schedule_invalid");
  }
  auto absent=am::backup::set_schedule(world.root,world.work/"absent","1h",o);ASSERT_FALSE(absent);EXPECT_EQ(absent.error().message_id,"am.backup.schedule_invalid");
  auto configured=take(am::backup::set_schedule(world.root,target,"2d",o));EXPECT_EQ(configured.value["schedule"]["interval_seconds"],172800);
  auto shown=take(am::backup::show_schedule(world.root,o));EXPECT_EQ(shown.value,configured.value);
  EXPECT_TRUE(shown.value["runs_only_with_jobs_run"]);EXPECT_FALSE(shown.value["schedule"]["include_trash"]);
  EXPECT_TRUE(shown.value["schedule"]["verify_source"]);
  take(am::backup::clear_schedule(world.root,o));EXPECT_TRUE(take(am::backup::show_schedule(world.root,o)).value["schedule"].is_null());
  EXPECT_EQ(bytes(world.root/"am-library.toml"),config);EXPECT_EQ(bytes(world.root/".am/userdata.sqlite"),userdata);
  state_v1(world.root);auto old=am::backup::show_schedule(world.root,o);ASSERT_FALSE(old);EXPECT_EQ(old.error().message_id,"am.backup.schedule_unavailable");
  {auto raw=take(am::db::Connection::open(world.root/".am/state.sqlite"));take(raw.exec("PRAGMA user_version=4"));}
  auto future=am::backup::show_schedule(world.root,o);ASSERT_FALSE(future);EXPECT_EQ(future.error().message_id,"am.library.db_version");
}
TEST(BackupSchedule, RegistryRequiresModifyExceptForShowAndMapsInvalidScheduleToUsage) {
  RecordProperty("req","K-118|ADR-0030");World world;am::automation::CommandRegistry registry;
  am::backup::CommonOptions options;options.storage=writable();take(am::application::register_backup_commands(registry,options));
  const auto* show=registry.find("am.library.backup-schedule.show");ASSERT_NE(show,nullptr);EXPECT_EQ(show->permission,am::contracts::CommandPermission::read);
  for(const auto id:{"am.library.backup-schedule.set","am.library.backup-schedule.clear"}) {
    const auto* command=registry.find(id);ASSERT_NE(command,nullptr);EXPECT_EQ(command->permission,am::contracts::CommandPermission::modify);
    am::contracts::CommandInvocation invocation;const auto denied=registry.invoke_as(id,invocation,am::contracts::CommandPermission::read);ASSERT_FALSE(denied);EXPECT_EQ(denied.error().code,am::Errc::permission_denied);
  }
  am::contracts::CommandInvocation invocation;
  invocation.args_json=Json{{"library",world.root.generic_string()},{"to",world.work.generic_string()},{"every","0h"}}.dump();
  const auto invalid=Json::parse(take(registry.invoke("am.library.backup-schedule.set",invocation)));
  EXPECT_EQ(invalid["exit_code"],2);EXPECT_EQ(invalid["error"]["message_id"],"am.backup.schedule_invalid");
}
TEST(BackupSchedule, WindowChecksWithoutWritingUntilDueAndDoesNotRepeatAnError) {
  RecordProperty("req", "K-118|ADR-0030|ADR-0054");
  World world;
  {
    auto l = take(am::library::Library::open(world.root, writable()));
    auto* state = l.database(DatabaseKind::state);
    am::library::BackupSchedule settings;
    settings.to = (world.work / "unavailable").generic_string();
    settings.interval_seconds = 3600;
    take(am::library::set_backup_schedule(state, settings));
    auto db = am::db::Connection::borrow(state);
    take(db.exec("UPDATE backup_schedule SET last_run=10000"));
  }
  using Owner = am::application::WindowOwner;
  Owner::Options options;
  options.storage = writable();
  options.mode = Owner::Mode::all;
  std::atomic<std::int64_t> now = 13599;
  options.jobs.backup.hooks.clock = [&] { return std::chrono::system_clock::time_point{std::chrono::seconds{now.load()}}; };
  Owner owner(world.root, world.asset.ref.library_id, options);
  EXPECT_FALSE(take(owner.poll_backup()));
  EXPECT_EQ(owner.writer_epoch(), 0u);
  now = 46000;
  options.safe = true;
  Owner safe(world.root, world.asset.ref.library_id, options);
  EXPECT_FALSE(take(safe.poll_backup()));
  EXPECT_EQ(safe.writer_epoch(), 0u);
  options.safe = false;
  options.storage.mode = am::library::Mode::read_only;
  Owner reader(world.root, world.asset.ref.library_id, options);
  EXPECT_FALSE(take(reader.poll_backup()));
  EXPECT_EQ(reader.writer_epoch(), 0u);
  ASSERT_TRUE(take(owner.poll_backup()));
  take(owner.run_queue());  // Barrier after the scheduled run.
  auto before = owner.writer_epoch();
  now = 46060;
  EXPECT_FALSE(take(owner.poll_backup()));
  EXPECT_EQ(owner.writer_epoch(), before);
  auto l = take(am::library::Library::open(world.root, options.storage));
  auto* state = l.database(DatabaseKind::state);
  const auto schedule = *take(am::library::backup_schedule(state));
  EXPECT_EQ(schedule.last_failure, 46000);
  EXPECT_EQ(schedule.last_error, "am.backup.target_invalid");
  auto db = am::db::Connection::borrow(state);
  EXPECT_EQ(scalar(db, "SELECT count(*) FROM jobs WHERE type='library.backup'"), "1");
}
TEST(BackupSchedule, JobsRunChecksAtStartupRecordsMissingDiskAndDoesNotSpin) {
  RecordProperty("req","K-118|K-119|ADR-0030");World world;const auto target=world.work/"disconnected";fs::create_directory(target);
  am::backup::BackupOptions settings;settings.storage=writable();take(am::backup::set_schedule(world.root,target,"1h",settings));fs::remove(target);
  const auto zip=bytes(world.zip()),config=bytes(world.root/"am-library.toml"),userdata=bytes(world.root/".am/userdata.sqlite");
  std::atomic<std::int64_t> now=10000;am::application::JobServiceOptions options;options.auto_retries=0;
  options.backup.hooks.clock=[&]{return std::chrono::system_clock::time_point{std::chrono::seconds{now.load()}};};
  auto service=take(am::application::JobService::open(world.root,options,writable()));
  auto first=take(service.run());EXPECT_EQ(first.processed,1u);EXPECT_EQ(first.failed,1u);
  auto* state=service.catalog().library().database(DatabaseKind::state);auto shown=*take(am::library::backup_schedule(state));
  EXPECT_EQ(shown.last_run,10000);EXPECT_EQ(shown.last_failure,10000);EXPECT_EQ(shown.last_error,"am.backup.target_invalid");EXPECT_FALSE(shown.last_success);
  EXPECT_EQ(take(service.run()).processed,0u);now=13599;EXPECT_EQ(take(service.run()).processed,0u);
  now=13600;EXPECT_EQ(take(service.run()).processed,1u);
  const auto view=take(am::backup::show_schedule(world.root,settings));EXPECT_EQ(view.value["schedule"]["last_error"],"am.backup.target_invalid");EXPECT_TRUE(view.value["runs_only_with_jobs_run"]);
  take(am::library::clear_backup_schedule(state));now=100000;EXPECT_EQ(take(service.run()).processed,0u);
  EXPECT_EQ(bytes(world.zip()),zip);EXPECT_EQ(bytes(world.root/"am-library.toml"),config);EXPECT_EQ(bytes(world.root/".am/userdata.sqlite"),userdata);
}
TEST(BackupSchedule, JobsRunChecksAgainAfterAnUnrelatedJobFinishes) {
  RecordProperty("req","K-118|K-119|ADR-0030");World world;std::atomic<std::int64_t> now=10000;
  am::application::JobServiceOptions options;options.auto_retries=0;
  options.backup.hooks.clock=[&]{return std::chrono::system_clock::time_point{std::chrono::seconds{now.load()}};};
  options.on_event=[&](const am::jobs::JobEvent& event){if(event.kind==am::jobs::EventKind::finished&&event.job.type=="dev.probe")now=13600;};
  auto service=take(am::application::JobService::open(world.root,options,writable()));auto* state=service.catalog().library().database(DatabaseKind::state);
  am::library::BackupSchedule setting;setting.to=(world.work/"disconnected").generic_string();setting.interval_seconds=3600;take(am::library::set_backup_schedule(state,setting));
  auto db=am::db::Connection::borrow(state);take(db.exec("UPDATE backup_schedule SET last_run=10000,last_success=10000"));
  am::contracts::JobSpec probe;probe.type="dev.probe";take(service.enqueue(probe));
  const auto finished=take(service.run());EXPECT_EQ(finished.processed,2u);EXPECT_EQ(finished.succeeded,1u);EXPECT_EQ(finished.failed,1u);
  const auto observed=*take(am::library::backup_schedule(state));EXPECT_EQ(observed.last_run,13600);EXPECT_EQ(observed.last_success,10000);
  EXPECT_EQ(observed.last_error,"am.backup.target_invalid");EXPECT_EQ(scalar(db,"SELECT count(*) FROM jobs WHERE type='library.backup'"),"1");
}
TEST(BackupSchedule, ManualRetryUpdatesTheSameScheduledAttemptAndRepeatedChecksKeepItsTime) {
  RecordProperty("req","K-118|K-119|ADR-0030");World world;
  auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::state);
  am::db::StateJobStore store(raw);am::library::BackupSchedule setting;setting.to="unused";setting.interval_seconds=3600;
  take(am::library::set_backup_schedule(raw,setting));const auto id=*take(am::library::queue_backup_schedule(raw,10000));
  using State=am::contracts::JobState;take(store.transition(id,State::queued,State::running));take(am::library::backup_schedule_started(raw,id,10000));
  am::contracts::JobPatch failed;failed.error_json="{\"message_id\":\"am.backup.target_invalid\"}";take(store.transition(id,State::running,State::failed,failed));
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,10001)));EXPECT_EQ((*take(am::library::backup_schedule(raw))).last_error,"am.backup.target_invalid");
  take(store.transition(id,State::failed,State::queued));take(store.transition(id,State::queued,State::running));take(am::library::backup_schedule_started(raw,id,10010));
  am::contracts::JobPatch success;success.result_json="{\"exit_code\":0}";take(store.transition(id,State::running,State::succeeded,success));
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,10011)));auto observed=*take(am::library::backup_schedule(raw));
  EXPECT_EQ(observed.last_run,10010);EXPECT_EQ(observed.last_success,10011);EXPECT_EQ(observed.last_failure,10001);EXPECT_FALSE(observed.last_error);
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,10020)));EXPECT_EQ((*take(am::library::backup_schedule(raw))).last_success,10011);
  EXPECT_FALSE(take(am::library::queue_backup_schedule(raw,13610)));EXPECT_TRUE(take(am::library::queue_backup_schedule(raw,13611)));
}
TEST(BackupSchedule, PositionOverflowRollsBackWithoutAJobOrLaunchTimestamp) {
  RecordProperty("req","K-118|ADR-0030");World world;
  auto library=take(am::library::Library::open(world.root,writable()));auto* raw=library.database(DatabaseKind::state);auto db=am::db::Connection::borrow(raw);
  am::db::StateJobStore store(raw);am::contracts::JobSpec original;original.type="dev.probe";take(store.enqueue(original));
  take(db.exec("UPDATE jobs SET position=9223372036854775807"));am::library::BackupSchedule setting;setting.to="unused";setting.interval_seconds=3600;
  take(am::library::set_backup_schedule(raw,setting));const auto refused=am::library::queue_backup_schedule(raw,10000);ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().message_id,"am.jobs.position_overflow");EXPECT_EQ(scalar(db,"SELECT count(*) FROM jobs WHERE type='library.backup'"),"0");
  EXPECT_FALSE((*take(am::library::backup_schedule(raw))).last_run);EXPECT_EQ(scalar(db,"PRAGMA integrity_check"),"ok");
}
} // namespace
