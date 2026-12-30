#include <gtest/gtest.h>
#include <sqlite3.h>
#include "fault_world.hpp"
#include "am/storage/library/backup.hpp"

namespace {
using namespace fault_test;
using am::library::DatabaseKind;
am::db::Connection user(am::library::Library& l){return am::db::Connection::borrow(l.database(DatabaseKind::userdata));}
std::string scalar(am::db::Connection& db,const std::string& sql){auto q=take(db.prepare(sql));if(take(q.step())!=am::db::Step::row)throw std::runtime_error("Missing scalar");return take(q.text(0));}
fs::path snapshot(World& world,const std::function<void(am::db::Connection&)>& prepare) {
  auto l=take(am::library::Library::open(world.root,writable()));auto db=user(l);prepare(db);
  const auto path=world.work/"userdata.snapshot";take(am::library::backup_database(l.database(DatabaseKind::userdata),path));return path;
}
TEST(BackupRestoreUserdata, PlansDecisionsAndNeverDeletesTargetOnlyChildren) {
  RecordProperty("req","K-120|ADR-0030");World source,target;
  const auto from=snapshot(source,[](auto& db){take(db.exec("UPDATE collections SET name='Backup'; INSERT INTO saved_searches VALUES('new','New','{}','2020','2020')"));});
  auto l=take(am::library::Library::open(target.root,writable()));auto db=user(l);
  take(db.exec("UPDATE collections SET name='Target'; INSERT INTO collection_items VALUES('confirmed','target-only','2020',7)"));
  am::library::UserdataMergeOptions o;
  const auto pending=take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_TRUE(pending.unresolved);EXPECT_EQ(scalar(db,"SELECT count(*) FROM saved_searches"),"0");
  EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Target");
  o.on_conflict="backup";
  EXPECT_TRUE(take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o)).confirmation_required);
  EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Target");
  o.on_conflict="keep";const auto kept=take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_FALSE(kept.unresolved);EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Target");
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM saved_searches"),"1");
  o.on_conflict="backup";o.yes=true;take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Backup");
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM collection_items WHERE asset_id='target-only'"),"1");
  EXPECT_EQ(take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o)).updated,0);
}
TEST(BackupRestoreUserdata, FailuresIncludingSqliteFullRollbackWholeTransaction) {
  RecordProperty("req","K-120|ADR-0030");World source,target;
  const auto from=snapshot(source,[](auto& db){take(db.exec("UPDATE collections SET name='Changed'; INSERT INTO saved_searches VALUES('large',hex(zeroblob(524288)),'{}','2020','2020')"));});
  auto l=take(am::library::Library::open(target.root,writable()));auto db=user(l);
  am::library::UserdataMergeOptions o;o.on_conflict="backup";o.yes=true;
  o.after_row=[](std::string_view,std::size_t)->am::Result<void>{return am::Error::make(am::Errc::insufficient_space,"Injected storage failure").id("am.backup.insufficient_space");};
  auto failed=am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o);
  ASSERT_FALSE(failed);EXPECT_EQ(failed.error().code,am::Errc::insufficient_space);
  EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Favorite");EXPECT_EQ(scalar(db,"SELECT count(*) FROM saved_searches"),"0");
  o.after_row={};take(db.exec("PRAGMA max_page_count="+scalar(db,"PRAGMA page_count")));
  failed=am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o);
  ASSERT_FALSE(failed);EXPECT_EQ(failed.error().code,am::Errc::insufficient_space);
  EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Favorite");EXPECT_EQ(scalar(db,"SELECT count(*) FROM saved_searches"),"0");
}
TEST(BackupRestoreUserdata, SelectedChildrenPullMissingAncestorsAndRejectUnknownTables) {
  RecordProperty("req","K-120|ADR-0030");World source,target;
  const auto from=snapshot(source,[](auto& db){take(db.exec("INSERT INTO collections VALUES('parent','Parent',NULL,'manual',0,'2020'); INSERT INTO collections VALUES('child','Child','parent','manual',0,'2020'); INSERT INTO collection_items VALUES('child','asset','2020',NULL)"));});
  auto l=take(am::library::Library::open(target.root,writable()));auto db=user(l);
  am::library::UserdataMergeOptions o;o.tables={"collection_items"};o.dry_run=true;
  const auto plan=take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_EQ(plan.inserted,3);EXPECT_EQ(scalar(db,"SELECT count(*) FROM collections"),"1");
  std::size_t automatic=0;for(const auto& row:plan.plan)if(row["automatic_parent"]==true)++automatic;EXPECT_EQ(automatic,2);
  o.dry_run=false;take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_EQ(scalar(db,"SELECT count(*) FROM collections"),"3");auto check=take(db.prepare("PRAGMA foreign_key_check"));EXPECT_EQ(take(check.step()),am::db::Step::done);
  o.tables={"sqlite_schema"};const auto bad=am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o);ASSERT_FALSE(bad);EXPECT_EQ(bad.error().code,am::Errc::invalid_argument);
}
TEST(BackupRestoreUserdata, SecondaryKeyCollisionsArePartialAndVersionsMustMatch) {
  RecordProperty("req","K-120|ADR-0030");World source,target;
  const auto from=snapshot(source,[](auto& db){take(db.exec("INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,created_at,updated_at) VALUES('backup','a',1,'b',1,'related','2020','2020')"));});
  auto l=take(am::library::Library::open(target.root,writable()));auto db=user(l);
  take(db.exec("INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,created_at,updated_at) VALUES('target','a',1,'b',1,'related','2020','2020')"));
  am::library::UserdataMergeOptions o;o.tables={"relations"};
  const auto result=take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_TRUE(result.partial);ASSERT_EQ(result.plan.size(),1);EXPECT_EQ(result.plan[0]["result"],"key_collision");
  EXPECT_EQ(scalar(db,"SELECT rel_id FROM relations"),"target");
  take(db.exec("ALTER TABLE relations ADD COLUMN future TEXT"));
  auto mismatch=am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o);
  ASSERT_FALSE(mismatch);EXPECT_EQ(mismatch.error().message_id,"am.backup.schema_mismatch");
  take(db.exec("ALTER TABLE relations DROP COLUMN future; PRAGMA user_version=3"));const auto bad=am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o);ASSERT_FALSE(bad);EXPECT_EQ(bad.error().message_id,"am.backup.schema_mismatch");
}

TEST(BackupRestoreUserdata, IndependentCopyRemapsCollectionItemsAndExplainsOmittedRelations) {
  RecordProperty("req","K-120|ADR-0030");World source,target;
  const auto from=snapshot(source,[](auto& db){take(db.exec("INSERT INTO collection_items VALUES('confirmed','a','2020',NULL); INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,created_at,updated_at) VALUES('rel','a',1,'b',1,'related','2020','2020')"));});
  auto l=take(am::library::Library::open(target.root,writable()));auto db=user(l);
  am::library::UserdataMergeOptions o;o.asset_ids=std::map<std::string,std::string>{{"a","new-copy"}};o.present_assets={"a","b","new-copy"};o.on_conflict="keep";
  const auto result=take(am::library::merge_userdata(l.database(DatabaseKind::userdata),from,o));
  EXPECT_EQ(scalar(db,"SELECT asset_id FROM collection_items"),"new-copy");EXPECT_EQ(scalar(db,"SELECT count(*) FROM relations"),"0");
  bool explained=false;for(const auto& row:result.plan)if(row.value("reason",std::string{})=="independent_copy_relation")explained=true;EXPECT_TRUE(explained);
}

TEST(BackupRestoreUserdata, DryRunAndUnresolvedPlanNeverWriteOrBeginATransactionOnTheTarget) {
  RecordProperty("req","K-120|ADR-0030");World source,target;
  const auto from=snapshot(source,[](auto& db){take(db.exec("UPDATE collections SET name='Different'; INSERT INTO saved_searches VALUES('new','New','{}','2020','2020')"));});
  auto l=take(am::library::Library::open(target.root,writable()));auto* raw=l.database(DatabaseKind::userdata);
  int writes=0;
  sqlite3_set_authorizer(raw,[](void* count,int action,const char*,const char*,const char*,const char*)->int {
    if(action==SQLITE_INSERT || action==SQLITE_UPDATE || action==SQLITE_DELETE || action==SQLITE_TRANSACTION){++*static_cast<int*>(count);return SQLITE_DENY;}
    return SQLITE_OK;
  },&writes);
  am::library::UserdataMergeOptions o;o.dry_run=true;o.on_conflict="backup";o.yes=true;
  const auto dry=am::library::merge_userdata(raw,from,o);
  sqlite3_set_authorizer(raw,nullptr,nullptr);
  ASSERT_TRUE(dry)<<am::to_log_string(dry.error());EXPECT_FALSE(dry->committed);EXPECT_EQ(writes,0);
  o.dry_run=false;o.on_conflict.clear();
  sqlite3_set_authorizer(raw,[](void* count,int action,const char*,const char*,const char*,const char*)->int {
    if(action==SQLITE_INSERT || action==SQLITE_UPDATE || action==SQLITE_DELETE || action==SQLITE_TRANSACTION){++*static_cast<int*>(count);return SQLITE_DENY;}
    return SQLITE_OK;
  },&writes);
  const auto unresolved=am::library::merge_userdata(raw,from,o);sqlite3_set_authorizer(raw,nullptr,nullptr);
  ASSERT_TRUE(unresolved)<<am::to_log_string(unresolved.error());EXPECT_TRUE(unresolved->unresolved);EXPECT_EQ(writes,0);
  auto db=user(l);EXPECT_EQ(scalar(db,"SELECT name FROM collections"),"Favorite");EXPECT_EQ(scalar(db,"SELECT count(*) FROM saved_searches"),"0");
}
} // namespace
