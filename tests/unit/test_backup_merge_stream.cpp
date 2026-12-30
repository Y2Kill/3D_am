// T-055: the streaming userdata merge must reproduce the T-039 algorithm
// (tests/unit/merge_oracle.hpp) row for row on data larger than one table
// scan, with inserts, updates, keep/backup conflicts, automatic parents,
// AssetID remapping and order-dependent secondary-key collisions.
#include <gtest/gtest.h>
#include <sqlite3.h>
#include <cstdio>
#include "fault_world.hpp"
#include "merge_oracle.hpp"
#include "am/storage/library/backup.hpp"

namespace {
using namespace fault_test;
using am::library::DatabaseKind;
using Json = am::repository::Json;

std::string id(const char* prefix, int i) {
  char text[32];std::snprintf(text,sizeof text,"%s%03d",prefix,i);return text;
}
void exec(sqlite3* db,const std::string& sql) {
  char* message=nullptr;
  if(sqlite3_exec(db,sql.c_str(),nullptr,nullptr,&message)!=SQLITE_OK) {
    const std::string text=message?message:"sqlite error";sqlite3_free(message);throw std::runtime_error(text+": "+sql);
  }
}
// Deterministic rows; the target holds a FK-consistent subset with conflicts.
void fill(sqlite3* db,bool target) {
  exec(db,"BEGIN");
  for(int i=0;i<120;++i) {
    const bool head=i%6==0;
    if(target && !(head || i%4==0))continue;
    const auto parent=head?std::string("NULL"):"'"+id("c",i-i%6)+"'";
    const auto name=target && i%5==0?"T"+std::to_string(i):"N"+std::to_string(i);
    exec(db,"INSERT INTO collections VALUES('"+id("c",i)+"','"+name+"',"+parent+",'manual',"+std::to_string(i)+",'2020')");
  }
  for(int i=0;i<100;++i) {
    if(!target || i%2==0)
      exec(db,"INSERT INTO attention_marks VALUES('"+id("a",i)+"','"+(target?"mine":"saved")+"','2020','2021')");
  }
  for(int i=0;i<300;++i) {
    const int c=i%120;
    if(target && !(i%3==0 && (c%6==0 || c%4==0)))continue;
    const auto position=target && i%2==0?1000+i:i;
    exec(db,"INSERT INTO collection_items VALUES('"+id("c",c)+"','"+id("a",i%150)+"','2020',"+std::to_string(position)+")");
  }
  for(int i=0;i<40;++i) {
    if(target && i%3!=0)continue;
    exec(db,"INSERT INTO tag_dict VALUES('"+id("t",i)+"','"+(target && i%2==0?"Target":"Display")+"',NULL,'2020')");
  }
  for(int i=0;i<60;++i) {
    if(target && !(i%4==0 && (i%40)%3==0))continue;
    exec(db,"INSERT INTO tag_aliases VALUES('"+id("alias",i)+"','"+id("t",i%40)+"')");
  }
  for(int i=0;i<39;++i) {
    if(target)break;
    exec(db,"INSERT INTO tag_relations(tag_a,tag_b,kind,created_at) VALUES('"+id("t",i)+"','"+id("t",i+1)+"','related','2020')");
  }
  auto relation=[&](const std::string& rel,const std::string& a,const std::string& b,const std::string& note) {
    exec(db,"INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,note,created_at,updated_at) VALUES('"+rel+"','"+a+"',1,'"+b+"',1,'related','"+note+"','2020','2020')");
  };
  for(int i=0;i<100;++i) {
    if(target && i%3!=0)continue;
    relation(id("r",i),id("a",i),id("a",i+1),target && i%2==0?"T":"S");
  }
  if(target) {
    relation("r_upd1","x1","y1","target");  // holds the pair that r_aaa inserts earlier in key order
    relation("r_upd2","x2","y2","target");  // frees the pair that r_zzz inserts later in key order
    relation("tz","x3","y3","target");      // target-only holder for r_new
  } else {
    relation("r_aaa","x1","y1","S");
    relation("r_upd1","x1","y9","S");
    relation("r_upd2","x2","y8","S");
    relation("r_zzz","x2","y2","S");
    relation("r_new","x3","y3","S");
  }
  for(int i=0;i<30;++i) {
    if(target && i%2==0)continue;
    exec(db,"INSERT INTO saved_searches VALUES('"+id("s",i)+"','S"+std::to_string(i)+"','{}','2020','2020')");
  }
  exec(db,"COMMIT");
}
struct Db {
  sqlite3* raw=nullptr;
  explicit Db(const fs::path& path) {
    const auto text=path.u8string();
    if(sqlite3_open_v2(std::string(text.begin(),text.end()).c_str(),&raw,SQLITE_OPEN_READWRITE,nullptr)!=SQLITE_OK)throw std::runtime_error("open");
    sqlite3_extended_result_codes(raw,1);exec(raw,"PRAGMA foreign_keys=ON");
  }
  ~Db(){if(raw)sqlite3_close(raw);}
};
fs::path snapshot(World& world,bool target) {
  auto l=take(am::library::Library::open(world.root,writable()));fill(l.database(DatabaseKind::userdata),target);
  const auto path=world.work/(target?"target.sqlite":"source.sqlite");
  take(am::library::backup_database(l.database(DatabaseKind::userdata),path));return path;
}
Json dump(sqlite3* db) {
  Json all=Json::object();
  for(const char* table:{"collections","tag_dict","relations","collection_items","saved_searches","tag_aliases","tag_relations",
      "category_tree","field_defs","suggestion_decisions","dedup_reviews","attention_marks"}) {
    sqlite3_stmt* q=nullptr;sqlite3_prepare_v2(db,(std::string("SELECT * FROM ")+table+" ORDER BY 1,2").c_str(),-1,&q,nullptr);
    Json rows=Json::array();
    while(sqlite3_step(q)==SQLITE_ROW) {
      Json row=Json::array();
      for(int c=0;c<sqlite3_column_count(q);++c)row.push_back(merge_oracle::cell(q,c));
      rows.push_back(std::move(row));
    }
    sqlite3_finalize(q);all[table]=std::move(rows);
  }
  return all;
}
struct Pair {
  am::library::UserdataMergeResult streaming,reference;
  Json streaming_rows,reference_rows;
};
Pair run(const fs::path& source,const fs::path& target,const fs::path& work,const am::library::UserdataMergeOptions& options,const std::string& label) {
  const auto a=work/(label+"-stream.sqlite"),b=work/(label+"-oracle.sqlite");
  fs::copy_file(target,a,fs::copy_options::overwrite_existing);fs::copy_file(target,b,fs::copy_options::overwrite_existing);
  Pair out;
  {Db db(a);out.streaming=take(am::library::merge_userdata(db.raw,source,options));out.streaming_rows=dump(db.raw);}
  {Db db(b);out.reference=take(merge_oracle::merge_userdata(db.raw,source,options));out.reference_rows=dump(db.raw);}
  return out;
}
void expect_same(const Pair& p) {
  EXPECT_EQ(p.streaming.plan,p.reference.plan);
  EXPECT_EQ(p.streaming.unresolved,p.reference.unresolved);
  EXPECT_EQ(p.streaming.confirmation_required,p.reference.confirmation_required);
  EXPECT_EQ(p.streaming.partial,p.reference.partial);
  EXPECT_EQ(p.streaming.committed,p.reference.committed);
  EXPECT_EQ(p.streaming.inserted,p.reference.inserted);
  EXPECT_EQ(p.streaming.updated,p.reference.updated);
  EXPECT_EQ(p.streaming_rows,p.reference_rows);
}
std::string result_of(const Json& plan,const std::string& table,const std::string& column,const std::string& value) {
  for(const auto& row:plan)if(row["table"]==table && row["key"].value(column,std::string{})==value)return row["result"].get<std::string>();
  return "missing";
}

TEST(BackupMergeStream, StreamingMergeMatchesTheT039AlgorithmRowForRow) {
  RecordProperty("req","K-118|K-119|K-120");
  World from,into;const auto source=snapshot(from,false);const auto target=snapshot(into,true);
  struct Case { std::string label; std::vector<std::string> tables; std::string conflict; bool yes, dry; };
  const std::vector<Case> cases={
    {"all-unresolved",{},"",false,false},{"all-keep",{},"keep",false,false},{"all-backup-unconfirmed",{},"backup",false,false},
    {"all-backup",{},"backup",true,false},{"all-backup-dry",{},"backup",true,true},
    {"children-keep",{"collection_items","tag_aliases","tag_relations"},"keep",false,false},
    {"children-backup",{"collection_items","tag_aliases","tag_relations"},"backup",true,false},
    {"relations-keep",{"relations"},"keep",false,false},{"relations-backup",{"relations"},"backup",true,false}};
  for(const auto& c:cases) {
    SCOPED_TRACE(c.label);
    am::library::UserdataMergeOptions o;o.tables=c.tables;o.on_conflict=c.conflict;o.yes=c.yes;o.dry_run=c.dry;
    const auto p=run(source,target,into.work,o,c.label);expect_same(p);
    EXPECT_GT(p.streaming.plan.size(),c.tables==std::vector<std::string>{"relations"}?100u:300u);
  }
  am::library::UserdataMergeOptions o;o.tables={"relations"};o.on_conflict="backup";o.yes=true;
  const auto p=run(source,target,into.work,o,"relations-check");
  // The fixture is meaningful only if both order-dependent cases occur.
  EXPECT_EQ(result_of(p.streaming.plan,"relations","rel_id","r_aaa"),"key_collision");
  EXPECT_EQ(result_of(p.streaming.plan,"relations","rel_id","r_zzz"),"applied");
  EXPECT_EQ(result_of(p.streaming.plan,"relations","rel_id","r_new"),"key_collision");
  o.on_conflict="keep";const auto kept=run(source,target,into.work,o,"relations-kept");
  EXPECT_EQ(result_of(kept.streaming.plan,"relations","rel_id","r_zzz"),"key_collision");
}
TEST(BackupMergeStream, RestoreAssetsSelectionAndCopyRemappingMatchTheT039Algorithm) {
  RecordProperty("req","K-118|K-119|K-120");
  World from,into;const auto source=snapshot(from,false);const auto target=snapshot(into,true);
  std::map<std::string,std::string> ids;std::set<std::string> present;
  for(int i=0;i<151;++i)present.insert(id("a",i));
  for(int i=0;i<90;++i) {
    const auto asset=id("a",i);ids[asset]=i%5==0?id("copy-",i):asset;present.insert(ids[asset]);
  }
  present.erase(id("a",95));  // a missing endpoint is explained, not transferred
  for(const std::string conflict:{"keep","backup"})for(const bool dry:{true,false}) {
    SCOPED_TRACE(conflict+(dry?" dry":" apply"));
    am::library::UserdataMergeOptions o;o.asset_ids=ids;o.present_assets=present;o.on_conflict=conflict;o.yes=true;o.dry_run=dry;
    const auto p=run(source,target,into.work,o,"assets-"+conflict+(dry?"-dry":""));expect_same(p);
    std::size_t omitted=0,automatic=0;
    for(const auto& row:p.streaming.plan){if(row["result"]=="not_transferred")++omitted;if(row["table"]=="collections")++automatic;}
    EXPECT_GT(omitted,0u);EXPECT_GT(automatic,0u);
  }
}
TEST(BackupMergeStream, PlanNeverWritesTheTargetAndApplyRechecksEveryRow) {
  RecordProperty("req","K-120|ADR-0030");
  World from,into;const auto source=snapshot(from,false);const auto target=snapshot(into,true);
  const auto path=into.work/"recheck.sqlite";fs::copy_file(target,path,fs::copy_options::overwrite_existing);
  Db db(path);const auto before=dump(db.raw);
  am::library::UserdataMergeOptions o;o.on_conflict="backup";o.yes=true;o.dry_run=true;
  const auto plan=take(am::library::merge_userdata(db.raw,source,o));EXPECT_EQ(dump(db.raw),before);
  ASSERT_GT(plan.updated,0u);ASSERT_GT(plan.inserted,0u);
  // Another writer changes a planned conflict row and then a planned absent
  // row between the read-only plan and the apply transaction: both refuse
  // the whole apply and leave the target as the other writer left it.
  for(const std::string change:{"UPDATE collections SET name='Raced' WHERE coll_id='c000'",
                                "INSERT INTO saved_searches VALUES('s000','Raced','{}','2021','2021')"}) {
    SCOPED_TRACE(change);
    const auto raced=into.work/"raced.sqlite";fs::copy_file(target,raced,fs::copy_options::overwrite_existing);
    Db mine(raced);
    o.dry_run=false;
    o.before_apply=[&]()->am::Result<void>{Db other(raced);exec(other.raw,change);return {};};
    const auto refused=am::library::merge_userdata(mine.raw,source,o);
    ASSERT_FALSE(refused);EXPECT_EQ(refused.error().message_id,"am.backup.conflict");
    Db fresh(target);auto expected=dump(fresh.raw);
    const auto rows=dump(mine.raw);
    EXPECT_EQ(rows["relations"],expected["relations"]);EXPECT_EQ(rows["tag_dict"],expected["tag_dict"]);
  }
}
} // namespace
