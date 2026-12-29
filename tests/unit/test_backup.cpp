#include <gtest/gtest.h>
#include "fault_world.hpp"
#include "am/services/backup/backup.hpp"
#include "am/application/library_service.hpp"
#include "am/application/match_service.hpp"
#include "am/application/export_service.hpp"
#include "am/automation/command_registry.hpp"
#include "fault_sink.hpp"
#include <set>
#include <filesystem>
#include <system_error>
#include "am/foundation/uuid.hpp"

namespace {
using namespace fault_test;
namespace backup = am::backup;
backup::BackupOptions options() { backup::BackupOptions value; value.storage = writable(); return value; }
fs::path output(const backup::Outcome& value) { const auto text = value.value.at("path").get<std::string>(); return fs::path(std::u8string(text.begin(),text.end())); }
Json manifest(const fs::path& path) { return Json::parse(bytes(path / "backup-manifest.json")); }
std::optional<am::Error> publication_unavailable(const fs::path& directory) {
  auto checked=backup::probe_directory_publication(directory);
  if(!checked && checked.error().code==am::Errc::unsupported && checked.error().message_id=="am.backup.target_unsupported")
    return checked.error();
  take(std::move(checked));return {};
}
#define REQUIRE_DIRECTORY_PUBLICATION(directory) do { \
  const auto unavailable=publication_unavailable(directory); \
  if(unavailable) { GTEST_SKIP()<<"Measured directory publication is unsupported: "<<unavailable->ctx.detail; } \
} while(false)
std::map<std::string,am::asset_zip::Sha256Digest> tree_hashes(const fs::path& root) {
  std::map<std::string,am::asset_zip::Sha256Digest> result;
  for(const auto& file:fs::recursive_directory_iterator(root))if(file.is_regular_file())
    result.emplace(file.path().lexically_relative(root).generic_string(),hash(file.path()));
  return result;
}
TEST(Backup, RestoreNoticeOnlyListsDirectDirectoriesWithCanonicalNames) {
  RecordProperty("req", "K-119|ADR-0030");
  World w;
  const auto folder = [&] { return w.work / (".am-restore-" + am::Uuid::v4().to_string()); };
  const auto possible = folder();
  fs::create_directory(possible);
  write(possible / "foreign", "keep");
  fs::create_directory(possible / folder().filename());
  fs::create_directory(w.work / ".am-restore-unrelated");
  fs::create_directory(w.work / (folder().filename().string() + ".old"));
  write(folder(), "file");
  std::error_code ec;
  fs::create_directory_symlink(possible, folder(), ec); // May require privileges on Windows.
  const auto notices = backup::possible_restore_folders(w.work / "target");
  ASSERT_EQ(notices.size(), 1U);
  EXPECT_EQ(notices.front().path, possible);
  EXPECT_TRUE(notices.front().modified_utc.ends_with("Z"));
  EXPECT_EQ(bytes(possible / "foreign"), "keep");
  EXPECT_TRUE(backup::possible_restore_folders(w.work / "missing" / "target").empty());
}
TEST(Backup, FullRestoreKeepsConflictingAliasesAndWarns) {
  RecordProperty("req", "K-118|K-119|ADR-0052");
  World w;
  REQUIRE_DIRECTORY_PUBLICATION(w.work);
  {
    auto lib = take(am::library::Library::open(w.root, writable()));
    auto db = am::db::Connection::borrow(lib.database(am::library::DatabaseKind::userdata));
    take(db.exec("INSERT INTO tag_dict VALUES('PLA','First',NULL,'2020'),('Other','Second',NULL,'2021');"
                 "INSERT INTO tag_aliases VALUES('pla','Other')"));
  }
  const auto dest = w.work / "copies";
  fs::create_directory(dest);
  const auto source = output(take(backup::create(w.root, dest, options())));
  const auto before = tree_hashes(source);
  const auto target = w.work / "restored";
  backup::RestoreOptions restore;
  restore.storage = writable();
  auto outcome = take(am::application::restore_backup(source, target, restore));
  ASSERT_EQ(outcome.status, am::application::ExitCode::success) << outcome.value;
  const auto& warnings = outcome.value.at("warnings");
  EXPECT_TRUE(std::any_of(warnings.begin(), warnings.end(), [](const auto& warning) {
    return warning.at("message_id") == "am.metadata.alias_conflict" && warning.at("detail") == "pla -> other, pla";
  }));
  auto db = take(am::db::Connection::open(target / ".am/userdata.sqlite", true));
  auto q = take(db.prepare("SELECT tag,display FROM tag_dict ORDER BY tag"));
  for (auto [tag,display] : {std::pair{"Other","Second"}, std::pair{"PLA","First"}}) {
    ASSERT_EQ(take(q.step()), am::db::Step::row);
    EXPECT_EQ(take(q.text(0)), tag);
    EXPECT_EQ(take(q.text(1)), display);
  }
  EXPECT_EQ(take(q.step()), am::db::Step::done);
  auto a = take(db.prepare("SELECT alias,tag FROM tag_aliases"));
  ASSERT_EQ(take(a.step()), am::db::Step::row);
  EXPECT_EQ(take(a.text(0)), "pla");
  EXPECT_EQ(take(a.text(1)), "Other");
  EXPECT_EQ(take(a.step()), am::db::Step::done);
  EXPECT_EQ(tree_hashes(source), before);
  EXPECT_EQ(hash(asset_path(target, w.asset.ref.asset_id)), hash(w.zip()));
}

TEST(Backup, PublicationProbeRefusesUnsupportedTargetsBeforeCopyWithoutResidue) {
  RecordProperty("req","K-118|K-119|K-120|ADR-0030");
  World world;const auto dest=world.work/"copies";fs::create_directory(dest);
  const auto before=tree_hashes(world.root);
  const auto start=std::chrono::steady_clock::now();
  const auto unavailable=publication_unavailable(dest);
  RecordProperty("probe_ms",static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count()));
  EXPECT_TRUE(fs::is_empty(dest));EXPECT_EQ(tree_hashes(world.root),before);
  if(!unavailable) { RecordProperty("publication","supported");return; }
  RecordProperty("publication",unavailable->ctx.detail);
  ASSERT_TRUE(unavailable->cause);EXPECT_EQ(unavailable->cause->message_id,"am.storage.publish_unsupported");
  EXPECT_NE(unavailable->ctx.detail.find("errno="),std::string::npos);
  auto o=options();int opened=0;int copy_points=0;
  o.hooks.on_open=[&](const fs::path&,bool){++opened;};
  o.hooks.point=[&](backup::Point,const fs::path&,std::uint64_t)->am::Result<void>{++copy_points;return {};};
  const auto refused=take(am::application::backup_library(world.root,dest,o));
  EXPECT_EQ(refused.status,am::application::ExitCode::operation_failed);
  EXPECT_EQ(refused.value["error"]["message_id"],"am.backup.target_unsupported");
  EXPECT_EQ(refused.value["error"]["cause"]["message_id"],"am.storage.publish_unsupported");
  EXPECT_EQ(opened,0);EXPECT_EQ(copy_points,0);EXPECT_TRUE(fs::is_empty(dest));EXPECT_EQ(tree_hashes(world.root),before);
  const auto source=world.work/"unread-backup";write(source/"backup-manifest.json","Not read before the target probe");
  const auto source_before=tree_hashes(source);const auto target=world.work/"restored";
  backup::RestoreOptions r;r.storage=writable();r.hooks=o.hooks;
  const auto restored=take(am::application::restore_backup(source,target,r));
  EXPECT_EQ(restored.status,am::application::ExitCode::operation_failed);
  EXPECT_EQ(restored.value["error"]["message_id"],"am.backup.target_unsupported");
  EXPECT_EQ(restored.value["error"]["cause"]["message_id"],"am.storage.publish_unsupported");
  EXPECT_EQ(opened,0);EXPECT_EQ(copy_points,0);EXPECT_FALSE(fs::exists(target));EXPECT_EQ(tree_hashes(source),source_before);
  for(const auto& entry:fs::directory_iterator(world.work)) {
    EXPECT_FALSE(entry.path().filename().string().starts_with(".am-backup-probe-"));
    EXPECT_FALSE(entry.path().filename().string().starts_with(".am-restore-"));
  }
}
// A4-011: replacing the source TOML after verification cannot affect init.
TEST(Backup, AuditA4011UsesVerifiedConfig) {
  RecordProperty("req","K-119");World w;REQUIRE_DIRECTORY_PUBLICATION(w.work);
  const auto dest=w.work/"copies";fs::create_directory(dest);
  const auto source=output(take(backup::create(w.root,dest,options())));
  auto original=bytes(w.root/"am-library.toml");
  fs::path input;
  auto observe=[&](const fs::path& path,bool writing){
    if(!writing || path.filename()!="userdata.sqlite")return;
    input=path.parent_path();
    EXPECT_EQ(input.parent_path(),w.work);
    const auto name=input.filename().string();
    constexpr std::string_view prefix=".am-restore-";
    ASSERT_TRUE(name.starts_with(prefix));
    EXPECT_TRUE(am::Uuid::parse_canonical(name.substr(prefix.size())));
  };
  backup::VerifyOptions trial;trial.storage=writable();trial.level=backup::Level::trial;
  trial.work=w.work/"trial";trial.hooks.on_open=observe;
  EXPECT_EQ(take(backup::verify(source,trial)).status,backup::Status::success);
  EXPECT_FALSE(input.empty());EXPECT_FALSE(fs::exists(input));
  input.clear();
  backup::RestoreOptions r;r.storage=writable();
  r.hooks.on_open=observe;
  r.hooks.point=[&](backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==backup::Point::restore_temporary_created)write(source/"library/am-library.toml",original+"\n# changed\n");
    return {};
  };
  take(backup::restore(source,w.work/"out",r));
  EXPECT_FALSE(input.empty());EXPECT_FALSE(fs::exists(input));
  EXPECT_EQ(bytes(w.work/"out/am-library.toml"),original);
}

// A4-012: refuse late entries, restore an empty directory on rename failure.
TEST(Backup, AuditA4012LateDestinations) {
  RecordProperty("req","K-119");World w;REQUIRE_DIRECTORY_PUBLICATION(w.work);
  const auto dest=w.work/"copies";fs::create_directory(dest);
  const auto source=output(take(backup::create(w.root,dest,options())));
  for(int mode=0;mode<6;++mode) {
    const auto target=w.work/("target"+std::to_string(mode));
    if(mode>=3)fs::create_directory(target);
    backup::RestoreOptions r;r.storage=writable();
    r.hooks.point=[&](backup::Point p,const fs::path&,std::uint64_t)->am::Result<void>{
      if(p==backup::Point::restore_before_publish) {
        if(mode==0||mode==2)write(target,"");
        if(mode==1)fs::create_directory(target);
        if(mode==3){fs::remove(target);write(target,"");}
        if(mode==4)write(target/"keep","foreign");
      }
      return {};
    };
    if(mode==5)r.hooks.before_restore_rename=[]()->am::Result<void>{return am::Error::make(am::Errc::io_error,"Injected rename error");};
    if(mode==2) {
      backup::VerifyOptions v;v.storage=writable();v.level=backup::Level::trial;v.work=target;v.hooks=r.hooks;
      EXPECT_FALSE(backup::verify(source,v));
    } else EXPECT_FALSE(backup::restore(source,target,r))<<mode;
    if(mode==4)EXPECT_EQ(bytes(target/"keep"),"foreign");
    else if(mode==1||mode==5)EXPECT_TRUE(fs::is_directory(target)&&fs::is_empty(target));
    else EXPECT_TRUE(fs::is_regular_file(target)&&fs::is_empty(target));
  }
  for(const auto& e:fs::directory_iterator(w.work))EXPECT_FALSE(e.path().filename().string().starts_with(".am-restore-"));
}

// A4-013: pre-rename directory flush order and injected failures.
TEST(Backup, AuditA4013FlushStageBottomUp) {
  RecordProperty("req","K-118|ADR-0030");World w;REQUIRE_DIRECTORY_PUBLICATION(w.work);
  const auto dest=w.work/"copies";fs::create_directory(dest);
  const auto shard=w.asset.ref.asset_id.substr(34);
  for(int mode:{0,1,2}) {
    auto o=options();std::vector<fs::path> seen;
    o.hooks.before_directory_sync=[&](const fs::path& p)->am::Result<void>{
      seen.push_back(p);
      if((mode==1&&p.filename()==shard)||(mode==2&&p.extension()==".partial"))
        return am::Error::make(am::Errc::io_error,"Injected directory flush failure");
      return {};
    };
    auto result=backup::create(w.root,dest,o);
    if(mode==0) {
      ASSERT_TRUE(result);ASSERT_GE(seen.size(),6u);
      EXPECT_EQ(seen.back(),dest);
      const auto stage=seen[seen.size()-2];EXPECT_EQ(stage.extension(),".partial");
      for(const auto& p:{stage/"library/assets"/shard,stage/"library/assets",stage/"library/.am",stage/"library",stage}) {
        const auto it=std::find(seen.begin(),seen.end(),p);
        EXPECT_LT(it,std::find(seen.begin(),seen.end(),p.parent_path()));
      }
    } else EXPECT_FALSE(result);
    EXPECT_EQ(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}),1);
  }
}

// A4-016: state is newly initialized and never restores a schedule.
TEST(Backup, AuditA4016FreshCurrentState) {
  RecordProperty("req","K-119");World w;REQUIRE_DIRECTORY_PUBLICATION(w.work);
  const auto dest=w.work/"copies";fs::create_directory(dest);
  take(backup::set_schedule(w.root,dest,"1h",options()));
  const auto source=output(take(backup::create(w.root,dest,options())));
  backup::RestoreOptions r;r.storage=writable();const auto target=w.work/"restored";fs::create_directory(target);
  take(backup::restore(source,target,r));
  auto db=take(am::db::Connection::open(target/".am/state.sqlite"));
  auto q=take(db.prepare("PRAGMA user_version"));ASSERT_EQ(take(q.step()),am::db::Step::row);
  EXPECT_EQ(q.integer(0),am::db::state_schema_version);
  auto rows=take(db.prepare("SELECT count(*) FROM backup_schedule"));ASSERT_EQ(take(rows.step()),am::db::Step::row);
  EXPECT_EQ(rows.integer(0),0);
}

TEST(Backup, CopiesRestoresAndTrialsWithoutChangingZipOrUserdata) {
  RecordProperty("req", "K-40|K-118|K-119|K-120|ADR-0030");
  World world;
  REQUIRE_DIRECTORY_PUBLICATION(world.work);
  write(world.root / ".am/cache/features.sqlite", "Derived feature cache must not enter backups.");
  const auto before = bytes(world.zip()), config = bytes(world.root / "am-library.toml");
  const auto dest = world.work / "copies"; fs::create_directory(dest);
  const auto copied = take(backup::create(world.root,dest,options()));
  ASSERT_EQ(copied.status,backup::Status::success);
  const auto path = output(copied); const auto plan = manifest(path);
  EXPECT_EQ(plan["completeness"],"complete"); EXPECT_EQ(plan["assets"].size(),1);
  EXPECT_EQ(plan["assets"][0]["source_check"],"not_checked");
  EXPECT_FALSE(fs::exists(path / "library/.am/index.sqlite"));
  EXPECT_FALSE(fs::exists(path / "library/.am/state.sqlite"));
  EXPECT_FALSE(fs::exists(path / "library/.am/cache/features.sqlite"));
  EXPECT_EQ(bytes(world.zip()),before); EXPECT_EQ(bytes(path / "library/am-library.toml"),config);
  backup::RestoreOptions restoring; restoring.storage = writable();
  const auto restored = world.work / "restored";
  auto result = take(backup::restore(path,restored,restoring));
  EXPECT_EQ(result.status,backup::Status::success);
  EXPECT_EQ(bytes(asset_path(restored,world.asset.ref.asset_id)),before);
  EXPECT_EQ(bytes(restored / "am-library.toml"),config);
  EXPECT_FALSE(fs::exists(restored / ".am/cache/features.sqlite"));
  {
    auto catalog = take(am::catalog::Catalog::open(restored,writable()));
    EXPECT_FALSE(take(catalog.indexer().rebuild_required()));
    am::catalog::LibraryVerifyOptions checking; checking.level=am::catalog::LibraryVerifyLevel::full;
    const auto verified=take(catalog.verify(checking)); EXPECT_EQ(verified.corrupt,0); EXPECT_EQ(verified.unreadable,0);
    auto db=am::db::Connection::borrow(catalog.library().database(am::library::DatabaseKind::userdata));
    auto query=take(db.prepare("SELECT name FROM collections WHERE coll_id='confirmed'"));
    ASSERT_EQ(take(query.step()),am::db::Step::row); EXPECT_EQ(take(query.text(0)),"Favorite");
  }
  backup::VerifyOptions trial; trial.storage=writable(); trial.level=backup::Level::trial; trial.work=world.work / "trial";
  auto checked=take(backup::verify(path,trial));
  EXPECT_EQ(checked.status,backup::Status::success) << checked.value.dump(); EXPECT_FALSE(fs::exists(trial.work));
}
TEST(Backup, TargetsSpaceAndCancellationNeverChangePublishedCopies) {
  RecordProperty("req","K-118|K-120|ADR-0030");
  World world; const auto dest=world.work / "copies"; fs::create_directory(dest);
  REQUIRE_DIRECTORY_PUBLICATION(dest);
  auto o=options(); o.hooks.clock=[] {return std::chrono::system_clock::time_point(std::chrono::seconds(1795910400));};
  auto first=output(take(backup::create(world.root,dest,o))); const auto before=bytes(first / "backup-manifest.json");
  auto second=output(take(backup::create(world.root,dest,o))); EXPECT_NE(first,second); EXPECT_TRUE(second.filename().string().ends_with("-2"));
  o.hooks.available_space=[](const fs::path&){return 0ULL;};
  auto no_space=backup::create(world.root,dest,o); ASSERT_FALSE(no_space); EXPECT_EQ(no_space.error().code,am::Errc::insufficient_space);
  EXPECT_EQ(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}),2);
  o=options();o.hooks.point=[](backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==backup::Point::before_publish) return am::Error::make(am::Errc::unsupported,"Late target failure").id("am.backup.target_unsupported")
      .caused_by(am::Error::make(am::Errc::unsupported,"Injected primitive failure").id("am.storage.publish_unsupported"));
    return {};};
  const auto late=backup::create(world.root,dest,o);ASSERT_FALSE(late);EXPECT_EQ(late.error().message_id,"am.backup.target_unsupported");
  EXPECT_EQ(bytes(first/"backup-manifest.json"),before);EXPECT_EQ(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}),2);
  o=options(); std::stop_source stop; o.stop=stop.get_token();
  o.hooks.point=[&](backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{if(point==backup::Point::zip_block)stop.request_stop();return {};};
  auto cancelled=backup::create(world.root,dest,o); ASSERT_FALSE(cancelled); EXPECT_EQ(cancelled.error().code,am::Errc::cancelled);
  EXPECT_EQ(bytes(first / "backup-manifest.json"),before);
  EXPECT_EQ(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}),2);
  EXPECT_FALSE(backup::create(world.root,world.root,options()));
  EXPECT_FALSE(backup::create(world.root,world.work,options()));
  write(world.work / "occupied/keep","keep"); backup::RestoreOptions r; r.storage=writable();
  EXPECT_FALSE(backup::restore(first,world.work / "occupied",r)); EXPECT_EQ(bytes(world.work / "occupied/keep"),"keep");
}
TEST(Backup, UnreadableAssetIsPartialButDamagedPayloadIsCopiedExactly) {
  RecordProperty("req","K-118|K-119|ADR-0030");
  World world; const auto dest=world.work / "copies"; fs::create_directory(dest);
  REQUIRE_DIRECTORY_PUBLICATION(dest);
  std::uint64_t offset=0;
  {
    auto library=take(am::library::Library::open(world.root,writable()));
    auto snap=take(library.assets().snapshot(world.asset.ref));
    ASSERT_GT(snap.archive().entries().size(),1);
    const auto& entry=snap.archive().entries()[1]; offset=entry.data_offset+entry.compressed_size/2;
  }
  auto damaged=bytes(world.zip()); damaged.at(static_cast<std::size_t>(offset))^=0x01; write(world.zip(),damaged);
  const auto ordinary=take(backup::create(world.root,dest,options()));
  ASSERT_EQ(ordinary.status,backup::Status::success);
  auto plan=manifest(output(ordinary)); EXPECT_EQ(plan["assets"][0]["source_check"],"not_checked");
  const auto relative=plan["assets"][0]["path"].get<std::string>(); EXPECT_EQ(bytes(output(ordinary)/relative),damaged);
  auto o=options(); o.verify_source=true;
  const auto checked=take(backup::create(world.root,dest,o)); EXPECT_EQ(checked.status,backup::Status::partial);
  plan=manifest(output(checked)); EXPECT_EQ(plan["completeness"],"complete"); EXPECT_EQ(plan["assets"][0]["source_check"],"failed");
  EXPECT_EQ(bytes(output(checked)/relative),damaged);
  EXPECT_EQ(take(backup::verify(output(checked))).status,backup::Status::partial);
  backup::VerifyOptions trial; trial.storage=writable(); trial.level=backup::Level::trial; trial.work=world.work/"known-damaged-trial";
  const auto known=take(backup::verify(output(checked),trial)); EXPECT_EQ(known.status,backup::Status::partial)<<known.value.dump();
  write(world.zip(),"Unreadable ZIP");
  const auto partial=take(backup::create(world.root,dest,options())); EXPECT_EQ(partial.status,backup::Status::partial);
  plan=manifest(output(partial)); EXPECT_EQ(plan["completeness"],"partial"); EXPECT_EQ(plan["assets"].size(),0); EXPECT_EQ(plan["failed"].size(),1);
  backup::RestoreOptions r; r.storage=writable(); EXPECT_FALSE(backup::restore(output(partial),world.work/"denied",r));
  r.allow_partial=true; EXPECT_TRUE(backup::restore(output(partial),world.work/"allowed",r));
}
TEST(Backup, VerificationLevelsAndHostilePathsAreIndependent) {
  RecordProperty("req","K-118|K-119|ADR-0030");
  World world; const auto dest=world.work/"copies";fs::create_directory(dest);
  REQUIRE_DIRECTORY_PUBLICATION(dest);
  const auto copy=output(take(backup::create(world.root,dest,options())));
  const auto original=bytes(copy/"backup-manifest.json"); const auto plan=manifest(copy);
  const auto zip=copy/plan["assets"][0]["path"].get<std::string>(); auto zip_bytes=bytes(zip);
  auto bad=plan;bad["assets"][0]["path"]="../escape.zip";write(copy/"backup-manifest.json",bad.dump());
  backup::VerifyOptions o; int opens=0;o.hooks.on_open=[&](const fs::path& p,bool){if(p.filename()!="backup-manifest.json")++opens;};
  EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::check_failed);EXPECT_EQ(opens,0);
  write(copy/"backup-manifest.json",original);
  fs::remove(zip);o.level=backup::Level::copied; EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::check_failed);
  write(zip,zip_bytes);zip_bytes.at(zip_bytes.size()/2)^=1;write(zip,zip_bytes);
  EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::success);
  o.level=backup::Level::content; EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::check_failed);
  // A same-size, structurally valid payload change is invisible to V1 alone.
  std::uint64_t offset=0;
  {
    auto archive=take(am::asset_zip::ZipArchive::open(take(am::asset_zip::file_source(world.zip()))));
    offset=archive.entries()[1].data_offset+archive.entries()[1].compressed_size/2;
  }
  zip_bytes=bytes(world.zip());zip_bytes.at(static_cast<std::size_t>(offset))^=1;write(zip,zip_bytes);
  o.level=backup::Level::structure;EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::success);
  o.level=backup::Level::content;EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::check_failed);
  zip_bytes.resize(zip_bytes.size()-16);write(zip,zip_bytes);
  bad=plan;bad["assets"][0]["size"]=std::to_string(zip_bytes.size());write(copy/"backup-manifest.json",bad.dump());
  o.level=backup::Level::copied;EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::success);
  o.level=backup::Level::structure;EXPECT_EQ(take(backup::verify(copy,o)).status,backup::Status::check_failed);
}
TEST(Backup, TrashNewerMinorWalAndAuditComposition) {
  RecordProperty("req","K-118|K-119|ADR-0030");
  World world;
  REQUIRE_DIRECTORY_PUBLICATION(world.work);
  std::string trash_id,newer_id;
  {
    auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
    const auto extra=take(catalog.create(request(world.source,"Trash fixture"))).change;
    trash_id=extra.ref.asset_id;take(catalog.trash(extra.ref));
    const auto imported=take(catalog.import_ready({fs::path(AM_GOLDEN_FIXTURES)/"pos-newer-minor/asset.zip",{},{}}));
    newer_id=imported.ref.asset_id;
  }
  auto live=take(am::db::Connection::open(world.root/".am/userdata.sqlite"));
  take(live.exec("PRAGMA journal_mode=WAL;PRAGMA wal_autocheckpoint=0;INSERT INTO collections(coll_id,name,kind,created_at) VALUES('backup-wal','WAL row','favorites','2026-11-29T00:00:00Z')"));
  ASSERT_GT(fs::file_size(world.root/".am/userdata.sqlite-wal"),0);
  const auto dest=world.work/"copies";fs::create_directory(dest);
  auto o=options();o.verify_source=true;
  const auto copied=take(backup::create(world.root,dest,o));EXPECT_EQ(copied.status,backup::Status::success);
  const auto path=output(copied);const auto plan=manifest(path);ASSERT_EQ(plan["assets"].size(),3);
  std::set<std::string> expected{"backup-manifest.json","library/am-library.toml","library/.am/userdata.sqlite"};
  for(const auto& record:plan["assets"]) {
    const auto relative=record["path"].get<std::string>();expected.insert(relative);
    const auto source=world.root/fs::path(relative).lexically_relative("library");
    EXPECT_EQ(bytes(source),bytes(path/relative));
    if(record["asset_id"]==newer_id) { EXPECT_EQ(record["source_check"],"partial"); }
  }
  std::set<std::string> actual;for(const auto& e:fs::recursive_directory_iterator(path))if(e.is_regular_file())actual.insert(e.path().lexically_relative(path).generic_string());
  EXPECT_EQ(actual,expected);
  auto copied_db=take(am::db::Connection::open(path/"library/.am/userdata.sqlite",true));
  auto row=take(copied_db.prepare("SELECT name FROM collections WHERE coll_id='backup-wal'"));ASSERT_EQ(take(row.step()),am::db::Step::row);EXPECT_EQ(take(row.text(0)),"WAL row");
  o.include_trash=false;const auto without=manifest(output(take(backup::create(world.root,dest,o))));EXPECT_EQ(without["assets"].size(),2);EXPECT_FALSE(without["trash_included"].get<bool>());
  {
    auto catalog=take(am::catalog::Catalog::open(world.root,writable()));
    const auto logs=take(catalog.operation_log().query());int backups=0;
    for(const auto& log:logs)if(log.code=="backup"){++backups;EXPECT_EQ(log.message.find(dest.string()),std::string::npos);ASSERT_TRUE(log.detail_json);}
    EXPECT_EQ(backups,2);
  }
  backup::RestoreOptions r;r.storage=writable();const auto restored=world.work/"restored";take(backup::restore(path,restored,r));
  EXPECT_TRUE(fs::exists(restored/"trash"/(trash_id+".zip")));EXPECT_FALSE(fs::exists(asset_path(restored,trash_id)));
}
TEST(Backup, EnospcDuringWriteAndStrictOrphanCleanup) {
  RecordProperty("req","K-118|K-120|ADR-0030");
  World world;const auto dest=world.work/"copies";fs::create_directory(dest);
  REQUIRE_DIRECTORY_PUBLICATION(dest);
  const auto old=output(take(backup::create(world.root,dest,options())));const auto unchanged=bytes(old/"backup-manifest.json");
  auto o=options();o.hooks.create_sink=[](const fs::path& path)->am::Result<std::shared_ptr<am::asset_zip::RandomAccessSink>>{
    auto sink=std::make_shared<FullSink>();sink->inner=take(am::asset_zip::file_sink(path));return std::static_pointer_cast<am::asset_zip::RandomAccessSink>(sink);};
  auto full=backup::create(world.root,dest,o);ASSERT_FALSE(full);EXPECT_EQ(full.error().code,am::Errc::insufficient_space);EXPECT_TRUE(full.error().allows(am::ErrorAction::free_space));
  EXPECT_EQ(std::distance(fs::directory_iterator(dest),fs::directory_iterator{}),1);EXPECT_EQ(bytes(old/"backup-manifest.json"),unchanged);
  const auto aged=dest/(".am-backup-"+am::Uuid::v4().to_string()+".partial"),young=dest/(".am-backup-"+am::Uuid::v4().to_string()+".partial"),unknown=dest/".am-backup-not-an-id.partial";
  fs::create_directory(aged);fs::create_directory(young);fs::create_directory(unknown);
  fs::last_write_time(aged,fs::file_time_type::clock::now()-std::chrono::hours(48));
  fs::last_write_time(unknown,fs::file_time_type::clock::now()-std::chrono::hours(48));
  const auto result=take(backup::create(world.root,dest,options()));EXPECT_EQ(result.value["orphans_removed"],1);
  EXPECT_FALSE(fs::exists(aged));EXPECT_TRUE(fs::exists(young));EXPECT_TRUE(fs::exists(unknown));EXPECT_EQ(bytes(old/"backup-manifest.json"),unchanged);
}
TEST(Backup, RegistryPermissionsAndApplicationExitCodes) {
  RecordProperty("req","K-118|K-119|K-120|ADR-0030");
  World world;const auto dest=world.work/"copies";fs::create_directory(dest);
  REQUIRE_DIRECTORY_PUBLICATION(dest);
  am::automation::CommandRegistry registry;backup::CommonOptions common;common.storage=writable();take(am::application::register_backup_commands(registry,common));
  const Json args{{"library",world.root.generic_string()},{"to",dest.generic_string()}};
  am::contracts::CommandInvocation invocation;invocation.args_json=args.dump();
  auto denied=registry.invoke_as("am.library.backup",invocation,am::contracts::CommandPermission::read);ASSERT_FALSE(denied);EXPECT_EQ(denied.error().code,am::Errc::permission_denied);EXPECT_TRUE(fs::is_empty(dest));
  const auto result=Json::parse(take(registry.invoke("am.library.backup",invocation)));ASSERT_EQ(result["exit_code"],0)<<result.dump();
  invocation.args_json=Json{{"backup",result["path"]}}.dump();
  EXPECT_EQ(Json::parse(take(registry.invoke_as("am.library.verify-backup",invocation,am::contracts::CommandPermission::read)))["exit_code"],0);
  EXPECT_EQ(registry.find("am.library.restore-backup")->permission,am::contracts::CommandPermission::modify);
  backup::BackupOptions o=options();o.hooks.available_space=[](const fs::path&){return 0ULL;};
  const auto full=take(am::application::backup_library(world.root,dest,o));EXPECT_EQ(full.status,am::application::ExitCode::operation_failed);EXPECT_TRUE(full.value["error"].contains("actions"));
}
TEST(Backup, ConfigAndUserdataCorruptionAbortWithoutPublication) {
  RecordProperty("req","K-118|ADR-0030");
  World world;const auto dest=world.work/"copies";fs::create_directory(dest);
  const auto config=bytes(world.root/"am-library.toml");write(world.root/"am-library.toml","Invalid TOML [[");
  EXPECT_FALSE(backup::create(world.root,dest,options()));EXPECT_TRUE(fs::is_empty(dest));
  write(world.root/"am-library.toml",config);write(world.root/".am/userdata.sqlite","Damaged SQLite");
  EXPECT_FALSE(backup::create(world.root,dest,options()));EXPECT_TRUE(fs::is_empty(dest));
  EXPECT_TRUE(fs::exists(world.zip()));
}
TEST(RelationsPreservation, RealRevisionRebuildCopyExportAndFullBackupRestore) {
  RecordProperty("req", "K-45|K-46|K-47");
  World world;
  REQUIRE_DIRECTORY_PUBLICATION(world.work);
  std::string second;
  {
    auto catalog = take(am::catalog::Catalog::open(world.root, writable()));
    second = take(catalog.create(request(world.source, "Second"))).change.ref.asset_id;
  }
  std::array<std::string, 2> pair{world.asset.ref.asset_id, second};
  if (pair[1] < pair[0]) std::swap(pair[0], pair[1]);
  auto hashes = [&] { return tree_hashes(world.root / "assets"); };
  const auto before = hashes();
  am::match::RelationsOptions set;
  set.action = "set";
  set.kind = "not_duplicate";
  set.pairs = {pair};
  take(am::application::relations_library(world.root, set, {}, {}, writable()));
  am::match::ReviewOptions save;
  save.action = "save";
  save.name = "Saved";
  save.cursor = pair;
  take(am::application::review_library(world.root, save, {}, writable()));
  EXPECT_EQ(hashes(), before);
  auto list = [&](const fs::path& root) {
    std::vector<am::match::Json> rows;
    am::match::RelationsOptions o;
    o.action = "list";
    take(am::application::relations_library(root, o, [&](const auto& row) -> am::Result<void> {
      rows.push_back(row);
      return {};
    }));
    return rows;
  };
  ASSERT_EQ(list(world.root).size(), 1u);
  EXPECT_EQ(list(world.root)[0]["state"], "current");
  const auto userdata = hash(world.root / ".am/userdata.sqlite");
  {
    auto catalog = take(am::catalog::Catalog::open(world.root, writable()));
    take(catalog.indexer().rebuild());
  }
  EXPECT_EQ(hash(world.root / ".am/userdata.sqlite"), userdata);
  EXPECT_EQ(hashes(), before);
  {
    auto catalog = take(am::catalog::Catalog::open(world.root, writable()));
    am::repository::SetMetadata metadata;
    metadata.field = "title";
    metadata.value.emplace("Updated");
    am::repository::ChangeRequest change;
    change.ref = world.asset.ref;
    change.expected_rev = 1;
    change.ops.push_back(metadata);
    take(catalog.change(change));
  }
  EXPECT_EQ(list(world.root)[0]["state"], "stale");
  take(am::application::relations_library(world.root, set, {}, {}, writable()));
  EXPECT_EQ(list(world.root)[0]["state"], "current");
  const auto copies = world.work / "copies";
  fs::create_directory(copies);
  const auto copied = take(backup::create(world.root, copies, options()));
  backup::RestoreOptions restore;
  restore.storage = writable();
  const auto restored = world.work / "restored";
  take(backup::restore(output(copied), restored, restore));
  auto restored_rows = list(restored);
  ASSERT_EQ(restored_rows.size(), 1u);
  EXPECT_EQ(restored_rows[0]["kind"], "not_duplicate");
  EXPECT_EQ(restored_rows[0]["state"], "current");
  std::size_t reviews = 0;
  am::match::ReviewOptions review_list;
  review_list.action = "list";
  take(am::application::review_library(restored, review_list, [&](const auto&) -> am::Result<void> {
    ++reviews;
    return {};
  }));
  EXPECT_EQ(reviews, 1u);
  const auto current_zip = bytes(world.zip());
  {
    auto catalog = take(am::catalog::Catalog::open(world.root, writable()));
    const auto copy = take(catalog.copy_independent({world.asset.ref, {}, {}}));
    EXPECT_EQ(list(world.root).size(), 1u);
    const auto copy_bytes = bytes(asset_path(world.root, copy.copy.ref.asset_id));
    EXPECT_EQ(copy_bytes.find("not_duplicate"), std::string::npos);
    EXPECT_EQ(copy_bytes.find("dedup_reviews"), std::string::npos);
  }
  EXPECT_EQ(bytes(world.zip()), current_zip);
  const auto exported = world.work / "exported";
  fs::create_directory(exported);
  am::application::ExportOptions exporting;
  exporting.library = writable();
  exporting.request.asset_ids = {world.asset.ref.asset_id};
  exporting.request.target_dir = exported;
  take(am::application::export_assets(world.root, exporting));
  std::size_t exported_count = 0;
  for (const auto& file : fs::directory_iterator(exported))
    if (file.path().extension() == ".zip") {
      ++exported_count;
      EXPECT_EQ(bytes(file.path()), current_zip);
    }
  EXPECT_EQ(exported_count, 1u);
}
}  // namespace
