#include "am/storage/library/backup.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/foundation/paths.hpp"
#include <sqlite3.h>
#include <memory>
#include <algorithm>
#include <set>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace am::library {
namespace {
Error failure(Errc code, std::string_view id, std::string detail = {}) {
  auto error = Error::make(code, "Database backup failed", std::move(detail)).in("storage.library.backup").id(std::string(id));
  if (code == Errc::insufficient_space) error.actions = {ErrorAction::free_space, ErrorAction::abort};
  return error;
}
Error sql_error(sqlite3* db, int rc) {
  if (auto space = am::db::insufficient_space_error(db, rc))
    return failure(Errc::insufficient_space, "am.backup.insufficient_space").caused_by(*space);
  const auto base = rc & 0xff;
  const auto code = base == SQLITE_BUSY || base == SQLITE_LOCKED ? Errc::locked :
                    base == SQLITE_NOMEM ? Errc::resource_exhausted :
                    base == SQLITE_CORRUPT || base == SQLITE_NOTADB ? Errc::corrupt_data :
                    base == SQLITE_READONLY || base == SQLITE_PERM ? Errc::read_only : Errc::io_error;
  return failure(code, "am.backup.database_error", db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
}
struct Database {
  sqlite3* raw = nullptr;
  ~Database() { if (raw) sqlite3_close(raw); }
  Database() = default;
  Database(const Database&) = delete;
  Database& operator=(const Database&) = delete;
};
Result<void> open(Database& db, const std::filesystem::path& path, int flags, bool immutable = false) {
  const auto native = paths::native(path).u8string();
  std::string filename(native.begin(), native.end());
  if (immutable) {
    filename = "file:";
    constexpr char hex[] = "0123456789abcdef";
    for (const auto byte : path.generic_u8string()) {
      const auto c = static_cast<unsigned char>(byte);
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == ':')
        filename += static_cast<char>(c);
      else { filename += '%'; filename += hex[c >> 4]; filename += hex[c & 15]; }
    }
    filename += "?mode=ro&immutable=1";
    flags |= SQLITE_OPEN_URI;
  }
  const auto rc = sqlite3_open_v2(filename.c_str(), &db.raw, flags, nullptr);
  if (rc != SQLITE_OK) return sql_error(db.raw, rc);
  sqlite3_extended_result_codes(db.raw, 1);
  return {};
}
Result<void> copy(sqlite3* source, sqlite3* target, const DatabaseCopyOptions& options) {
  if (!source || !target || source == target || options.pages_per_step <= 0)
    return failure(Errc::invalid_argument, "am.backup.database_invalid");
  auto cancelled = [] { return failure(Errc::cancelled, "am.backup.cancelled"); };
  if (options.stop.stop_requested()) return cancelled();
  // Separate destination connection, no transaction or statement on it. Rollback
  // journaling also permits page-size changes when restoring an initialized DB.
  auto configured = am::db::Connection::borrow(target).exec("PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL");
  if (!configured) return configured.error();
  auto* raw = sqlite3_backup_init(target, "main", source, "main");
  if (!raw) return sql_error(target, sqlite3_errcode(target));
  struct Finish { sqlite3_backup* handle; ~Finish() { if (handle) sqlite3_backup_finish(handle); } } finish{raw};
  while (true) {
    if (options.stop.stop_requested()) return cancelled();
    const auto rc = sqlite3_backup_step(raw, options.pages_per_step);
    if (rc != SQLITE_OK && rc != SQLITE_DONE) return sql_error(target, rc);
    if (options.after_step) {
      auto observed = options.after_step(sqlite3_backup_remaining(raw), sqlite3_backup_pagecount(raw));
      if (!observed) return observed.error();
    }
    if (rc == SQLITE_DONE) break;
  }
  const auto rc = sqlite3_backup_finish(raw);
  finish.handle = nullptr;
  if (rc != SQLITE_OK) return sql_error(target, rc);
  if (options.stop.stop_requested()) return cancelled();
  return {};
}
template<class F> Result<void> guard(F&& fn) {
  try { return fn(); }
  catch (const std::bad_alloc&) { return failure(Errc::resource_exhausted, "am.backup.out_of_memory"); }
  catch (const std::exception& error) { return failure(Errc::io_error, "am.backup.io_error", error.what()); }
  catch (...) { return failure(Errc::internal, "am.backup.internal"); }
}
} // namespace

Result<void> backup_database(sqlite3* source, const std::filesystem::path& destination, const DatabaseCopyOptions& options) {
  return guard([&]() -> Result<void> {
    if (std::filesystem::exists(paths::native(destination))) return failure(Errc::conflict, "am.backup.target_exists");
    Database target;
    auto opened = open(target, destination, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
    if (!opened) return opened.error();
    return copy(source, target.raw, options);
  });
}
Result<void> restore_database(const std::filesystem::path& source, const std::filesystem::path& destination,
                               const DatabaseCopyOptions& options) {
  return guard([&]() -> Result<void> {
    if (!std::filesystem::is_regular_file(paths::native(destination)))
      return failure(Errc::not_found, "am.backup.database_invalid");
    if (std::filesystem::equivalent(paths::native(source), paths::native(destination)))
      return failure(Errc::invalid_argument, "am.backup.target_invalid");
    Database from, to;
    auto opened = open(from, source, SQLITE_OPEN_READONLY, true);
    if (!opened) return opened.error();
    opened = open(to, destination, SQLITE_OPEN_READWRITE);
    if (!opened) return opened.error();
    return copy(from.raw, to.raw, options);
  });
}

namespace {
using MergeJson = repository::Json;
struct Statement {
  sqlite3* db;
  sqlite3_stmt* raw = nullptr;
  Statement(sqlite3* connection, const std::string& sql) : db(connection) {
    const auto rc = sqlite3_prepare_v2(db,sql.c_str(),-1,&raw,nullptr);
    if (rc != SQLITE_OK) throw sql_error(db,rc);
  }
  ~Statement() { if(raw) sqlite3_finalize(raw); }
  Statement(const Statement&) = delete;
  void bind(int index, const MergeJson& value) {
    int rc = SQLITE_MISMATCH;
    if(value.is_null()) rc=sqlite3_bind_null(raw,index);
    else if(value.is_number_integer()) rc=sqlite3_bind_int64(raw,index,value.get<std::int64_t>());
    else if(value.is_number_float()) rc=sqlite3_bind_double(raw,index,value.get<double>());
    else if(value.is_string()) {
      const auto& text=value.get_ref<const std::string&>();
      rc=sqlite3_bind_text64(raw,index,text.data(),text.size(),SQLITE_TRANSIENT,SQLITE_UTF8);
    } else if(value.is_binary()) {
      const auto& bytes=value.get_binary();
      rc=sqlite3_bind_blob64(raw,index,bytes.data(),bytes.size(),SQLITE_TRANSIENT);
    }
    if(rc!=SQLITE_OK) throw sql_error(db,rc);
  }
  int step() { return sqlite3_step(raw); }
};
MergeJson cell(sqlite3_stmt* row,int col) {
  switch(sqlite3_column_type(row,col)) {
    case SQLITE_NULL: return nullptr;
    case SQLITE_INTEGER: return sqlite3_column_int64(row,col);
    case SQLITE_FLOAT: return sqlite3_column_double(row,col);
    case SQLITE_TEXT: return std::string(reinterpret_cast<const char*>(sqlite3_column_text(row,col)),static_cast<std::size_t>(sqlite3_column_bytes(row,col)));
    case SQLITE_BLOB: {
      const auto* data=static_cast<const std::uint8_t*>(sqlite3_column_blob(row,col));
      const auto size=sqlite3_column_bytes(row,col);
      return MergeJson::binary(size ? std::vector<std::uint8_t>(data,data+size) : std::vector<std::uint8_t>{});
    }
    default: throw failure(Errc::corrupt_data,"am.backup.check_failed");
  }
}
void execute(sqlite3* db,const std::string& sql) {
  const auto rc=sqlite3_exec(db,sql.c_str(),nullptr,nullptr,nullptr);
  if(rc!=SQLITE_OK) throw sql_error(db,rc);
}
std::string quote(std::string_view name) {
  std::string result="\"";
  for(char c:name) {result+=c;if(c=='"')result+='"';}
  return result+'"';
}
struct MergeTable {
  std::string name;
  std::vector<std::string> columns,keys;
  std::vector<MergeJson> rows;
};
MergeTable table(sqlite3* db,const std::string& name) {
  MergeTable result;result.name=name;
  Statement info(db,"PRAGMA table_info("+quote(name)+")");
  std::map<int,std::string> keys;
  for(int rc=info.step();rc!=SQLITE_DONE;rc=info.step()) {
    if(rc!=SQLITE_ROW) throw sql_error(db,rc);
    const auto column=cell(info.raw,1).get<std::string>();result.columns.push_back(column);
    const auto key=sqlite3_column_int(info.raw,5);if(key)keys[key]=column;
  }
  for(const auto& [order,key]:keys) { (void)order;result.keys.push_back(key); }
  if(result.keys.empty()) throw failure(Errc::corrupt_data,"am.backup.schema_mismatch",name);
  Statement rows(db,"SELECT * FROM "+quote(name));
  for(int rc=rows.step();rc!=SQLITE_DONE;rc=rows.step()) {
    if(rc!=SQLITE_ROW) throw sql_error(db,rc);
    MergeJson row=MergeJson::object();
    for(std::size_t i=0;i<result.columns.size();++i)row[result.columns[i]]=cell(rows.raw,static_cast<int>(i));
    result.rows.push_back(std::move(row));
  }
  std::sort(result.rows.begin(),result.rows.end(),[&](const auto& a,const auto& b) {
    for(const auto& key:result.keys)if(a[key]!=b[key])return a[key]<b[key];
    return false;
  });
  return result;
}
std::string predicate(const MergeTable& t) {
  std::string where;
  for(const auto& key:t.keys){if(!where.empty())where+=" AND ";where+=quote(key)+" IS ?";}
  return where;
}
std::optional<MergeJson> find_row(sqlite3* db,const MergeTable& t,const MergeJson& row) {
  Statement query(db,"SELECT * FROM "+quote(t.name)+" WHERE "+predicate(t));
  int index=1;for(const auto& key:t.keys)query.bind(index++,row[key]);
  const auto rc=query.step();if(rc==SQLITE_DONE)return {};
  if(rc!=SQLITE_ROW)throw sql_error(db,rc);
  MergeJson result=MergeJson::object();
  for(std::size_t i=0;i<t.columns.size();++i)result[t.columns[i]]=cell(query.raw,static_cast<int>(i));
  if(query.step()!=SQLITE_DONE)throw failure(Errc::corrupt_data,"am.backup.check_failed","Nonunique primary key");
  return std::optional<MergeJson>(std::move(result));
}
int write_row(sqlite3* db,const MergeTable& t,const MergeJson& row,bool update) {
  std::string sql;
  if(update) {
    sql="UPDATE "+quote(t.name)+" SET ";
    for(const auto& col:t.columns)if(std::find(t.keys.begin(),t.keys.end(),col)==t.keys.end()) {
      if(sql.back()!=' ')sql+=',';
      sql+=quote(col)+"=?";
    }
    if(sql.back()==' ')return SQLITE_DONE;
    sql+=" WHERE "+predicate(t);
  } else {
    sql="INSERT INTO "+quote(t.name)+" (";
    for(const auto& col:t.columns){if(sql.back()!='(')sql+=',';sql+=quote(col);}
    sql+=") VALUES (";
    for(std::size_t i=0;i<t.columns.size();++i){if(i)sql+=',';sql+='?';}sql+=')';
  }
  Statement statement(db,sql);int index=1;
  for(const auto& col:t.columns)if(!update || std::find(t.keys.begin(),t.keys.end(),col)==t.keys.end())statement.bind(index++,row[col]);
  if(update)for(const auto& key:t.keys)statement.bind(index++,row[key]);
  return statement.step();
}
} // namespace
Result<UserdataMergeResult> merge_userdata(sqlite3* target,const std::filesystem::path& source,const UserdataMergeOptions& options) {
  try {
    if(!target || (!options.on_conflict.empty() && options.on_conflict!="keep" && options.on_conflict!="backup"))
      return failure(Errc::invalid_argument,"am.backup.target_invalid");
    const std::vector<std::string> names={"collections","tag_dict","relations","collection_items","saved_searches","tag_aliases",
      "tag_relations","category_tree","field_defs","suggestion_decisions","dedup_reviews"};
    std::set<std::string> selected(options.tables.begin(),options.tables.end());
    for(const auto& name:selected)if(std::find(names.begin(),names.end(),name)==names.end())
      return failure(Errc::invalid_argument,"am.backup.table_invalid",name);
    auto target_info=inspect_userdata(target);if(!target_info)return target_info.error();
    auto source_info=inspect_userdata(source);if(!source_info)return source_info.error();
    if(target_info->schema_version!=source_info->schema_version)return failure(Errc::unsupported,"am.backup.schema_mismatch");
    Database from;auto opened=open(from,source,SQLITE_OPEN_READONLY,true);if(!opened)return opened.error();
    // Plan against a private SQLite snapshot. Even a dry run that spills many
    // pages must never write provisional rows or WAL frames to the real target.
    sqlite3* const destination=target;
    Database preview;
    const auto memory_open=sqlite3_open_v2(":memory:",&preview.raw,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr);
    if(memory_open!=SQLITE_OK)return sql_error(preview.raw,memory_open);
    DatabaseCopyOptions copying;copying.stop=options.stop;
    auto cloned=copy(destination,preview.raw,copying);if(!cloned)return cloned.error();
    target=preview.raw;sqlite3_extended_result_codes(target,1);
    execute(target,"BEGIN IMMEDIATE");
    struct Rollback { sqlite3* db;bool committed=false;~Rollback(){if(!committed)sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);} } rollback{target};
    execute(target,"PRAGMA defer_foreign_keys=ON");
    std::map<std::string,MergeTable> tables;
    std::map<std::string,std::vector<MergeJson>> chosen;
    MergeJson omitted=MergeJson::array();
    for(const auto& name:names) {
      auto t=table(from.raw,name);const auto current=table(target,name);
      if(t.columns!=current.columns || t.keys!=current.keys)return failure(Errc::unsupported,"am.backup.schema_mismatch",name);
      for(const auto& row:t.rows) {
        bool include=selected.empty() || selected.contains(name);
        if(options.asset_ids) {
          include=false;
          if(name=="collection_items" || name=="suggestion_decisions") {
            const auto id=row["asset_id"].get<std::string>();include=options.asset_ids->contains(id);
            if(include && name=="suggestion_decisions" && options.asset_ids->at(id)!=id) {
              omitted.push_back({{"table",name},{"key",{{"decision_id",row["decision_id"]}}},{"class","not_selected"},
                {"action","skip"},{"result","not_transferred"},{"reason","copy_identity"}});
              include=false;
            }
          }
          else if(name=="relations") {
            const auto a=row["a_asset"].get<std::string>(),b=row["b_asset"].get<std::string>();
            const auto& ids=*options.asset_ids;
            include=(ids.contains(a)||ids.contains(b)) && options.present_assets.contains(a) && options.present_assets.contains(b) &&
              (!ids.contains(a)||ids.at(a)==a) && (!ids.contains(b)||ids.at(b)==b);
            if(!include && (ids.contains(a)||ids.contains(b))) {
              const bool copied=(ids.contains(a)&&ids.at(a)!=a)||(ids.contains(b)&&ids.at(b)!=b);
              omitted.push_back({{"table",name},{"key",{{"rel_id",row["rel_id"]}}},{"class","not_selected"},
                {"action","skip"},{"result","not_transferred"},{"reason",copied?"independent_copy_relation":"missing_endpoint"}});
            }
          }
        }
        if(include)chosen[name].push_back(row);
      }
      tables.emplace(name,std::move(t));
    }
    auto parent=[&](const std::string& name,const std::string& key,MergeJson value) {
      const auto& t=tables.at(name);
      while(!value.is_null()) {
        MergeJson lookup={{key,value}};
        if(find_row(target,t,lookup))return;
        auto& rows=chosen[name];
        if(std::any_of(rows.begin(),rows.end(),[&](const auto& row){return row[key]==value;}))return;
        const auto found=std::find_if(t.rows.begin(),t.rows.end(),[&](const auto& row){return row[key]==value;});
        if(found==t.rows.end())throw failure(Errc::corrupt_data,"am.backup.check_failed","Missing parent");
        rows.push_back(*found);
        value=name=="collections"?(*found)["parent_id"]:MergeJson(nullptr);
      }
    };
    for(const auto& row:chosen["collection_items"])parent("collections","coll_id",row["coll_id"]);
    for(const auto& row:chosen["tag_aliases"])parent("tag_dict","tag",row["tag"]);
    for(const auto& row:chosen["tag_relations"]){parent("tag_dict","tag",row["tag_a"]);parent("tag_dict","tag",row["tag_b"]);}
    for(std::size_t i=0;i<chosen["collections"].size();++i){const auto id=chosen["collections"][i]["parent_id"];parent("collections","coll_id",id);}
    // Parent rows precede children without recursion. Cycles retain SQLite's
    // existing deferred-FK semantics rather than adding a new format rule.
    auto collection_rows=std::move(chosen["collections"]);chosen["collections"].clear();
    std::map<std::string,std::size_t> indices;
    for(std::size_t i=0;i<collection_rows.size();++i)indices[collection_rows[i]["coll_id"].dump()]=i;
    std::vector<std::vector<std::size_t>> children(collection_rows.size());
    std::vector<unsigned> degree(collection_rows.size());std::set<std::size_t> ready;
    for(std::size_t i=0;i<collection_rows.size();++i) {
      const auto parent_id=collection_rows[i]["parent_id"];
      if(!parent_id.is_null())if(const auto found=indices.find(parent_id.dump());found!=indices.end()) {
        degree[i]=1;children[found->second].push_back(i);
      }
      if(!degree[i])ready.insert(i);
    }
    std::vector<bool> emitted(collection_rows.size());
    while(!ready.empty()) {
      const auto index=*ready.begin();ready.erase(ready.begin());emitted[index]=true;
      chosen["collections"].push_back(collection_rows[index]);
      for(const auto child:children[index])if(--degree[child]==0)ready.insert(child);
    }
    for(std::size_t i=0;i<collection_rows.size();++i)if(!emitted[i])chosen["collections"].push_back(collection_rows[i]);
    UserdataMergeResult result;result.plan=std::move(omitted);
    struct Pending { const MergeTable* table;MergeJson row;std::optional<MergeJson> before; };
    std::vector<Pending> pending;
    for(const auto& name:names) {
      const auto& t=tables.at(name);
      for(auto row:chosen[name]) {
        if(options.stop.stop_requested())return failure(Errc::cancelled,"am.backup.cancelled");
        if(options.asset_ids && row.contains("asset_id"))row["asset_id"]=options.asset_ids->at(row["asset_id"].get<std::string>());
        const auto old=find_row(target,t,row);
        const std::string cls=!old?"absent":*old==row?"identical":"conflict";
        MergeJson key=MergeJson::object();for(const auto& column:t.keys)key[column]=row[column];
        MergeJson item={{"table",name},{"key",key},{"class",cls},{"automatic_parent",!selected.empty()&&!selected.contains(name)}};
        std::string action=cls=="absent"?"insert":cls=="identical"?"none":options.on_conflict;
        if(cls=="conflict" && action.empty()){result.unresolved=true;item["actions"]={"keep","backup"};action="unresolved";}
        if(cls=="conflict" && action=="backup" && !options.yes)result.confirmation_required=true;
        item["action"]=action;
        if(action=="insert" || action=="backup") {
          const auto rc=write_row(target,t,row,action=="backup");
          const auto extended=sqlite3_extended_errcode(target);
          if(rc!=SQLITE_DONE && (extended==SQLITE_CONSTRAINT_UNIQUE || extended==SQLITE_CONSTRAINT_PRIMARYKEY)) {
            item["result"]="key_collision";result.partial=true;
          } else {
            if(rc!=SQLITE_DONE)throw sql_error(target,rc);
            if(action=="insert")++result.inserted;else ++result.updated;
            item["result"]="planned";
            pending.push_back({&t,row,old});
          }
        } else item["result"]=action=="unresolved"?"unresolved":"unchanged";
        result.plan.push_back(std::move(item));
      }
    }
    Statement check(target,"PRAGMA foreign_key_check");
    const auto rc=check.step();if(rc!=SQLITE_DONE) {
      if(rc!=SQLITE_ROW)throw sql_error(target,rc);
      return failure(Errc::corrupt_data,"am.backup.check_failed","foreign_key_check");
    }
    if(!options.dry_run && !result.unresolved && !result.confirmation_required) {
      execute(destination,"BEGIN IMMEDIATE");Rollback actual{destination};
      execute(destination,"PRAGMA defer_foreign_keys=ON");
      std::size_t changed=0;
      for(const auto& item:pending) {
        if(options.stop.stop_requested())return failure(Errc::cancelled,"am.backup.cancelled");
        const auto current=find_row(destination,*item.table,item.row);
        if(current.has_value()!=item.before.has_value() || (current && *current!=*item.before))
          return failure(Errc::conflict,"am.backup.conflict","User data changed after planning");
        const auto written=write_row(destination,*item.table,item.row,item.before.has_value());
        if(written!=SQLITE_DONE)throw sql_error(destination,written);
        ++changed;
        if(options.after_row){auto observed=options.after_row(item.table->name,changed);if(!observed)return observed.error();}
      }
      Statement integrity(destination,"PRAGMA foreign_key_check");const auto checked=integrity.step();
      if(checked!=SQLITE_DONE) {
        if(checked!=SQLITE_ROW)throw sql_error(destination,checked);
        return failure(Errc::corrupt_data,"am.backup.check_failed","foreign_key_check");
      }
      execute(destination,"COMMIT");actual.committed=true;result.committed=true;
      for(auto& row:result.plan)if(row["result"]=="planned")row["result"]="applied";
    }
    return result;
  } catch(const Error& e){return e;}
  catch(const std::bad_alloc&){return failure(Errc::resource_exhausted,"am.backup.out_of_memory");}
  catch(const std::exception& e){return failure(Errc::io_error,"am.backup.io_error",e.what());}
  catch(...){return failure(Errc::internal,"am.backup.internal");}
}
Result<std::vector<std::string>> backup_copies(sqlite3* index,std::string_view asset_id) {
  try {
    if(!index)return failure(Errc::invalid_argument,"am.backup.database_invalid");
    Statement query(index,R"SQL(
      SELECT DISTINCT a.asset_id FROM assets a,
        json_each(CASE WHEN json_valid(a.manifest_json) THEN a.manifest_json ELSE '{}' END,'$.history.entries') h
      WHERE a.health != 'missing'
        AND json_extract(CASE WHEN h.type='object' THEN h.value ELSE '{}' END,'$.operation')='asset_created'
        AND json_extract(CASE WHEN h.type='object' THEN h.value ELSE '{}' END,'$.details.creation_kind')='independent_copy'
        AND json_extract(CASE WHEN h.type='object' THEN h.value ELSE '{}' END,'$.details.source_asset.asset_id')=?1
      ORDER BY a.asset_id
    )SQL");
    query.bind(1,std::string(asset_id));std::vector<std::string> found;
    for(int rc=query.step();rc!=SQLITE_DONE;rc=query.step()) {
      if(rc!=SQLITE_ROW)throw sql_error(index,rc);
      found.push_back(cell(query.raw,0).get<std::string>());
    }
    return found;
  } catch(const Error& e){return e;}
  catch(const std::bad_alloc&){return failure(Errc::resource_exhausted,"am.backup.out_of_memory");}
  catch(const std::exception& e){return failure(Errc::io_error,"am.backup.io_error",e.what());}
  catch(...){return failure(Errc::internal,"am.backup.internal");}
}
Result<std::shared_ptr<void>> lease_backup_directory(const std::filesystem::path& path, bool for_cleanup) {
  try {
    struct Lease {
#ifdef _WIN32
      HANDLE handle = INVALID_HANDLE_VALUE;
      ~Lease() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
#else
      int handle = -1;
      ~Lease() { if (handle != -1) ::close(handle); }
#endif
    };
    auto lease = std::make_shared<Lease>();
#ifdef _WIN32
    lease->handle = CreateFileW(paths::native(path).c_str(), for_cleanup ? DELETE : FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | (for_cleanup ? FILE_SHARE_DELETE : 0), nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lease->handle == INVALID_HANDLE_VALUE) {
      const auto code = GetLastError();
      return failure(code == ERROR_SHARING_VIOLATION ? Errc::locked : Errc::io_error,
                     "am.backup.directory_busy", "OS error=" + std::to_string(code));
    }
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (!GetFileInformationByHandleEx(lease->handle, FileAttributeTagInfo, &info, sizeof(info)) ||
        !(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
      return failure(Errc::unsupported, "am.backup.path_invalid");
#else
    (void)for_cleanup;
    lease->handle = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (lease->handle == -1) return failure(Errc::io_error, "am.backup.path_invalid");
    if (::flock(lease->handle, LOCK_EX | LOCK_NB) != 0)
      return failure(errno == EAGAIN || errno == EWOULDBLOCK ? Errc::locked : Errc::io_error,
                     "am.backup.directory_busy", "OS error=" + std::to_string(errno));
#endif
    return std::static_pointer_cast<void>(lease);
  } catch (const std::bad_alloc&) { return failure(Errc::resource_exhausted, "am.backup.out_of_memory"); }
  catch (const std::exception& value) { return failure(Errc::io_error, "am.backup.io_error", value.what()); }
  catch (...) { return failure(Errc::internal, "am.backup.internal"); }
}
} // namespace am::library
