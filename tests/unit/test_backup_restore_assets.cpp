#include "../support/repository_callbacks.hpp"
#include <gtest/gtest.h>
#include <algorithm>
#include <sqlite3.h>
#include "fault_world.hpp"
#include "am/services/backup/backup.hpp"
#include "am/services/backup/preview.hpp"
#include "am/storage/library/backup.hpp"
#include "am/application/library_service.hpp"
#include "am/automation/command_registry.hpp"
#include "am/application/logging.hpp"

namespace {
using namespace fault_test;
namespace backup=am::backup;
std::string hexhash(const fs::path& p){std::string out;constexpr char digits[]="0123456789abcdef";for(auto b:hash(p)){const auto v=std::to_integer<unsigned>(b);out+=digits[v>>4];out+=digits[v&15];}return out;}
// A closed synthetic backup fixture needs no directory publication capability.
fs::path fixture(World& w) {
  const auto root=w.work/"backup";fs::create_directories(root/"library/.am");
  auto l=take(am::library::Library::open(w.root,writable()));
  Json manifest={{"format","am-backup"},{"version",1},{"library_id",l.config().library_id},{"created_at","2026-11-29T00:00:00Z"},
    {"application_version","test"},{"mode","full"},{"trash_included",true},{"completeness","complete"},{"failed",Json::array()},{"assets",Json::array()}};
  for(const auto& e:fs::recursive_directory_iterator(w.root/"assets"))if(e.path().extension()==".zip") {
    const auto id=e.path().stem().string();auto snap=take(l.assets().snapshot({l.config().library_id,id}));
    const auto rel="library/assets/"+id.substr(34)+"/"+id+".zip";write(root/rel,bytes(e.path()));
    manifest["assets"].push_back({{"asset_id",id},{"placement","assets"},{"path",rel},{"revision",snap.revision()},
      {"manifest_sha256",snap.base().manifest_sha256},{"size",std::to_string(fs::file_size(e.path()))},{"sha256",hexhash(e.path())},{"source_check","not_checked"}});
  }
  write(root/"library/am-library.toml",bytes(w.root/"am-library.toml"));
  take(am::library::backup_database(l.database(am::library::DatabaseKind::userdata),root/"library/.am/userdata.sqlite"));
  for(const auto kind:{"config","userdata"}) {
    const auto rel=std::string(kind)=="config"?"library/am-library.toml":"library/.am/userdata.sqlite";
    manifest[kind]={{"path",rel},{"size",std::to_string(fs::file_size(root/rel))},{"sha256",hexhash(root/rel)}};
    if(std::string(kind)=="userdata")manifest[kind]["schema_version"]=take(am::library::inspect_userdata(root/rel)).schema_version;
  }
  take(backup::parse_manifest(manifest.dump()));write(root/"backup-manifest.json",manifest.dump());return root;
}
backup::RestoreAssetsOptions options(){backup::RestoreAssetsOptions o;o.storage=writable();o.all=true;return o;}
void change(World& w){auto c=take(am::catalog::Catalog::open(w.root,writable()));am::repository::ChangeRequest r;r.ref=w.asset.ref;r.expected_rev=w.asset.revision;r.ops.push_back(am::repository::SetMetadata{"asset","title",std::optional<Json>(Json("New target"))});take(c.change(r));}
void remove(World& w,const am::repository::AssetRef& ref){auto c=take(am::catalog::Catalog::open(w.root,writable()));take(c.trash(ref));take(c.purge(ref));}
TEST(BackupRestoreAssets, OwnedCatalogKeepsCliPlansAndChecksWriteAccess) {
  RecordProperty("req","K-120|ADR-0030|ADR-0031|ADR-0054");
  World w;
  const auto root = fixture(w);
  change(w);
  auto assets = options();
  assets.on_conflict = "replace";
  assets.dry_run = assets.yes = true;
  backup::RestoreUserdataOptions data;
  data.storage = writable();
  data.on_conflict = "keep";
  data.dry_run = true;
  const auto first = take(backup::restore_assets(root, w.root, assets));
  const auto second = take(backup::restore_userdata(root, w.root, data));
  {
    auto c = take(am::catalog::Catalog::open(w.root, writable()));
    EXPECT_EQ(take(backup::restore_assets(root, c, assets)).value.dump(), first.value.dump());
    EXPECT_EQ(take(backup::restore_userdata(root, c, data)).value.dump(), second.value.dump());
    assets.dry_run = data.dry_run = false;
    assets.yes = false;
    EXPECT_EQ(take(backup::restore_assets(root, c, assets)).status, backup::Status::invalid_arguments);
    assets.yes = true;
    EXPECT_EQ(take(backup::restore_assets(root, c, assets)).status, backup::Status::success);
    EXPECT_EQ(take(backup::restore_userdata(root, c, data)).status, backup::Status::success);
  }
  am::library::OpenOptions reading;
  reading.mode = am::library::Mode::read_only;
  auto reader = take(am::catalog::Catalog::open(w.root, reading));
  EXPECT_FALSE(backup::restore_assets(root, reader, assets));
  EXPECT_FALSE(backup::restore_userdata(root, reader, data));
}
TEST(BackupRestoreAssets, ReviewChangesInvalidateApprovalAndKeepCopyIdentitiesStable) {
  RecordProperty("req", "K-120|ADR-0030|ADR-0054");
  World w;
  const auto root = fixture(w);
  auto settings = options();
  settings.on_conflict = "skip";
  settings.with_userdata = settings.dry_run = true;
  backup::RestoreReview review;
  review.manifest_digest = take(backup::inspect_copy(root))["manifest_digest"].get<std::string>();
  review.conflicts[w.asset.ref.asset_id] = "copy";
  auto c = take(am::catalog::Catalog::open(w.root, writable()));
  review.approved = take(backup::restore_reviewed(root, c, settings, review)).value;
  am::repository::ChangeRequest change;
  change.ref = w.asset.ref;
  change.expected_rev = w.asset.revision;
  change.ops.emplace_back(am::repository::SetMetadata{"asset","title",std::optional<Json>(Json("Draft saved"))});
  take(c.change(change));
  const auto before = bytes(w.zip());
  settings.dry_run = false;
  const auto revised = take(backup::restore_reviewed(root, c, settings, review));
  ASSERT_TRUE(revised.value["dry_run"].get<bool>());
  ASSERT_EQ(revised.value["assets"][0]["action"], "copy");
  const auto id = revised.value["assets"][0]["new_asset_id"].get<std::string>();
  EXPECT_FALSE(fs::exists(asset_path(w.root, id)));
  review.approved = revised.value;
  const auto applied = take(backup::restore_reviewed(root, c, settings, review));
  EXPECT_EQ(applied.value["assets"][0]["restored_asset_id"], id);
  EXPECT_TRUE(fs::exists(asset_path(w.root, id)));
  EXPECT_EQ(bytes(w.zip()), before);
}
TEST(BackupRestoreAssets, FullPlanRejectsUnresolvedConflictsBeforeAnyAssetWrite) {
  RecordProperty("req","K-120|ADR-0030");World w;
  am::repository::ChangeResult second;
  {auto c=take(am::catalog::Catalog::open(w.root,writable()));second=take(c.create(request(w.source))).change;}
  const auto root=fixture(w);remove(w,second.ref);change(w);const auto before=bytes(w.zip());
  auto o=options();o.dry_run=true;const auto plan=take(am::application::restore_backup_assets(root,w.root,o));
  EXPECT_EQ(plan.status,am::application::ExitCode::operation_failed);EXPECT_EQ(plan.value["error"]["message_id"],"am.backup.conflict");
  EXPECT_EQ(plan.value["assets"].size(),2);EXPECT_EQ(bytes(w.zip()),before);EXPECT_FALSE(fs::exists(asset_path(w.root,second.ref.asset_id)));
  o.dry_run=false;const auto failed=take(am::application::restore_backup_assets(root,w.root,o));EXPECT_EQ(failed.status,am::application::ExitCode::operation_failed);
  EXPECT_EQ(bytes(w.zip()),before);EXPECT_FALSE(fs::exists(asset_path(w.root,second.ref.asset_id)));
}
TEST(BackupRestoreAssets, SkipReplaceAndIndependentCopyRespectConfirmationAndPlacement) {
  RecordProperty("req","K-120|ADR-0030");World w;const auto root=fixture(w);const auto original=bytes(w.zip());change(w);
  auto o=options();o.on_conflict="skip";const auto newer=bytes(w.zip());take(backup::restore_assets(root,w.root,o));EXPECT_EQ(bytes(w.zip()),newer);
  o.on_conflict="replace";auto result=take(am::application::restore_backup_assets(root,w.root,o));EXPECT_EQ(result.status,am::application::ExitCode::usage);EXPECT_EQ(bytes(w.zip()),newer);
  {auto c=take(am::catalog::Catalog::open(w.root,writable()));take(c.trash(w.asset.ref));}
  o.yes=true;result=take(am::application::restore_backup_assets(root,w.root,o));EXPECT_EQ(result.status,am::application::ExitCode::success);
  EXPECT_FALSE(fs::exists(w.zip()));EXPECT_EQ(bytes(w.root/"trash"/(w.asset.ref.asset_id+".zip")),original);
  {auto c=take(am::catalog::Catalog::open(w.root,writable()));take(c.restore(w.asset.ref));}change(w);
  o.on_conflict="copy";o.yes=false;const auto copied=take(backup::restore_assets(root,w.root,o));ASSERT_EQ(copied.status,backup::Status::success);
  const auto next=copied.value["assets"][0]["restored_asset_id"].get<std::string>();EXPECT_NE(next,w.asset.ref.asset_id);
  auto l=take(am::library::Library::open(w.root,writable()));auto snap=take(l.assets().snapshot({l.config().library_id,next}));
  EXPECT_EQ(snap.revision(),1);EXPECT_EQ(snap.manifest().known()["history"]["entries"].size(),1);
  EXPECT_EQ(Json::parse(snap.manifest_text())["history"]["entries"][0]["details"]["creation_kind"],"independent_copy");
  const auto checked=take(l.assets().verify(snap.ref()));EXPECT_FALSE(checked.error);
}
TEST(BackupRestoreAssets, AbsentIdenticalForeignAndMissingSelectionAreExplicit) {
  RecordProperty("req","K-120|ADR-0030");World w;const auto root=fixture(w);auto o=options();
  auto same=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(same.value["assets"][0]["class"],"identical");
  World other;const auto untouched=bytes(other.zip());
  auto foreign=take(am::application::restore_backup_assets(root,other.root,o));EXPECT_EQ(foreign.status,am::application::ExitCode::usage);EXPECT_EQ(bytes(other.zip()),untouched);
  o.allow_other_library=true;const auto imported=take(backup::restore_assets(root,other.root,o));EXPECT_EQ(imported.status,backup::Status::success);
  EXPECT_EQ(bytes(asset_path(other.root,w.asset.ref.asset_id)),bytes(w.zip()));
  o.all=false;o.asset_ids={am::Uuid::v4().to_string()};const auto missing=backup::restore_assets(root,w.root,o);ASSERT_FALSE(missing);EXPECT_EQ(missing.error().message_id,"am.backup.asset_not_in_backup");
}
TEST(BackupRestoreAssets, ReplacementRechecksExpectedRevisionAndDigestAfterPlan) {
  RecordProperty("req","K-120|ADR-0030");World w;const auto root=fixture(w);change(w);
  const auto staging = w.work/"external-revision";
  const auto copy = staging / w.zip().lexically_relative(w.root);
  write(copy,bytes(w.zip()));
  {
    am::repository::RepositoryOptions settings;
    settings.library_id = w.asset.ref.library_id;
    settings.capabilities = *writable().capabilities;
    auto external = take(am::repository::AssetRepository::open_isolated(staging,settings));
    auto snapshot = take(external.snapshot(w.asset.ref));
    am::repository::ChangeRequest edit;
    edit.ref = w.asset.ref; edit.expected_rev = snapshot.revision();
    edit.ops.emplace_back(am::repository::SetMetadata{"asset","title",std::optional<Json>(Json("Raced"))});
    take(external.change(edit));
  }
  auto o=options();o.on_conflict="replace";o.yes=true;
  o.hooks.point=[&](backup::Point p,const fs::path&,std::uint64_t)->am::Result<void>{
    if(p==backup::Point::restore_before_publish) {
      // Deliver the independently prepared revision at the same simulated checkpoint.
      write(w.zip(),bytes(copy));
    }return {};
  };
  const auto result=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(result.status,backup::Status::partial);
  EXPECT_EQ(result.value["assets"][0]["problem"]["message_id"],"am.repo.import_current_changed");
  auto l=take(am::library::Library::open(w.root,writable()));EXPECT_EQ(take(l.assets().snapshot(w.asset.ref)).revision(),3);
}

void invalidate_v3(const fs::path& root,std::size_t index=0) {
  auto plan=Json::parse(bytes(root/"backup-manifest.json"));auto& record=plan["assets"][index];const auto file=root/record["path"].get<std::string>();
  const auto alternate=file.parent_path()/"invalid.zip";
  am::repository::ContainerContents contents;am::repository::ContainerVerifyOptions checking;checking.level=am::repository::VerifyLevel::quick;
  take(am::repository::verify_container(file,checking,&contents));
  auto document=Json::parse(contents.manifest_text);
  // A missing FileID in an otherwise schema-valid group is a V3-only failure.
  document["groups"]=Json::array({Json{{"id",am::Uuid::v4().to_string()},{"name","Missing file"},{"type","part"},{"file_refs",Json::array({am::Uuid::v4().to_string()})}}});
  const auto text=document.dump();auto writer=take(am::asset_zip::ZipWriter::create(take(am::asset_zip::file_sink(alternate))));
  am::asset_zip::EntryOptions o;o.uncompressed_size=text.size();auto e=take(writer.begin_entry("manifest.json",o));take(e.write(std::as_bytes(std::span(text))));take(e.finish());
  for(std::size_t i=1;i<contents.archive->entries().size();++i)take(writer.copy_raw(*contents.archive,i,*contents.budget));
  take(writer.finish());contents={};fs::remove(file);fs::rename(alternate,file);
  auto sha=take(am::asset_zip::Sha256::create());take(sha.update(std::as_bytes(std::span(text))));const auto digest=take(sha.finish());
  std::string m;constexpr char digits[]="0123456789abcdef";for(auto b:digest){auto v=std::to_integer<unsigned>(b);m+=digits[v>>4];m+=digits[v&15];}
  record["manifest_sha256"]=m;record["sha256"]=hexhash(file);record["size"]=std::to_string(fs::file_size(file));record["source_check"]="failed";record["source_check_code"]="corrupt_data";
  write(root/"backup-manifest.json",plan.dump());
}
TEST(BackupRestoreAssets, CompleteDamageReportAndDisconnectedDrive) {
  RecordProperty("req","K-119|K-120|ADR-0030");
  World w;
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));
    for(int i=0;i<5;++i) take(c.create(request(w.source)));
  }
  const auto root=fixture(w);
  invalidate_v3(root,4);
  const auto manifest=Json::parse(bytes(root/"backup-manifest.json"));
  const auto& rows=manifest.at("assets");
  auto path=[&](int i){return root/rows.at(i).at("path").get<std::string>();};
  fs::remove(path(0));
  fs::resize_file(path(1),12);
  auto zip=bytes(path(2));
  zip[zip.size()/2]^=1;
  write(path(2),zip);
  fs::remove(root/"library/am-library.toml");
  write(root/"library/.am/userdata.sqlite","bad");
  backup::VerifyOptions o;
  o.storage=writable();
  o.hooks.on_open=[&](const auto& p,bool) {
    if (p==path(3)) throw am::Error::make(am::Errc::io_error,"Injected read failure").id("am.backup.io_error");
  };
  o.work=w.work/"trial";
  for(auto level:{backup::Level::copied,backup::Level::structure,backup::Level::content,backup::Level::trial}) {
    o.level=level;
    const auto out=take(backup::verify(root,o));
    ASSERT_EQ(out.status,backup::Status::check_failed);
    EXPECT_EQ(out.value.at("verified"),false);
    EXPECT_EQ(out.value.at("message_id"),"am.backup.check_failed");
    EXPECT_EQ(out.value.at("detail"),rows[0]["path"].get<std::string>()+": missing file or size mismatch");
    EXPECT_EQ(out.value.at("config_damaged"),true);
    EXPECT_EQ(out.value.at("userdata_damaged"),true);
    const auto review=take(backup::verify_for_review(root,o));
    const auto& losses=out.value.at("damaged_assets");
    EXPECT_EQ(review.value.at("damaged_assets"),losses);
    std::map<std::string,std::string> reasons;
    for(const auto& row:losses) reasons.emplace(row.at("asset_id").get<std::string>(),row.at("reason").get<std::string>());
    EXPECT_EQ(reasons.size(),losses.size());
    EXPECT_EQ(reasons.at(rows[0]["asset_id"]),"missing");
    EXPECT_EQ(reasons.at(rows[1]["asset_id"]),"size_mismatch");
    if(level!=backup::Level::copied) EXPECT_EQ(reasons.at(rows[3]["asset_id"]),"unreadable");
    if(level==backup::Level::content || level==backup::Level::trial) {
      EXPECT_EQ(reasons.at(rows[2]["asset_id"]),"hash_mismatch");
      EXPECT_EQ(reasons.at(rows[4]["asset_id"]),"source_damaged");
      EXPECT_EQ(reasons.size(),5u);
      EXPECT_TRUE(review.value["titles"].contains(rows[5]["asset_id"].get<std::string>()));
    }
    EXPECT_FALSE(fs::exists(o.work));
  }
  o.level=backup::Level::content;
  for(auto code:{am::Errc::resource_exhausted,am::Errc::cancelled,am::Errc::io_error}) {
    o.hooks.on_open=[&](const auto& p,bool) {
      if(p!=path(3)) return;
      if(code==am::Errc::io_error) fs::rename(root,w.work/"disconnected");
      throw am::Error::make(code,"Injected fatal failure");
    };
    const auto failed=backup::verify(root,o);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code,code);
  }
}

TEST(BackupRestoreAssets, ReadsOnlyRequestedInputs) {
  RecordProperty("req","K-120|ADR-0030");
  World w;
  std::string other;
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));
    other=take(c.create(request(w.source))).change.ref.asset_id;
  }
  const auto root=fixture(w),db=root/"library/.am/userdata.sqlite";
  const auto good=asset_path(root/"library",w.asset.ref.asset_id),bad=asset_path(root/"library",other);
  const auto original=bytes(good),user=bytes(db);
  auto zip=bytes(bad);
  zip.at(zip.size()/2)^=1;
  write(bad,zip);
  fs::remove(root/"library/am-library.toml");
  write(db,"bad");
  remove(w,w.asset.ref);
  auto o=options();
  o.all=false;
  o.asset_ids={w.asset.ref.asset_id};
  std::vector<fs::path> opened,hashed;
  o.hooks.on_open=[&](const auto& file,bool) {
    if(file.lexically_relative(root).generic_string().starts_with("library/")) opened.push_back(file);
  };
  o.hooks.on_hash=[&](const auto& file){hashed.push_back(file);};
  const auto restored=take(backup::restore_assets(root,w.root,o));
  ASSERT_EQ(restored.status,backup::Status::success);
  EXPECT_EQ(bytes(w.zip()),original);
  EXPECT_EQ(opened,std::vector<fs::path>{good});
  EXPECT_EQ(hashed,opened);
  EXPECT_TRUE(std::any_of(restored.diagnostics.begin(),restored.diagnostics.end(),[](const auto& e){
    return e.message_id=="am.backup.database_invalid" && e.severity==am::Severity::warning;
  }));
  o.with_userdata=true;
  EXPECT_FALSE(backup::restore_assets(root,w.root,o));
  backup::RestoreUserdataOptions u;
  u.storage=writable();
  u.hooks=o.hooks;
  EXPECT_FALSE(backup::restore_userdata(root,w.root,u));
  write(db,user);
  opened.clear();hashed.clear();
  EXPECT_EQ(take(backup::restore_userdata(root,w.root,u)).status,backup::Status::success);
  EXPECT_EQ(opened,std::vector<fs::path>{db});
  EXPECT_EQ(hashed,opened);
  opened.clear();hashed.clear();
  o.all=true;
  o.asset_ids.clear();
  const auto all=take(backup::restore_assets(root,w.root,o));
  ASSERT_EQ(all.status,backup::Status::partial);
  EXPECT_EQ(opened.size(),3u);
  EXPECT_EQ(hashed,opened);
  EXPECT_EQ(std::count(hashed.begin(),hashed.end(),bad),1);
  for(const auto& row:all.value.at("assets")) if(row.at("asset_id")==other) {
    EXPECT_EQ(row.at("reason"),"hash_mismatch");
    EXPECT_EQ(row.at("action"),"skip");
  }
}

TEST(BackupRestoreAssets, V3DamageIsSkippedBeforeWriting) {
  RecordProperty("req","K-120|K-119|ADR-0030");World w;const auto root=fixture(w);invalidate_v3(root);
  auto v=take(backup::verify(root));ASSERT_NE(v.status,backup::Status::check_failed)<<v.value.dump();
  EXPECT_EQ(v.value.at("damaged_assets")[0]["reason"],"source_damaged");
  auto review=take(backup::verify_for_review(root,{}));
  review.value.erase("manifest_digest");
  review.value.erase("titles");
  EXPECT_EQ(v.value,review.value);
  const auto check=take(am::repository::verify_container(root/Json::parse(bytes(root/"backup-manifest.json"))["assets"][0]["path"].get<std::string>()));
  ASSERT_EQ(check.v2,am::repository::CheckStatus::passed);ASSERT_EQ(check.v3,am::repository::CheckStatus::failed);
  remove(w,w.asset.ref);const auto selected=take(backup::restore_assets(root,w.root,options()));EXPECT_EQ(selected.status,backup::Status::partial);EXPECT_FALSE(fs::exists(w.zip()));
 }
TEST(BackupRestoreAssets, FullRestoreRequiresExplicitSkipDamaged) {
  RecordProperty("req","K-120|K-119|ADR-0030");World w;
  const auto probe=backup::probe_directory_publication(w.work);
  if(!probe){GTEST_SKIP()<<"Measured directory publication is unsupported: "<<probe.error().ctx.detail;}
  const auto root=fixture(w);invalidate_v3(root);
  backup::RestoreOptions o;o.storage=writable();const auto target=w.work/"restored";
  backup::RestoreReview review;
  review.manifest_digest = take(backup::inspect_copy(root))["manifest_digest"].get<std::string>();
  const auto preview = take(backup::restore_reviewed(root, target, o, review));
  ASSERT_TRUE(preview.value.at("dry_run").get<bool>());
  review.approved = preview.value.at("plan");
  ASSERT_EQ(review.approved.at("damaged").size(), 1u);
  EXPECT_EQ(review.approved.at("add"), 0);
  EXPECT_EQ(take(backup::restore_reviewed(root, target, o, review)).status, backup::Status::refused);
  EXPECT_FALSE(fs::exists(target));
  const auto denied=take(am::application::restore_backup(root,target,o));EXPECT_EQ(denied.status,am::application::ExitCode::operation_failed);
  EXPECT_EQ(denied.value["error"]["message_id"],"am.backup.asset_damaged");EXPECT_FALSE(fs::exists(target));
  o.skip_damaged=true;const auto restored=take(am::application::restore_backup(root,target,o));EXPECT_EQ(restored.status,am::application::ExitCode::partial);
  EXPECT_EQ(restored.value["restored"],0);EXPECT_TRUE(fs::is_empty(target/"assets"));
  backup::VerifyOptions trial;trial.storage=writable();trial.level=backup::Level::trial;trial.work=w.work/"trial-known";
  const auto known=take(backup::verify(root,trial));EXPECT_EQ(known.status,backup::Status::partial)<<known.value.dump();
  EXPECT_EQ(known.value["trial"]["skipped_known_source_damage"].size(),1);EXPECT_FALSE(fs::exists(trial.work));
  auto plan=Json::parse(bytes(root/"backup-manifest.json"));plan["assets"][0]["source_check"]="not_checked";plan["assets"][0].erase("source_check_code");write(root/"backup-manifest.json",plan.dump());
  trial.work=w.work/"trial-unexpected";const auto unexpected=take(backup::verify(root,trial));EXPECT_EQ(unexpected.status,backup::Status::check_failed);EXPECT_FALSE(fs::exists(trial.work));
}
TEST(BackupRestoreAssets, TrialHashesEachBackupFileOnceAndForeignFilesOnlyWarn) {
  RecordProperty("req","K-118|K-119|ADR-0030");World w;const auto probe=backup::probe_directory_publication(w.work);
  if(!probe){GTEST_SKIP()<<"Measured directory publication is unsupported: "<<probe.error().ctx.detail;}
  const auto copies=w.work/"copies";fs::create_directory(copies);
  write(w.root/"assets/stray.zip","Unrecognized file");write(w.root/"assets/wrong"/(w.asset.ref.asset_id+".zip"),"Wrong shard");
  backup::BackupOptions b;b.storage=writable();const auto made=take(backup::create(w.root,copies,b));EXPECT_EQ(made.status,backup::Status::success);
  std::size_t warnings=0;for(const auto& e:made.diagnostics)if(e.message_id=="am.backup.foreign_file")++warnings;EXPECT_EQ(warnings,2);
  const auto root=fs::path(made.value["path"].get<std::string>());
  backup::VerifyOptions o;o.storage=writable();o.level=backup::Level::trial;o.work=w.work/"trial";
  std::map<fs::path,int> hashed;o.hooks.on_hash=[&](const auto& p){if(p.lexically_relative(root).generic_string().starts_with("library/"))++hashed[p];};
  const auto checked=take(backup::verify(root,o));EXPECT_EQ(checked.status,backup::Status::success)<<checked.value.dump();
  EXPECT_EQ(hashed.size(),3);
  for(const auto& [p,count]:hashed){SCOPED_TRACE(p.string());EXPECT_EQ(count,1);}
  EXPECT_FALSE(fs::exists(o.work));
}

TEST(BackupRestoreAssets, UserdataFollowsOnlyActuallyRestoredOrIdenticalAssets) {
  RecordProperty("req","K-120|ADR-0030");World w;
  std::string second;
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));second=take(c.create(request(w.source))).change.ref.asset_id;
    auto db=am::db::Connection::borrow(c.library().database(am::library::DatabaseKind::userdata));
    const auto first=w.asset.ref.asset_id;const auto a=std::min(first,second),b=std::max(first,second);
    take(db.exec("INSERT INTO collection_items VALUES('confirmed','"+first+"','2020',NULL); INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,created_at,updated_at) VALUES('rel','"+a+"',1,'"+b+"',1,'related','2020','2020'); INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,candidate_key,created_at) VALUES('decision','"+first+"','asset','"+first+"','{}','retained-key','2020')"));
  }
  const auto root=fixture(w);remove(w,w.asset.ref);
  {auto l=take(am::library::Library::open(w.root,writable()));auto db=am::db::Connection::borrow(l.database(am::library::DatabaseKind::userdata));take(db.exec("DELETE FROM collection_items; DELETE FROM relations; DELETE FROM suggestion_decisions"));}
  auto o=options();o.all=false;o.asset_ids={w.asset.ref.asset_id};o.with_userdata=true;
  const auto restored=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(restored.status,backup::Status::success)<<restored.value.dump();
  auto l=take(am::library::Library::open(w.root,writable()));auto db=am::db::Connection::borrow(l.database(am::library::DatabaseKind::userdata));
  for(const auto table:{"collection_items","relations","suggestion_decisions"}){auto q=take(db.prepare("SELECT count(*) FROM "+std::string(table)));ASSERT_EQ(take(q.step()),am::db::Step::row);EXPECT_EQ(q.integer(0),1);}
  auto q=take(db.prepare("SELECT candidate_key,asset_id FROM suggestion_decisions"));ASSERT_EQ(take(q.step()),am::db::Step::row);EXPECT_EQ(take(q.text(0)),"retained-key");EXPECT_EQ(take(q.text(1)),w.asset.ref.asset_id);
}

TEST(BackupRestoreAssets, CopyDoesNotInventAnalyzerIdentityAndReturnsInformationalCount) {
  RecordProperty("req","K-120|ADR-0030");World w;
  {
    auto l=take(am::library::Library::open(w.root,writable()));auto db=am::db::Connection::borrow(l.database(am::library::DatabaseKind::userdata));
    const auto id=w.asset.ref.asset_id;
    take(db.exec("INSERT INTO attention_marks VALUES('"+id+"','private note','2020','2020')"));
    take(db.exec("INSERT INTO collection_items VALUES('confirmed','"+id+"','2020',NULL); INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,candidate_key,created_at) VALUES('original','"+id+"','asset','"+id+"','{}','opaque-key','2020')"));
  }
  const auto root=fixture(w);change(w);const auto before=bytes(w.zip());
  auto o=options();o.on_conflict="copy";o.with_userdata=true;o.dry_run=true;
  const auto plan=take(am::application::restore_backup_assets(root,w.root,o));EXPECT_EQ(plan.status,am::application::ExitCode::success);
  ASSERT_EQ(plan.value["userdata"]["not_transferred"].size(),2);
  EXPECT_EQ(plan.value["userdata"]["not_transferred"][1]["table"],"attention_marks");
  EXPECT_EQ(plan.value["userdata"]["not_transferred"][1]["reason"],"copy_identity");
  EXPECT_EQ(plan.value.dump().find("private note"),std::string::npos);
  EXPECT_EQ(plan.value["userdata"]["not_transferred"][0]["reason"],"copy_identity");EXPECT_EQ(bytes(w.zip()),before);
  o.dry_run=false;const auto done=take(am::application::restore_backup_assets(root,w.root,o));ASSERT_EQ(done.status,am::application::ExitCode::success)<<done.value.dump();
  EXPECT_EQ(done.value["information"][0]["message_id"],"am.backup.decisions_not_transferred");EXPECT_EQ(done.value["information"][0]["count"],1);
  const auto next=done.value["assets"][0]["restored_asset_id"].get<std::string>();EXPECT_EQ(bytes(w.zip()),before);
  auto l=take(am::library::Library::open(w.root,writable()));auto db=am::db::Connection::borrow(l.database(am::library::DatabaseKind::userdata));
  auto q=take(db.prepare("SELECT count(*) FROM suggestion_decisions WHERE asset_id='"+next+"'"));ASSERT_EQ(take(q.step()),am::db::Step::row);EXPECT_EQ(q.integer(0),0);
  auto marks=take(db.prepare("SELECT count(*) FROM attention_marks WHERE asset_id='"+next+"'"));
  ASSERT_EQ(take(marks.step()),am::db::Step::row);EXPECT_EQ(marks.integer(0),0);
  auto item=take(db.prepare("SELECT count(*) FROM collection_items WHERE asset_id='"+next+"'"));ASSERT_EQ(take(item.step()),am::db::Step::row);EXPECT_EQ(item.integer(0),1);
}

TEST(BackupRestoreAssets, EveryExplicitCopyIsNewAndIndexedPredecessorsAreVisibleInThePlan) {
  RecordProperty("req","K-120|ADR-0030");World w;const auto root=fixture(w);change(w);const auto original=bytes(w.zip());
  auto o=options();o.on_conflict="copy";
  const auto first=take(backup::restore_assets(root,w.root,o));ASSERT_EQ(first.status,backup::Status::success);
  const auto first_id=first.value["assets"][0]["restored_asset_id"].get<std::string>();
  o.dry_run=true;const auto plan=take(am::application::restore_backup_assets(root,w.root,o));
  EXPECT_EQ(plan.status,am::application::ExitCode::success);ASSERT_EQ(plan.value["assets"][0]["existing_copies"].size(),1);
  EXPECT_EQ(plan.value["assets"][0]["existing_copies"][0],first_id);EXPECT_EQ(plan.value["information"][0]["message_id"],"am.backup.copy_exists");
  o.dry_run=false;const auto second=take(backup::restore_assets(root,w.root,o));ASSERT_EQ(second.status,backup::Status::success);
  const auto second_id=second.value["assets"][0]["restored_asset_id"].get<std::string>();EXPECT_NE(second_id,first_id);EXPECT_NE(second_id,w.asset.ref.asset_id);
  EXPECT_EQ(bytes(w.zip()),original);EXPECT_TRUE(fs::exists(asset_path(w.root,first_id)));EXPECT_TRUE(fs::exists(asset_path(w.root,second_id)));
}
TEST(BackupRestoreAssets, UnreadableTargetPlanOffersConfirmedReplacementAndRetainsSkipOrCopy) {
  RecordProperty("req","K-120|ADR-0030");World w;const auto root=fixture(w);
  write(w.zip(),"Corrupt target EOCD");const auto original=bytes(w.zip());
  auto o=options();o.on_conflict="replace";o.yes=true;
  o.dry_run=true;const auto refused=take(am::application::restore_backup_assets(root,w.root,o));
  EXPECT_EQ(refused.status,am::application::ExitCode::success);
  EXPECT_EQ(refused.value["assets"][0]["actions"],Json::array({"skip","copy","replace"}));
  EXPECT_EQ(refused.value["assets"][0]["preserve"],"hardlink");
  const auto& item=refused.value["assets"][0];EXPECT_EQ(item["class"],"conflict");EXPECT_EQ(item["current_unreadable"],true);
  EXPECT_TRUE(item["current"]["revision"].is_null());EXPECT_TRUE(item["current"]["manifest_sha256"].is_null());
  EXPECT_EQ(item["current"]["sha256"],hexhash(w.zip()));EXPECT_EQ(item["current"]["size"],std::to_string(original.size()));EXPECT_EQ(bytes(w.zip()),original);
  o.dry_run=false;o.on_conflict="skip";const auto skipped=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(skipped.status,backup::Status::success);EXPECT_EQ(bytes(w.zip()),original);
  o.on_conflict="copy";o.yes=false;const auto copied=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(copied.status,backup::Status::success);EXPECT_EQ(bytes(w.zip()),original);
  const auto next=copied.value["assets"][0]["restored_asset_id"].get<std::string>();
  auto l=take(am::library::Library::open(w.root,writable()));const auto verified=take(l.assets().verify({l.config().library_id,next}));EXPECT_FALSE(verified.error);
}

std::string damaged_bytes(const fs::path& zip,int kind) {
  auto data=bytes(zip);std::size_t offset=0;
  if(!kind)offset=data.rfind(std::string("PK\005\006",4));
  else {
    auto archive=take(am::asset_zip::ZipArchive::open(take(am::asset_zip::file_source(zip,true))));
    offset=static_cast<std::size_t>(kind==1?archive.summary().directory_offset:archive.entries()[0].data_offset);
  }
  if(offset>=data.size())throw std::runtime_error("Missing corruption offset");
  data[offset]^=0x40;return data;
}
TEST(BackupRestoreAssets, UnreadableEocdDirectoryAndManifestAreReplacedAndPreservedInTheirPlacement) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  for(const int kind:{0,1,2})for(const bool trash:{false,true}) {
    SCOPED_TRACE(std::to_string(kind)+(trash?" trash":" assets"));World w;const auto root=fixture(w);const auto original=bytes(w.zip());
    if(trash){auto c=take(am::catalog::Catalog::open(w.root,writable()));take(c.trash(w.asset.ref));}
    const auto target=trash?w.root/"trash"/(w.asset.ref.asset_id+".zip"):w.zip();const auto damaged=damaged_bytes(target,kind);write(target,damaged);
    auto o=options();o.on_conflict="replace";
    auto denied=take(am::application::restore_backup_assets(root,w.root,o));EXPECT_EQ(denied.status,am::application::ExitCode::usage);EXPECT_EQ(bytes(target),damaged);
    EXPECT_FALSE(fs::exists(w.root/".am/damaged"));
    o.yes=true;auto result=take(backup::restore_assets(root,w.root,o));ASSERT_EQ(result.status,backup::Status::success)<<result.value.dump();
    const auto& item=result.value["assets"][0];EXPECT_EQ(item["result"],"replaced");EXPECT_TRUE(item["replaced_unreadable"].get<bool>());
    EXPECT_EQ(bytes(target),original);const auto saved=w.root/fs::path(item["preserved"].get<std::string>());EXPECT_EQ(bytes(saved),damaged);
    auto c=take(am::catalog::Catalog::open(w.root,writable()));auto snap=take(c.library().assets().snapshot(w.asset.ref,true));
    EXPECT_EQ(snap.in_trash(),trash);EXPECT_EQ(snap.revision(),w.asset.revision);
    am::db::LogQuery query;query.asset_id=w.asset.ref.asset_id;bool logged=false;
    for(const auto& row:take(c.operation_log().query(query)))if(row.code=="asset.replaced_unreadable") {
      const auto detail=Json::parse(*row.detail_json);EXPECT_EQ(detail["old_size"],std::to_string(damaged.size()));
      EXPECT_EQ(detail["preserved"],item["preserved"]);EXPECT_EQ(detail["new_revision"],w.asset.revision);
      EXPECT_EQ(detail["preserve"],item["preserve"]);EXPECT_FALSE(fs::path(detail["preserved"].get<std::string>()).is_absolute());logged=true;
    }
    EXPECT_TRUE(logged);EXPECT_TRUE(take(am::db::StateJournal::open(w.root))->list()->empty());
  }
}
TEST(BackupRestoreAssets, UnreadablePlanRejectsByteRepairMoveAndDeletionRacesBeforePreserving) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  for(const int race:{0,1,2,3,4}) {
    SCOPED_TRACE(race);World w;const auto root=fixture(w);const auto original=bytes(w.zip());write(w.zip(),"Unreadable target bytes");
    auto o=options();o.on_conflict="replace";o.yes=true;std::string after;
    o.hooks.point=[&](backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
      if(point==backup::Point::restore_before_publish) {
        if(race==0)write(w.zip(),"Different size");
        if(race==1)write(w.zip(),std::string(bytes(w.zip()).size(),'z'));
        if(race==2)write(w.zip(),original);
        if(race==3)fs::rename(w.zip(),w.root/"trash"/(w.asset.ref.asset_id+".zip"));
        if(race==4)fs::remove(w.zip());
        after=bytes(w.zip());
      }return {};
    };
    const auto result=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(result.status,backup::Status::partial);
    EXPECT_EQ(result.value["assets"][0]["problem"]["message_id"],"am.repo.import_current_changed");
    EXPECT_EQ(bytes(w.zip()),after);EXPECT_FALSE(fs::exists(w.root/".am/damaged"));EXPECT_TRUE(fs::is_empty(w.root/".am/.am-tmp"));
  }
}
TEST(BackupRestoreAssets, UnreadableByteReadFailureStillRefusesBeforeWriting) {
  RecordProperty("req","K-119|K-120|ADR-0030");World w;const auto root=fixture(w);write(w.zip(),"Unreadable ZIP");const auto original=bytes(w.zip());
  auto o=options();o.on_conflict="replace";o.yes=true;
  o.hooks.on_open=[&](const fs::path& path,bool){if(path==w.zip())throw am::Error::make(am::Errc::io_error,"Injected target read failure");};
  const auto result=take(am::application::restore_backup_assets(root,w.root,o));ASSERT_EQ(result.status,am::application::ExitCode::operation_failed);
  EXPECT_EQ(result.value["error"]["message_id"],"am.backup.current_unreadable");EXPECT_TRUE(result.value["assets"][0]["current"]["sha256"].is_null());
  EXPECT_EQ(bytes(w.zip()),original);EXPECT_FALSE(fs::exists(w.root/".am/damaged"));
}

am::repository::RestoreBackupRequest backup_request(const fs::path& root) {
  const auto record=Json::parse(bytes(root/"backup-manifest.json"))["assets"][0];
  am::repository::RestoreBackupRequest r;r.source=root/record["path"].get<std::string>();
  r.asset_id=record["asset_id"].get<std::string>();r.sha256=record["sha256"].get<std::string>();
  r.manifest_sha256=record["manifest_sha256"].get<std::string>();r.revision=record["revision"].get<std::uint64_t>();
  r.size=std::stoull(record["size"].get<std::string>());return r;
}
// A1-006: cancellation during an independent restore copy reaches the commit.
TEST(BackupRestoreAssets, CancelledBackupCopyDoesNotPublish) {
  RecordProperty("req","K-120|ADR-0030");
  World w;
  const auto root = fixture(w);
  auto request = backup_request(root);
  std::stop_source stop;
  request.stop = stop.get_token();
  am::repository::RepositoryOptions setup;
  setup.library_id = w.asset.ref.library_id;
  setup.capabilities = *writable().capabilities;
  setup.test_hooks.commit.point = [&](am::commit::FaultPoint point) -> am::Result<void> {
    if (point == am::commit::FaultPoint::before_replace) stop.request_stop();
    return {};
  };
  am::test::ScopedRepositoryCallbacks repo_callbacks(w.root,setup);
  auto& repo = repo_callbacks.assets();
  const auto destination = am::Uuid::v4().to_string();
  auto result = repo.copy_backup(request,destination);
  ASSERT_TRUE(stop.stop_requested());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code,am::Errc::cancelled);
  EXPECT_FALSE(fs::exists(w.root/"assets"/destination.substr(34)/(destination+".zip")));
  EXPECT_TRUE(take(am::db::StateJournal::open(w.root))->list()->empty());
}
TEST(BackupRestoreAssets, RepositoryRejectsAmbiguousBasesAndReplaysTheReplacementAuditOnce) {
  RecordProperty("req","K-119|K-120|ADR-0030|ADR-0006");
  for(const auto point:{am::commit::FaultPoint::after_preserve,am::commit::FaultPoint::after_verified_journal,am::commit::FaultPoint::after_replace}) {
    World w;const auto root=fixture(w);auto r=backup_request(root);write(w.zip(),"Preserve these damaged bytes");const auto old=bytes(w.zip());
    r.expected_unreadable=am::repository::FileEvidence{old.size(),hexhash(w.zip())};
    am::repository::RepositoryOptions setup;setup.library_id=w.asset.ref.library_id;setup.capabilities=*writable().capabilities;
    setup.test_hooks.commit.point=[point](am::commit::FaultPoint p)->am::Result<void>{if(p==point)return am::Error::make(am::Errc::io_error,"Injected interruption");return {};};
    am::test::ScopedRepositoryCallbacks repo_callbacks(w.root,setup);
    auto& repo = repo_callbacks.assets();
    r.expected_revision=1;r.expected_manifest_sha256=std::string(64,'a');auto rejected=repo.restore_backup(r);ASSERT_FALSE(rejected);EXPECT_EQ(rejected.error().message_id,"am.repo.invalid_operation");
    r.expected_revision.reset();r.expected_manifest_sha256.reset();ASSERT_FALSE(repo.restore_backup(r));
    auto recovered=take(repo.recover());for(const auto& item:recovered)EXPECT_NE(item.outcome,am::commit::RecoveryOutcome::failed);
    const bool completed=point!=am::commit::FaultPoint::after_preserve;
    EXPECT_EQ(bytes(w.zip()),completed?bytes(r.source):old);
    take(repo.recover());
    auto db=take(am::db::Connection::open(w.root/".am/state.sqlite",true));auto query=take(db.prepare("SELECT count(*) FROM op_log WHERE code='asset.replaced_unreadable'"));
    ASSERT_EQ(take(query.step()),am::db::Step::row);EXPECT_EQ(query.integer(0),completed?1:0);
  }
}
TEST(BackupRestoreAssets, PreservedDamageIsInformationAndDiagnosticPathsAreRedacted) {
  RecordProperty("req","K-119|K-120|ADR-0030");World w;const auto root=fixture(w);write(w.zip(),"Damaged source evidence");const auto old=bytes(w.zip());
  auto o=options();o.on_conflict="replace";o.yes=true;const auto result=take(backup::restore_assets(root,w.root,o));ASSERT_EQ(result.status,backup::Status::success);
  const auto relative=result.value["assets"][0]["preserved"].get<std::string>();
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));const auto report=take(c.verify());
    EXPECT_EQ(report.damaged_preserved.count,1u);EXPECT_EQ(report.damaged_preserved.bytes,old.size());
    EXPECT_EQ(report.total,1u);take(c.indexer().sync());take(c.indexer().rebuild());
    EXPECT_EQ(bytes(w.root/relative),old);
  }
  am::application::DiagnosticOptions diag;diag.library=w.root;diag.output=w.work/"diagnostics.zip";
  take(am::application::export_diagnostics(diag));
  auto archive=take(am::asset_zip::ZipArchive::open(take(am::asset_zip::file_source(diag.output,true))));am::asset_zip::ReadBudget budget(10000000);
  std::string summary;
  for(const auto& entry:archive.entries())if(entry.raw_name=="library.json") {
    auto stream=take(archive.open_entry(entry.index,budget));std::array<std::byte,4096> buffer{};
    for(;;){const auto n=take(stream.read(buffer));if(!n)break;summary.append(reinterpret_cast<const char*>(buffer.data()),n);}
  }
  ASSERT_FALSE(summary.empty());const auto json=Json::parse(summary);EXPECT_EQ(json["damaged_preserved"]["count"],1);
  EXPECT_EQ(json["damaged_preserved"]["bytes"],std::to_string(old.size()));EXPECT_EQ(summary.find(relative),std::string::npos);
}

TEST(BackupRestoreAssets, WriterOpeningWarningsSurviveDryRunsAndUserdataResults) {
  RecordProperty("req","K-120|ADR-0007|ADR-0030");World w;const auto root=fixture(w);
  ASSERT_TRUE(fs::remove(w.root/".am/state.sqlite"));auto o=options();o.dry_run=true;
  const auto assets=take(am::application::restore_backup_assets(root,w.root,o));ASSERT_EQ(assets.status,am::application::ExitCode::success);
  ASSERT_TRUE(assets.value.contains("warnings"));bool warned=false;
  for(const auto& warning:assets.value["warnings"])if(warning["message_id"]=="am.library.state_recreated")warned=true;
  EXPECT_TRUE(warned);
  ASSERT_TRUE(fs::remove(w.root/".am/state.sqlite"));backup::RestoreUserdataOptions user;user.storage=writable();user.on_conflict="keep";
  const auto merged=take(am::application::restore_backup_userdata(root,w.root,user));ASSERT_EQ(merged.status,am::application::ExitCode::success);
  ASSERT_TRUE(merged.value.contains("warnings"));warned=false;
  for(const auto& warning:merged.value["warnings"])if(warning["message_id"]=="am.library.state_recreated")warned=true;
  EXPECT_TRUE(warned);
}

TEST(BackupRestoreAssets, ReplacementReportsCurrentChangedIfTargetBecomesUnreadableAfterPlanning) {
  RecordProperty("req","K-120|ADR-0030");World w;am::repository::ChangeResult second;
  {auto c=take(am::catalog::Catalog::open(w.root,writable()));second=take(c.create(request(w.source))).change;}
  const auto root=fixture(w);remove(w,second.ref);change(w);
  const std::string raced="Target became corrupt after planning";bool injected=false;
  auto o=options();o.on_conflict="replace";o.yes=true;
  o.hooks.point=[&](backup::Point point,const fs::path&,std::uint64_t)->am::Result<void>{
    if(point==backup::Point::restore_before_publish && !injected){write(w.zip(),raced);injected=true;}return {};
  };
  const auto result=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(result.status,backup::Status::partial);
  bool rejected=false,other_done=false;
  for(const auto& item:result.value["assets"]) {
    if(item["asset_id"]==w.asset.ref.asset_id){EXPECT_EQ(item["result"],"failed");EXPECT_EQ(item["problem"]["message_id"],"am.repo.import_current_changed");rejected=true;}
    if(item["asset_id"]==second.ref.asset_id){EXPECT_EQ(item["result"],"restored");other_done=true;}
  }
  EXPECT_TRUE(rejected);EXPECT_TRUE(other_done);EXPECT_EQ(bytes(w.zip()),raced);EXPECT_TRUE(fs::exists(asset_path(w.root,second.ref.asset_id)));
  EXPECT_TRUE(fs::is_empty(w.root/".am/.am-tmp"));
}
TEST(BackupRestoreAssets, RegistryMarksSelectiveCommandsDangerousAndRequiresModify) {
  RecordProperty("req","K-120|ADR-0030");am::automation::CommandRegistry registry;take(am::application::register_backup_commands(registry));
  for(const auto id:{"am.library.restore-assets","am.library.restore-userdata"}) {
    const auto* command=registry.find(id);ASSERT_NE(command,nullptr);EXPECT_TRUE(command->dangerous);EXPECT_EQ(command->permission,am::contracts::CommandPermission::modify);
    am::contracts::CommandInvocation invocation;const auto denied=registry.invoke_as(id,invocation,am::contracts::CommandPermission::read);ASSERT_FALSE(denied);EXPECT_EQ(denied.error().code,am::Errc::permission_denied);
  }
}
} // namespace

namespace {
// T-055: restore planning reads present assets from a compatible index.
void set_index(World& w,const std::string& sql) {
  auto db=take(am::db::Connection::open(w.root/".am/index.sqlite",false));take(db.exec(sql));
}
bool warned(const backup::Outcome& out,std::string_view id) {
  return std::any_of(out.diagnostics.begin(),out.diagnostics.end(),[&](const auto& e){return e.message_id==id;});
}
TEST(BackupRestoreAssets, CompatibleIndexPlansWithoutDirectoryWalks) {
  RecordProperty("req","K-119|K-120|ADR-0030");World w;const auto root=fixture(w);
  std::size_t walks=0;auto o=options();o.with_userdata=true;o.hooks.on_walk=[&](const fs::path&){++walks;};
  o.dry_run=true;const auto plan=take(backup::restore_assets(root,w.root,o));
  EXPECT_EQ(walks,0u);EXPECT_FALSE(warned(plan,"am.backup.index_unavailable_walk"));
  ASSERT_EQ(plan.value["assets"].size(),1);EXPECT_EQ(plan.value["assets"][0]["class"],"identical");
  o.dry_run=false;const auto applied=take(backup::restore_assets(root,w.root,o));
  EXPECT_EQ(applied.status,backup::Status::success);EXPECT_EQ(walks,0u);
}
TEST(BackupRestoreAssets, RebuildRequiredWalksOnceWithAWarning) {
  RecordProperty("req","K-119|K-120|ADR-0030");World w;const auto root=fixture(w);
  set_index(w,"UPDATE meta SET value='1' WHERE key='rebuild_required'");
  std::size_t walks=0;auto o=options();o.with_userdata=true;o.hooks.on_walk=[&](const fs::path&){++walks;};
  const auto applied=take(backup::restore_assets(root,w.root,o));
  EXPECT_EQ(applied.status,backup::Status::success);EXPECT_TRUE(warned(applied,"am.backup.index_unavailable_walk"));
  EXPECT_EQ(walks,2u);  // assets/ and trash/, one pass for both the plan and the userdata merge
  ASSERT_EQ(applied.value["assets"].size(),1);EXPECT_EQ(applied.value["assets"][0]["result"],"identical");
}
TEST(BackupRestoreAssets, ZipRemovedOutsideTheProgramIsNotAPresentLinkEndWithACompatibleIndex) {
  RecordProperty("req","K-119|K-120|ADR-0030");World w;
  // T-057: the index still lists the second asset, but its ZIP was deleted
  // outside the program before any sync. The relation to it must not be
  // restored, exactly as when the plan walks the disk (rebuild required).
  std::string second;
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));second=take(c.create(request(w.source))).change.ref.asset_id;
    auto db=am::db::Connection::borrow(c.library().database(am::library::DatabaseKind::userdata));
    const auto first=w.asset.ref.asset_id;const auto a=std::min(first,second),b=std::max(first,second);
    take(db.exec("INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,created_at,updated_at) VALUES('rel','"+a+"',1,'"+b+"',1,'related','2020','2020')"));
  }
  const auto root=fixture(w);
  {auto l=take(am::library::Library::open(w.root,writable()));auto db=am::db::Connection::borrow(l.database(am::library::DatabaseKind::userdata));take(db.exec("DELETE FROM relations"));}
  fs::path removed;
  for(const auto& e:fs::recursive_directory_iterator(w.root/"assets"))if(e.path().stem()==second)removed=e.path();
  ASSERT_FALSE(removed.empty());fs::remove(removed);
  auto o=options();o.all=false;o.asset_ids={w.asset.ref.asset_id};o.with_userdata=true;o.dry_run=true;
  std::size_t walks=0;o.hooks.on_walk=[&](const fs::path&){++walks;};
  const auto indexed=take(backup::restore_assets(root,w.root,o));
  EXPECT_EQ(walks,0u);EXPECT_FALSE(warned(indexed,"am.backup.index_unavailable_walk"));
  std::size_t relations=0;
  for(const auto& row:indexed.value["userdata"]["rows"])if(row["table"]=="relations") {
    ++relations;EXPECT_EQ(row["class"],"not_selected")<<row.dump();EXPECT_EQ(row["reason"],"missing_endpoint")<<row.dump();
  }
  EXPECT_EQ(relations,1u);
  set_index(w,"UPDATE meta SET value='1' WHERE key='rebuild_required'");
  const auto walked=take(backup::restore_assets(root,w.root,o));
  EXPECT_EQ(walks,2u);EXPECT_EQ(indexed.value["userdata"],walked.value["userdata"]);
}
TEST(BackupRestoreAssets, IndexThatDivergesFromDiskIsRefusedUnderTheCommitLock) {
  RecordProperty("req","K-119|K-120|ADR-0030");World w;const auto root=fixture(w);change(w);const auto before=bytes(w.zip());
  // Same path, size and mtime as the file, but a stale manifest digest: the
  // plan trusts the index hint, the replacement check under the lock does not.
  const std::string stale(64,'0');
  set_index(w,"UPDATE assets SET manifest_sha256='"+stale+"' WHERE asset_id='"+w.asset.ref.asset_id+"'");
  auto o=options();o.on_conflict="replace";o.yes=true;
  o.dry_run=true;const auto plan=take(backup::restore_assets(root,w.root,o));
  ASSERT_EQ(plan.value["assets"].size(),1);EXPECT_EQ(plan.value["assets"][0]["current"]["manifest_sha256"],stale);
  o.dry_run=false;const auto result=take(backup::restore_assets(root,w.root,o));
  EXPECT_EQ(result.status,backup::Status::partial);
  EXPECT_EQ(result.value["assets"][0]["problem"]["message_id"],"am.repo.import_current_changed");EXPECT_EQ(bytes(w.zip()),before);
}
std::string paths_utf8(const fs::path& path){const auto text=path.u8string();return std::string(text.begin(),text.end());}
void sql(const fs::path& database,const std::string& text) {
  sqlite3* db=nullptr;ASSERT_EQ(sqlite3_open(paths_utf8(database).c_str(),&db),SQLITE_OK);
  char* message=nullptr;const auto rc=sqlite3_exec(db,text.c_str(),nullptr,nullptr,&message);
  const std::string detail=message?message:"";sqlite3_free(message);sqlite3_close(db);ASSERT_EQ(rc,SQLITE_OK)<<detail;
}
// A4-001: the reader accepts a last root manifest, just like asset verify.
TEST(BackupRestoreAssets, AuditA4001LastManifest) {
  RecordProperty("req","K-118|K-119");World w;
  const auto alternate=w.work/"last.zip";
  {
    auto archive=take(am::asset_zip::ZipArchive::open(take(am::asset_zip::file_source(w.zip()))));
    auto writer=take(am::asset_zip::ZipWriter::create(take(am::asset_zip::file_sink(alternate))));
    am::asset_zip::ReadBudget budget(1000000);
    for(std::size_t i=1;i<archive.entries().size();++i)take(writer.copy_raw(archive,i,budget));
    take(writer.copy_raw(archive,0,budget));take(writer.finish());
  }
  write(w.zip(),bytes(alternate));
  ASSERT_EQ(take(am::repository::verify_container(w.zip())).v1,am::repository::CheckStatus::passed);
  const auto root=fixture(w);backup::VerifyOptions v;v.level=backup::Level::structure;
  EXPECT_EQ(take(backup::verify(root,v)).status,backup::Status::success);
  const auto probe=backup::probe_directory_publication(w.work);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")return;
  take(probe);const auto dest=w.work/"copies";fs::create_directory(dest);
  backup::BackupOptions o;o.storage=writable();const auto copy=take(backup::create(w.root,dest,o));
  backup::RestoreOptions r;r.storage=writable();const auto restored=w.work/"restored";
  take(backup::restore(fs::path(copy.value["path"].get<std::string>()),restored,r));
  EXPECT_EQ(bytes(asset_path(restored,w.asset.ref.asset_id)),bytes(alternate));
}

// A4-003: the outer ZIP digest alone is insufficient.
TEST(BackupRestoreAssets, AuditA4003InternalManifestDigest) {
  RecordProperty("req","K-119");World w;const auto root=fixture(w),path=root/"backup-manifest.json";
  auto m=Json::parse(bytes(path));m["assets"][0]["manifest_sha256"]=std::string(64,'0');write(path,m.dump());
  backup::VerifyOptions v;v.storage=writable();v.work=w.work/"trial";v.level=backup::Level::structure;
  EXPECT_EQ(take(backup::verify(root,v)).status,backup::Status::success);
  for(auto level:{backup::Level::content,backup::Level::trial}) {
    v.level=level;const auto out=take(backup::verify(root,v));
    EXPECT_EQ(out.status,backup::Status::check_failed);EXPECT_EQ(out.value.at("verified"),false);
    EXPECT_FALSE(fs::exists(v.work));
  }
}

// A4-004: T-079 already checks mandatory columns, including saved_searches.name.
TEST(BackupRestoreAssets, AuditA4004MissingRequiredColumn) {
  RecordProperty("req","K-119|K-120");World w;const auto root=fixture(w),path=root/"backup-manifest.json";
  const auto db=root/"library/.am/userdata.sqlite";
  sql(db,"ALTER TABLE saved_searches RENAME COLUMN name TO old_label");
  auto m=Json::parse(bytes(path));m["userdata"]["size"]=std::to_string(fs::file_size(db));
  m["userdata"]["sha256"]=hexhash(db);write(path,m.dump());
  backup::VerifyOptions v;v.storage=writable();v.work=w.work/"trial";v.level=backup::Level::copied;
  EXPECT_EQ(take(backup::verify(root,v)).status,backup::Status::success);
  for(auto level:{backup::Level::structure,backup::Level::content,backup::Level::trial}) {
    v.level=level;const auto out=take(backup::verify(root,v));
    EXPECT_EQ(out.status,backup::Status::check_failed);EXPECT_EQ(out.value.at("message_id"),"am.backup.database_invalid");
  }
  // T-113: assets alone must not open the damaged database. Requesting
  // related rows still exercises the mandatory column validation.
  auto assets=options();
  EXPECT_EQ(take(backup::restore_assets(root,w.root,assets)).status,backup::Status::success);
  assets.with_userdata=true;
  EXPECT_FALSE(backup::restore_assets(root,w.root,assets));
  backup::RestoreUserdataOptions u;u.storage=writable();EXPECT_FALSE(backup::restore_userdata(root,w.root,u));
  backup::RestoreOptions r;r.storage=writable();EXPECT_FALSE(backup::restore(root,v.work,r));EXPECT_FALSE(fs::exists(v.work));
}

TEST(BackupRestoreAssets, LossesKeepCollectionSlotsAndRequireSeparateConsents) {
  RecordProperty("req","K-119|K-120|ADR-0030");
  World w;
  const auto probe=backup::probe_directory_publication(w.work);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);
  const auto id=w.asset.ref.asset_id;
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));
    for(int i=0;i<5;++i) take(c.create(request(w.source)));
  }
  sql(w.root/".am/userdata.sqlite","INSERT INTO collection_items VALUES('confirmed','"+id+"','2020',1)");
  const auto root=fixture(w),intact=w.work/"intact",target=w.work/"out";
  fs::copy(root,intact,fs::copy_options::recursive);
  auto m=Json::parse(bytes(root/"backup-manifest.json"));
  std::vector<fs::path> others;
  for(const auto& asset:m.at("assets")) if(asset.at("asset_id")!=id)
    others.push_back(root/asset.at("path").get<std::string>());
  for (std::size_t i=0;i<m.at("assets").size();++i)
    if (m.at("assets")[i].at("asset_id")==others[4].stem().string()) invalidate_v3(root,i);
  fs::remove(asset_path(root/"library",id));
  fs::resize_file(others[0],7);
  auto altered=bytes(others[1]);
  altered.at(altered.size()/2)^=1;
  write(others[1],altered);
  backup::RestoreOptions o;
  o.storage=writable();
  o.hooks.on_open=[&](const auto& p,bool) {
    if(p==others[2]) throw am::Error::make(am::Errc::io_error,"Injected read failure").id("am.backup.io_error");
  };
  auto denied=take(backup::restore(root,target,o));
  ASSERT_EQ(denied.status,backup::Status::refused);
  ASSERT_EQ(denied.value.at("damaged_assets").size(),5u);
  std::set<std::string> reasons;
  for(const auto& loss:denied.value.at("damaged_assets")) reasons.insert(loss.at("reason").get<std::string>());
  EXPECT_EQ(reasons,(std::set<std::string>{"missing","size_mismatch","hash_mismatch","unreadable","source_damaged"}));
  EXPECT_FALSE(fs::exists(target));
  o.skip_damaged=true;
  auto done=take(backup::restore(root,target,o));
  ASSERT_EQ(done.status,backup::Status::partial);
  EXPECT_EQ(done.value.at("restored"),1);
  EXPECT_EQ(done.value.at("skipped_damaged"),denied.value.at("damaged_assets"));
  EXPECT_EQ(bytes(asset_path(target,others[3].stem().string())),bytes(others[3]));
  auto check_slot=[&] {
    am::library::OpenOptions ro;
    ro.mode=am::library::Mode::read_only;
    auto c=take(am::catalog::Catalog::open(target,ro));
    EXPECT_FALSE(take(c.indexer().rebuild_required()));
    am::catalog::LibraryVerifyOptions v;
    v.level=am::catalog::LibraryVerifyLevel::full;
    auto report=take(c.verify(v));
    EXPECT_FALSE(report.database_failed);
    EXPECT_EQ(report.corrupt+report.unreadable,0u);
    auto db=am::db::Connection::borrow(c.library().database(am::library::DatabaseKind::userdata));
    auto q=take(db.prepare("SELECT asset_id FROM collection_items WHERE coll_id='confirmed'"));
    ASSERT_EQ(take(q.step()),am::db::Step::row);
    EXPECT_EQ(take(q.text(0)),id);
  };
  check_slot();
  auto selected=options();
  selected.all=false;selected.asset_ids={id};
  EXPECT_EQ(take(backup::restore_assets(intact,target,selected)).status,backup::Status::success);
  EXPECT_EQ(bytes(asset_path(target,id)),bytes(w.zip()));
  check_slot();
  const auto empty=w.work/"empty";
  o.without_userdata=true;
  EXPECT_EQ(take(backup::restore(intact,empty,o)).status,backup::Status::invalid_arguments);
  EXPECT_FALSE(fs::exists(empty));
  write(root/"library/.am/userdata.sqlite","bad");
  o.without_userdata=false;
  EXPECT_FALSE(backup::restore(root,empty,o));
  o.without_userdata=true;o.skip_damaged=false;
  EXPECT_EQ(take(backup::restore(root,empty,o)).status,backup::Status::refused);
  EXPECT_FALSE(fs::exists(empty));
  o.skip_damaged=true;
  const auto without=take(backup::restore(root,empty,o));
  EXPECT_EQ(without.status,backup::Status::partial);
  EXPECT_EQ(without.value.at("without_userdata"),true);
  auto db=take(am::db::Connection::open(empty/".am/userdata.sqlite",true));
  auto q=take(db.prepare("SELECT count(*) FROM collections WHERE coll_id='confirmed'"));
  ASSERT_EQ(take(q.step()),am::db::Step::row);
  EXPECT_EQ(q.integer(0),0);
  fs::remove(others[3]);
  EXPECT_EQ(take(backup::restore(root,w.work/"none",o)).status,backup::Status::refused);
  EXPECT_FALSE(fs::exists(w.work/"none"));
  fs::remove(root/"library/am-library.toml");
  EXPECT_TRUE(backup::inspect_copy(root));
  EXPECT_FALSE(backup::restore(root,w.work/"bad-config",o));
  EXPECT_FALSE(fs::exists(w.work/"bad-config"));
}

TEST(BackupRestoreAssets, LateDamageReplansOrAbortsAndCleansUp) {
  RecordProperty("req","K-119|K-120|ADR-0030");
  World w;
  const auto probe=backup::probe_directory_publication(w.work);
  if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
  take(probe);
  {
    auto c=take(am::catalog::Catalog::open(w.root,writable()));
    take(c.create(request(w.source)));
  }
  const auto root=fixture(w),target=w.work/"out",zip=asset_path(root/"library",w.asset.ref.asset_id);
  backup::RestoreOptions o;
  o.storage=writable();o.skip_damaged=true;
  backup::RestoreReview review;
  review.manifest_digest=take(backup::inspect_copy(root))["manifest_digest"].get<std::string>();
  review.approved=take(backup::restore_reviewed(root,target,o,review)).value.at("plan");
  auto original=bytes(zip);
  write(zip,"late");
  const auto changed=take(backup::restore_reviewed(root,target,o,review));
  EXPECT_EQ(changed.value.at("plan").at("damaged")[0]["reason"],"size_mismatch");
  EXPECT_FALSE(fs::exists(target));
  write(zip,original);
  for(const auto phase:{backup::Point::zip_block,backup::Point::restore_temporary_created,
                        backup::Point::restore_asset,backup::Point::restore_before_publish}) {
    std::stop_source stop;
    o.stop=stop.get_token();
    o.hooks.point=[&](auto p,const auto&,auto)->am::Result<void>{
      if(p==phase) stop.request_stop();
      return {};
    };
    const auto cancelled=backup::restore(root,target,o);
    ASSERT_FALSE(cancelled);
    EXPECT_EQ(cancelled.error().code,am::Errc::cancelled);
    EXPECT_FALSE(fs::exists(target));
  }
  o.stop={};
  o.without_userdata=true;
  o.hooks.on_open=[](const fs::path& path,bool writing) {
    if(writing && path.filename()=="userdata.sqlite")
      throw am::Error::make(am::Errc::io_error,"Cannot write staging file").id("am.backup.io_error");
  };
  const auto local_failure=backup::restore(root,target,o);
  ASSERT_FALSE(local_failure);
  EXPECT_EQ(local_failure.error().code,am::Errc::io_error);
  EXPECT_FALSE(fs::exists(target));
  o.without_userdata=false;
  o.hooks.on_open={};
  // A destination failure must not be reported as backup damage.
  fs::path staging;
  o.hooks.point=[&](auto p,const fs::path& path,auto)->am::Result<void>{
    if(p==backup::Point::restore_temporary_created) staging=path;
    return {};
  };
  o.hooks.on_damage_lookup=[&] {
    fs::remove_all(staging/"assets");
    write(staging/"assets","not a directory");
  };
  const auto unwritable=backup::restore(root,target,o);
  ASSERT_FALSE(unwritable);
  EXPECT_NE(unwritable.error().message_id,"am.backup.check_failed");
  EXPECT_EQ(unwritable.error().ctx.asset_id,take(backup::inspect_copy(root))["assets"][0]["asset_id"].get<std::string>());
  EXPECT_FALSE(fs::exists(target));
  o.hooks.on_damage_lookup={};
  o.hooks.point=[&](auto p,const auto&,auto)->am::Result<void>{
    if(p==backup::Point::restore_temporary_created) write(zip,"changed after verification");
    return {};
  };
  const auto failed=backup::restore(root,target,o);
  ASSERT_FALSE(failed);
  EXPECT_EQ(failed.error().ctx.asset_id,w.asset.ref.asset_id);
  EXPECT_FALSE(fs::exists(target));
  for(const auto& e:fs::directory_iterator(w.work))
    EXPECT_FALSE(e.path().filename().string().starts_with(".am-restore-"));
}

// A4-005: the second endpoint was added outside the index, without sync.
TEST(BackupRestoreAssets, AuditA4005UnindexedEndpoint) {
  RecordProperty("req","K-119|K-120");
  for(bool trash:{false,true}) {
    World w;World other;const auto id=other.asset.ref.asset_id,first=w.asset.ref.asset_id;
    const auto db=w.root/".am/userdata.sqlite";
    sql(db,"INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,created_at,updated_at) VALUES('rel','"+
        std::min(first,id)+"',1,'"+std::max(first,id)+"',1,'related','2020','2020')");
    const auto root=fixture(w);sql(db,"DELETE FROM relations");
    write(trash?w.root/"trash"/(id+".zip"):asset_path(w.root,id),bytes(other.zip()));
    auto o=options();o.with_userdata=true;o.all=false;o.asset_ids={first};
    o.hooks.on_walk=[](const auto&){ADD_FAILURE()<<"Unexpected walk";};
    for(bool dry:{true,false}) {
      o.dry_run=dry;const auto out=take(backup::restore_assets(root,w.root,o));
      const auto& rows=out.value.at("userdata").at("rows");ASSERT_EQ(rows.size(),1u);
      EXPECT_EQ(rows[0].at("class"),"absent");
      EXPECT_EQ(out.value.at("userdata").at("inserted"),1);
      EXPECT_EQ(out.value.at("userdata").at("committed"),!dry);
    }
    auto connection=take(am::db::Connection::open(db));
    auto query=take(connection.prepare("SELECT rel_id FROM relations"));ASSERT_EQ(take(query.step()),am::db::Step::row);
    EXPECT_EQ(take(query.text(0)),"rel");
  }
}

// A4-008: every regular file under the root is accounted for.
TEST(BackupRestoreAssets, AuditA4008RootExtras) {
  RecordProperty("req","K-119");World w;const auto root=fixture(w);
  const std::set<std::string> expected{"notes.txt","more/notes.txt","library/notes.txt"};
  for(const auto& path:expected)write(root/path,"unexpected");
  backup::VerifyOptions o;o.level=backup::Level::copied;
  const auto out=take(backup::verify(root,o));EXPECT_EQ(out.status,backup::Status::success);
  EXPECT_EQ(out.value.at("extra_files").get<std::set<std::string>>(),expected);
  EXPECT_EQ(out.diagnostics.size(),1u);EXPECT_TRUE(warned(out,"am.backup.extra_files"));
}

// A4-011: mutations after content must not switch the source of the merge.
TEST(BackupRestoreAssets, AuditA4011PinnedUserdataAndManifest) {
  RecordProperty("req","K-119|K-120");
  for(const auto stage:{"verify.hashed","assets.userdata_planned"}) {
    World w;const auto root=fixture(w);
    const auto db=w.root/".am/userdata.sqlite";
    if(std::string_view(stage)=="verify.hashed") {
      sql(db,"DELETE FROM collections");
      backup::RestoreUserdataOptions o;o.storage=writable();
      o.hooks.stage=[&](std::string_view s){if(s==stage) {
        sql(root/"library/.am/userdata.sqlite","UPDATE collections SET name='Wrong'");
        write(root/"backup-manifest.json","{}");
      }};
      const auto merged=take(backup::restore_userdata(root,w.root,o));
      EXPECT_EQ(merged.status,backup::Status::success);
    } else {
      sql(db,"INSERT INTO collection_items VALUES('confirmed','"+w.asset.ref.asset_id+"','2020',1)");
      sql(root/"library/.am/userdata.sqlite","INSERT INTO collection_items VALUES('confirmed','"+w.asset.ref.asset_id+"','2020',1)");
      const auto path=root/"backup-manifest.json";auto m=Json::parse(bytes(path));const auto data=root/"library/.am/userdata.sqlite";
      m["userdata"]["size"]=std::to_string(fs::file_size(data));m["userdata"]["sha256"]=hexhash(data);write(path,m.dump());
      sql(db,"DELETE FROM collection_items;DELETE FROM collections");
      auto o=options();o.with_userdata=true;
      o.hooks.stage=[&](std::string_view s){if(s==stage)sql(data,"UPDATE collections SET name='Wrong'");};
      const auto merged=take(backup::restore_assets(root,w.root,o));EXPECT_EQ(merged.status,backup::Status::success);
    }
    auto connection=take(am::db::Connection::open(db));auto query=take(connection.prepare("SELECT name FROM collections"));
    ASSERT_EQ(take(query.step()),am::db::Step::row);EXPECT_EQ(take(query.text(0)),"Favorite");
    for(const auto& e:fs::directory_iterator(w.work))EXPECT_FALSE(e.path().filename().string().starts_with(".am-restore-"));
  }
}

// A4-011: the library owns the snapshot even before Catalog::open runs recovery.
TEST(BackupRestoreAssets, AuditA4011SelectiveInputLifetime) {
  RecordProperty("req","K-120|ADR-0030");
  World w;
  const auto root=fixture(w),temp=w.root/".am/.am-tmp";
  for(bool assets:{false,true})for(bool fail:{true,false}) {
    fs::path stage,space;
    backup::Hooks hooks;
    hooks.available_space=[&](const fs::path& p){space=p;return fs::space(p).available;};
    hooks.on_open=[&](const fs::path& p,bool writing){
      if(writing && p.filename()=="userdata.sqlite")stage=p.parent_path();
    };
    hooks.stage=[&](std::string_view point){
      if(point!="verify.hashed")return;
      EXPECT_EQ(space,temp);
      EXPECT_EQ(stage.parent_path(),temp);
      EXPECT_TRUE(stage.filename().string().starts_with("restore-input-"));
      EXPECT_EQ(bytes(stage/"userdata.sqlite"),bytes(root/"library/.am/userdata.sqlite"));
      if(fail)throw am::Error::make(am::Errc::io_error,"Injected pre-merge error").id("test.before_merge");
      am::commit::RecoveryOptions later;
      later.now+=later.orphan_age+std::chrono::hours(1);
      take(am::commit::recover(w.root,later));
      EXPECT_TRUE(fs::exists(stage/"userdata.sqlite"));
    };
    auto run=[&] {
      if(assets) {
        auto o=options();o.hooks=hooks;o.with_userdata=true;o.dry_run=true;
        return backup::restore_assets(root,w.root,o);
      }
      backup::RestoreUserdataOptions o;o.storage=writable();o.hooks=hooks;o.dry_run=true;
      return backup::restore_userdata(root,w.root,o);
    };
    const auto out=run();
    ASSERT_FALSE(stage.empty());
    if(fail) { ASSERT_FALSE(out);EXPECT_EQ(out.error().message_id,"test.before_merge"); }
    else {
      ASSERT_TRUE(out);EXPECT_EQ(out->status,backup::Status::success);
      EXPECT_FALSE(warned(*out,"am.library.recovery_incomplete"));
    }
    EXPECT_FALSE(fs::exists(stage));
    EXPECT_TRUE(fs::is_empty(temp));
    for(const auto& entry:fs::directory_iterator(w.work))
      EXPECT_FALSE(entry.path().filename().string().starts_with(".am-restore-"));
  }
}

// A4-011: recovery recognizes only abandoned inputs of the expected shape.
TEST(BackupRestoreAssets, AuditA4011RecoveryScope) {
  RecordProperty("req","K-120|ADR-0030");
  World w;
  const auto temp=w.root/".am/.am-tmp";
  const auto orphan=temp/("restore-input-"+am::Uuid::v4().to_string());
  const auto foreign=temp/("restore-input-"+am::Uuid::v4().to_string());
  const auto malformed=temp/"restore-input-other";
  write(orphan/"userdata.sqlite","partial");
  write(foreign/"notes","keep");
  write(malformed/"userdata.sqlite","keep");
  am::commit::RecoveryOptions later;
  later.now+=later.orphan_age+std::chrono::hours(1);
  later.preserve_orphans=true;
  take(am::commit::recover(w.root,later));
  EXPECT_TRUE(fs::exists(orphan));
  later.preserve_orphans=false;
  take(am::commit::recover(w.root,later));
  EXPECT_FALSE(fs::exists(orphan));
  EXPECT_EQ(bytes(foreign/"notes"),"keep");
  EXPECT_EQ(bytes(malformed/"userdata.sqlite"),"keep");
}

// A4-014: count membership operations for N and 2N known V3 failures.
TEST(BackupRestoreAssets, AuditA4014IndexedDamage) {
  RecordProperty("req","K-119|K-120");
  for(unsigned n:{4u,8u}) {
    World w;const auto probe=backup::probe_directory_publication(w.work);
    if(!probe&&probe.error().message_id=="am.backup.target_unsupported")GTEST_SKIP()<<am::to_log_string(probe.error());
    take(probe);
    {auto c=take(am::catalog::Catalog::open(w.root,writable()));for(unsigned i=1;i<n;++i)take(c.create(request(w.source)));}
    const auto root=fixture(w);for(unsigned i=0;i<n;++i)invalidate_v3(root,i);
    unsigned visits=0;backup::RestoreOptions o;o.storage=writable();o.skip_damaged=true;
    o.hooks.on_damage_lookup=[&]{++visits;};
    const auto out=take(backup::restore(root,w.work/"restored",o));
    EXPECT_EQ(out.status,backup::Status::partial);EXPECT_EQ(out.value.at("restored"),0);
    EXPECT_EQ(out.value.at("skipped_damaged").size(),n);EXPECT_EQ(visits,n);
    RecordProperty("visits_"+std::to_string(n),static_cast<int>(visits));
  }
}

TEST(BackupRestoreAssets, FailedFinalUserdataMergeKeepsTheDryRunDocument) {
  RecordProperty("req","K-120|ADR-0030");World w;
  // T-056: before the final userdata merge the dry-run plan leaves the document
  // (kept as compact text). When the final merge fails, the document must be
  // the one it was before: the dry-run userdata plan in place, then userdata_error.
  const auto userdata=w.root/".am/userdata.sqlite";
  sql(userdata,"INSERT INTO collections(coll_id,name,created_at) VALUES('c-restored','Restored','2026-12-07');"
               "INSERT INTO collection_items VALUES('c-restored','"+w.asset.ref.asset_id+"','2026-12-07',1)");
  const auto root=fixture(w);
  sql(userdata,"DELETE FROM collection_items WHERE coll_id='c-restored';DELETE FROM collections WHERE coll_id='c-restored'");
  change(w);
  auto o=options();o.with_userdata=true;o.on_conflict="replace";o.yes=true;o.dry_run=true;
  const auto planned=take(backup::restore_assets(root,w.root,o));
  ASSERT_EQ(planned.status,backup::Status::success);ASSERT_FALSE(planned.value["userdata"]["rows"].empty());
  // After the asset is published another connection holds the userdata write
  // lock, so the final merge cannot begin its transaction.
  sqlite3* lock=nullptr;
  o.dry_run=false;
  o.hooks.point=[&](backup::Point point,const fs::path&,std::uint64_t)->am::Result<void> {
    if(point==backup::Point::restore_asset && !lock) {
      if(sqlite3_open(paths_utf8(userdata).c_str(),&lock)!=SQLITE_OK)return am::Error::make(am::Errc::io_error,"lock open");
      if(sqlite3_exec(lock,"BEGIN EXCLUSIVE",nullptr,nullptr,nullptr)!=SQLITE_OK)return am::Error::make(am::Errc::io_error,"lock begin");
    }
    return {};
  };
  const auto failed=take(backup::restore_assets(root,w.root,o));
  ASSERT_NE(lock,nullptr);sqlite3_exec(lock,"ROLLBACK",nullptr,nullptr,nullptr);sqlite3_close(lock);
  EXPECT_EQ(failed.status,backup::Status::partial);
  EXPECT_EQ(failed.value["assets"][0]["result"],"restored");
  ASSERT_TRUE(failed.value.contains("userdata_error"));
  EXPECT_EQ(failed.value["userdata"],planned.value["userdata"]);
  std::vector<std::string> keys;for(const auto& item:failed.value.items())keys.push_back(item.key());
  const auto at=[&](const char* key){return std::find(keys.begin(),keys.end(),key)-keys.begin();};
  EXPECT_LT(at("userdata"),at("userdata_error"));EXPECT_EQ(keys.back(),"userdata_error");
}
} // namespace
