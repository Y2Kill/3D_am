#include "restore_database.hpp"
#include "am/storage/db/sqlite.hpp"
#include "../db/tag_dictionary.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include <ctime>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <thread>
#include <limits>
#include <sqlite3.h>
#include <memory>
#include <algorithm>
#include <set>
#include <functional>
#include <map>
#include <cctype>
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
Result<void> open(Database& db, const std::filesystem::path& path, int flags, bool immutable = false,
                  bool busy_handler = true) {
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
  if (!immutable && busy_handler) return am::db::install_busy_handler(db.raw);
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
Result<void> backup_database_epoch(sqlite3* owner,const std::filesystem::path& destination,const DatabaseCopyOptions& options) {
  return guard([&]() -> Result<void> {
    if(!owner)return failure(Errc::invalid_argument,"am.backup.database_invalid");
    auto* mutex=sqlite3_db_mutex(owner);
    if(!mutex)return failure(Errc::unsupported,"am.backup.epoch_unavailable");
    struct OwnerLock {
      sqlite3_mutex* mutex;
      bool held=false;
      ~OwnerLock(){if(held)sqlite3_mutex_leave(mutex);}
    } lock{mutex};
    constexpr std::chrono::milliseconds poll{1}; // hypothesis: cooperative lock polling
    while(true) {
      if(options.stop.stop_requested())return failure(Errc::cancelled,"am.backup.cancelled");
      if(sqlite3_mutex_try(mutex)==SQLITE_OK) {
        lock.held=true;
        if(sqlite3_get_autocommit(owner))break;
        sqlite3_mutex_leave(mutex);lock.held=false;
      }
      std::this_thread::sleep_for(poll);
    }
    const char* filename=sqlite3_db_filename(owner,"main");
    if(!filename||!*filename)return failure(Errc::invalid_argument,"am.backup.database_invalid");
    const auto path=std::filesystem::path(std::u8string(filename,filename+std::char_traits<char>::length(filename)));
    Database reservation,reader;
    // No busy handler: reservation polling below must remain stop-responsive.
    auto opened=open(reservation,path,SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX,false,false);if(!opened)return opened.error();
    while(true) {
      if(options.stop.stop_requested())return failure(Errc::cancelled,"am.backup.cancelled");
      const auto rc=sqlite3_exec(reservation.raw,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr);
      if(rc==SQLITE_OK)break;
      if((rc&0xff)!=SQLITE_BUSY&&(rc&0xff)!=SQLITE_LOCKED)return sql_error(reservation.raw,rc);
      std::this_thread::sleep_for(poll);
    }
    // Closing reservation rolls back even when opening/copying fails. Reader
    // sees only committed WAL pages; no source write transaction is passed to
    // sqlite3_backup_step (SQLite refuses that with SQLITE_LOCKED).
    // No busy handler on the epoch reader either: cancellation is checked by copy.
    opened=open(reader,path,SQLITE_OPEN_READONLY|SQLITE_OPEN_FULLMUTEX,false,false);if(!opened)return opened.error();
    return backup_database(reader.raw,destination,options);
  });
}
Result<void> restore_database(const std::filesystem::path& source, const std::filesystem::path& destination,
                               const DatabaseCopyOptions& options) {
  std::optional<Error> warning;
  return restore_database(source, destination, options, warning);
}

Result<void> restore_database(const std::filesystem::path& source, const std::filesystem::path& destination,
                              const DatabaseCopyOptions& options, std::optional<Error>& warning) {
  warning.reset();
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
    auto copied = copy(from.raw, to.raw, options);
    if (!copied) return copied;
    // The snapshot is already committed. Roll back only the optional key
    // conversion, then verify the original database before accepting it.
    auto converted = guard([&]() -> Result<void> {
      auto connection = db::Connection::borrow(to.raw);
      if (auto ok = connection.register_unicode_fold(); !ok) return ok;
      auto tx = db::Transaction::begin(connection);
      if (!tx) return tx.error();
      db::TagDictionary dictionary(connection);
      if (auto ok = dictionary.stage(); !ok) return ok;
      if (auto ok = dictionary.apply(); !ok) return ok;
      return tx->commit();
    });
    if (!converted) {
      if (!sqlite3_get_autocommit(to.raw)) return converted.error();
      if (auto checked = inspect_userdata(to.raw); !checked) return checked.error();
      warning = std::move(converted.error());
      warning->severity = Severity::warning;
    }
    return {};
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
  void reset() { sqlite3_reset(raw); sqlite3_clear_bindings(raw); }
};
void require_schedule(sqlite3* raw) {
  Statement version(raw,"PRAGMA user_version");
  const auto rc=version.step();if(rc!=SQLITE_ROW)throw sql_error(raw,rc);
  const auto found=sqlite3_column_int(version.raw,0);
  if(found>db::state_schema_version)throw failure(Errc::unsupported,"am.library.db_version","state: newer schema version");
  if (found < 2)
    throw failure(Errc::unsupported,"am.backup.schedule_unavailable");
}
struct StateLock {
  sqlite3_mutex* mutex;
  explicit StateLock(sqlite3* raw) : mutex(sqlite3_db_mutex(raw)) { sqlite3_mutex_enter(mutex); }
  ~StateLock() { sqlite3_mutex_leave(mutex); }
};
std::optional<std::int64_t> optional_integer(sqlite3_stmt* raw,int column) {
  return sqlite3_column_type(raw,column)==SQLITE_NULL ? std::nullopt : std::optional(sqlite3_column_int64(raw,column));
}
std::optional<std::string> optional_text(sqlite3_stmt* raw,int column) {
  const auto* text=sqlite3_column_text(raw,column);
  return text ? std::optional(std::string(reinterpret_cast<const char*>(text))) : std::nullopt;
}
std::string schedule_timestamp(std::int64_t seconds) {
  const auto time=static_cast<std::time_t>(seconds);std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm,&time);
#else
  gmtime_r(&time,&tm);
#endif
  std::ostringstream out;out<<std::put_time(&tm,"%Y-%m-%dT%H:%M:%SZ");return out.str();
}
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
};
// Column and primary-key metadata only: rows are streamed, never loaded whole.
MergeTable table_info(sqlite3* db,const std::string& name) {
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
  return result;
}
std::string predicate(const MergeTable& t) {
  std::string where;
  for(const auto& key:t.keys){if(!where.empty())where+=" AND ";where+=quote(key)+" IS ?";}
  return where;
}
std::string key_order(const MergeTable& t) {
  std::string order;
  for(const auto& key:t.keys){if(!order.empty())order+=',';order+=quote(key);}
  return order;
}
MergeJson read_row(sqlite3_stmt* raw,const MergeTable& t) {
  MergeJson row=MergeJson::object();
  for(std::size_t i=0;i<t.columns.size();++i)row[t.columns[i]]=cell(raw,static_cast<int>(i));
  return row;
}
std::string key_text(const MergeTable& t,const MergeJson& row) {
  MergeJson key=MergeJson::array();for(const auto& column:t.keys)key.push_back(row[column]);
  return key.dump();
}
// One prepared primary-key lookup per table and database, reused for every row.
struct Lookup {
  const MergeTable* table;
  Statement query;
  Lookup(sqlite3* db,const MergeTable& t,bool normalized=false)
      : table(&t),query(db,"SELECT * FROM "+quote(normalized ? "normalized_"+t.name : t.name)+" WHERE "+predicate(t)) {}
  std::optional<MergeJson> find(const MergeJson& row) {
    query.reset();int index=1;for(const auto& key:table->keys)query.bind(index++,row[key]);
    const auto rc=query.step();if(rc==SQLITE_DONE)return {};
    if(rc!=SQLITE_ROW)throw sql_error(query.db,rc);
    auto result=read_row(query.raw,*table);
    if(query.step()!=SQLITE_DONE)throw failure(Errc::corrupt_data,"am.backup.check_failed","Nonunique primary key");
    return std::optional<MergeJson>(std::move(result));
  }
};
// One prepared INSERT and UPDATE per table, reused for every applied row.
struct Writer {
  const MergeTable* table;
  Statement insert,update;
  bool has_values=false;
  static std::string insert_sql(const MergeTable& t) {
    std::string sql="INSERT INTO "+quote(t.name)+" (";
    for(const auto& col:t.columns){if(sql.back()!='(')sql+=',';sql+=quote(col);}
    sql+=") VALUES (";
    for(std::size_t i=0;i<t.columns.size();++i){if(i)sql+=',';sql+='?';}
    return sql+')';
  }
  static std::string update_sql(const MergeTable& t) {
    std::string sql="UPDATE "+quote(t.name)+" SET ";
    for(const auto& col:t.columns)if(std::find(t.keys.begin(),t.keys.end(),col)==t.keys.end()) {
      if(sql.back()!=' ')sql+=',';
      sql+=quote(col)+"=?";
    }
    // A table without value columns has nothing to update; keep a valid no-op.
    if(sql.back()==' ')return "SELECT 1";
    return sql+" WHERE "+predicate(t);
  }
  Writer(sqlite3* db,const MergeTable& t) : table(&t),insert(db,insert_sql(t)),update(db,update_sql(t)) {
    has_values=std::any_of(t.columns.begin(),t.columns.end(),[&](const auto& c){return std::find(t.keys.begin(),t.keys.end(),c)==t.keys.end();});
  }
  int write(const MergeJson& row,bool updating) {
    if(updating && !has_values)return SQLITE_DONE;
    auto& statement=updating?update:insert;statement.reset();int index=1;
    for(const auto& col:table->columns)
      if(!updating || std::find(table->keys.begin(),table->keys.end(),col)==table->keys.end())statement.bind(index++,row[col]);
    if(updating)for(const auto& key:table->keys)statement.bind(index++,row[key]);
    return statement.step();
  }
};
// Non-primary UNIQUE indexes (for example relations_pair) are evaluated by
// SQLite itself on the candidate row, so expression indexes keep their exact
// meaning. Plan-time collision detection no longer needs a writable copy.
std::vector<std::string> split_top_level(std::string_view text) {
  std::vector<std::string> items;std::string current;int depth=0;char quote_char=0;
  for(const char c:text) {
    if(quote_char){current+=c;if(c==quote_char)quote_char=0;continue;}
    if(c=='\'' || c=='"' || c=='`'){quote_char=c;current+=c;continue;}
    if(c=='[')quote_char=']';
    if(c=='(')++depth;
    if(c==')')--depth;
    if(c==',' && depth==0){items.push_back(current);current.clear();continue;}
    current+=c;
  }
  if(!current.empty())items.push_back(current);
  return items;
}
std::string strip_order(std::string item) {
  auto trim=[](std::string& s){while(!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))s.pop_back();
    std::size_t i=0;while(i<s.size() && std::isspace(static_cast<unsigned char>(s[i])))++i;s.erase(0,i);};
  trim(item);
  for(const std::string_view suffix:{" ASC"," DESC"," asc"," desc"})
    if(item.size()>suffix.size() && item.compare(item.size()-suffix.size(),suffix.size(),suffix)==0){item.resize(item.size()-suffix.size());trim(item);break;}
  return item;
}
struct UniqueIndex {
  std::string name,expressions,where;
};
std::vector<UniqueIndex> unique_indexes(sqlite3* db,const MergeTable& t) {
  std::vector<UniqueIndex> result;
  Statement list(db,"PRAGMA index_list("+quote(t.name)+")");
  std::vector<std::pair<std::string,std::string>> found;
  for(int rc=list.step();rc!=SQLITE_DONE;rc=list.step()) {
    if(rc!=SQLITE_ROW)throw sql_error(db,rc);
    if(!sqlite3_column_int(list.raw,2))continue;
    const auto origin=cell(list.raw,3).get<std::string>();
    if(origin=="pk")continue;
    found.emplace_back(cell(list.raw,1).get<std::string>(),origin);
  }
  for(const auto& [name,origin]:found) {
    UniqueIndex index;index.name=name;
    if(origin=="u") {
      Statement info(db,"PRAGMA index_info("+quote(name)+")");
      for(int rc=info.step();rc!=SQLITE_DONE;rc=info.step()) {
        if(rc!=SQLITE_ROW)throw sql_error(db,rc);
        if(!index.expressions.empty())index.expressions+=',';
        index.expressions+=quote(cell(info.raw,2).get<std::string>());
      }
    } else {
      Statement sql(db,"SELECT sql FROM sqlite_master WHERE type='index' AND name=?");sql.bind(1,name);
      if(sql.step()!=SQLITE_ROW || sqlite3_column_type(sql.raw,0)!=SQLITE_TEXT)throw failure(Errc::corrupt_data,"am.backup.schema_mismatch",name);
      const auto text=cell(sql.raw,0).get<std::string>();
      auto on=text.find(" ON ");if(on==std::string::npos)on=text.find(" on ");
      const auto open=on==std::string::npos?std::string::npos:text.find('(',on);
      if(open==std::string::npos)throw failure(Errc::corrupt_data,"am.backup.schema_mismatch",name);
      int depth=0;char quote_char=0;std::size_t close=std::string::npos;
      for(std::size_t i=open;i<text.size();++i) {
        const char c=text[i];
        if(quote_char){if(c==quote_char)quote_char=0;continue;}
        if(c=='\'' || c=='"' || c=='`'){quote_char=c;continue;}
        if(c=='('){++depth;continue;}
        if(c==')' && --depth==0){close=i;break;}
      }
      if(close==std::string::npos)throw failure(Errc::corrupt_data,"am.backup.schema_mismatch",name);
      for(const auto& item:split_top_level(std::string_view(text).substr(open+1,close-open-1))) {
        if(!index.expressions.empty())index.expressions+=',';
        index.expressions+=strip_order(item);
      }
      const auto tail=text.substr(close+1);
      auto where=tail.find("WHERE");if(where==std::string::npos)where=tail.find("where");
      if(where!=std::string::npos)index.where=tail.substr(where+5);
    }
    result.push_back(std::move(index));
  }
  return result;
}
struct UniqueCheck {
  const MergeTable* table;
  std::string name;
  std::size_t width=0;
  std::unique_ptr<Statement> evaluate,holder;
  UniqueCheck(sqlite3* target,sqlite3* scratch,const MergeTable& t,const UniqueIndex& u) : table(&t),name(u.name) {
    std::string values;
    for(std::size_t i=0;i<t.columns.size();++i){if(i)values+=',';values+="?"+std::to_string(i+1)+" AS "+quote(t.columns[i]);}
    width=split_top_level(u.expressions).size();
    evaluate=std::make_unique<Statement>(scratch,"SELECT "+u.expressions+","+(u.where.empty()?std::string("1"):"("+u.where+")")+
      " FROM (SELECT "+values+")");
    std::string placeholders;for(std::size_t i=0;i<width;++i){if(i)placeholders+=',';placeholders+='?';}
    holder=std::make_unique<Statement>(target,"SELECT "+key_order(t)+" FROM "+quote(t.name)+" WHERE ("+u.expressions+")=("+placeholders+")"+
      (u.where.empty()?std::string():" AND ("+u.where+")"));
  }
  // Empty when a NULL or a false partial-index predicate exempts the row.
  std::optional<MergeJson> values(const MergeJson& row) {
    evaluate->reset();int index=1;for(const auto& col:table->columns)evaluate->bind(index++,row[col]);
    const auto rc=evaluate->step();if(rc!=SQLITE_ROW)throw sql_error(evaluate->db,rc);
    MergeJson result=MergeJson::array();
    for(std::size_t i=0;i<width;++i) {
      auto value=cell(evaluate->raw,static_cast<int>(i));
      if(value.is_null())return {};
      result.push_back(std::move(value));
    }
    if(!sqlite3_column_int(evaluate->raw,static_cast<int>(width)))return {};
    return std::optional<MergeJson>(std::move(result));
  }
  std::vector<std::string> holders(const MergeJson& values) {
    holder->reset();int index=1;for(const auto& value:values)holder->bind(index++,value);
    std::vector<std::string> result;
    for(int rc=holder->step();rc!=SQLITE_DONE;rc=holder->step()) {
      if(rc!=SQLITE_ROW)throw sql_error(holder->db,rc);
      MergeJson key=MergeJson::array();
      for(std::size_t i=0;i<table->keys.size();++i)key.push_back(cell(holder->raw,static_cast<int>(i)));
      result.push_back(key.dump());
    }
    return result;
  }
};
// Reproduces the sequential outcome of writing the planned rows one by one:
// a row collides with an unchanged target holder of the same unique value or
// with a value occupied by an earlier planned write.
struct CollisionModel {
  std::vector<UniqueCheck> checks;
  std::set<std::string> updated;
  std::map<std::string,std::string> occupied;
  bool collides(const MergeJson& row,const std::string& key,std::vector<std::string>& claims) {
    claims.clear();
    for(auto& check:checks) {
      const auto values=check.values(row);if(!values)continue;
      const auto claim=check.name+'\n'+values->dump();
      if(const auto found=occupied.find(claim);found!=occupied.end() && found->second!=key)return true;
      for(const auto& holder:check.holders(*values))if(holder!=key && !updated.contains(holder))return true;
      claims.push_back(claim);
    }
    return false;
  }
  void written(const std::string& key,bool updating,const std::vector<std::string>& claims) {
    for(const auto& claim:claims)occupied[claim]=key;
    if(updating)updated.insert(key);
  }
};
} // namespace
Result<UserdataMergeResult> merge_userdata(sqlite3* target,const std::filesystem::path& source,const UserdataMergeOptions& options) {
  try {
    if(!target || (!options.on_conflict.empty() && options.on_conflict!="keep" && options.on_conflict!="backup"))
      return failure(Errc::invalid_argument,"am.backup.target_invalid");
    const std::vector<std::string> names={"collections","tag_dict","relations","collection_items","saved_searches","tag_aliases",
      "tag_relations","category_tree","field_defs","suggestion_decisions","dedup_reviews","attention_marks"};
    std::set<std::string> selected(options.tables.begin(),options.tables.end());
    for(const auto& name:selected)if(std::find(names.begin(),names.end(),name)==names.end())
      return failure(Errc::invalid_argument,"am.backup.table_invalid",name);
    auto target_info=inspect_userdata(target);if(!target_info)return target_info.error();
    auto source_info=inspect_userdata(source);if(!source_info)return source_info.error();
    if(target_info->schema_version!=source_info->schema_version)return failure(Errc::unsupported,"am.backup.schema_mismatch");
    Database from;auto opened=open(from,source,SQLITE_OPEN_READONLY,true);if(!opened)return opened.error();
    // The plan only reads the real target; it never writes provisional rows or
    // WAL frames there, and it no longer clones the target database in memory.
    Database scratch;
    const auto scratch_open=sqlite3_open_v2(":memory:",&scratch.raw,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr);
    if(scratch_open!=SQLITE_OK)return sql_error(scratch.raw,scratch_open);
    std::map<std::string,MergeTable> tables;
    for(const auto& name:names) {
      auto t=table_info(from.raw,name);const auto current=table_info(target,name);
      if(t.columns!=current.columns || t.keys!=current.keys)return failure(Errc::unsupported,"am.backup.schema_mismatch",name);
      tables.emplace(name,std::move(t));
    }
    const bool tags = !options.asset_ids && (selected.empty() || selected.contains("tag_dict") ||
                      selected.contains("tag_aliases") || selected.contains("tag_relations"));
    auto src = db::Connection::borrow(from.raw), dst = db::Connection::borrow(target);
    db::TagDictionary old_source(src), old_target(dst);
    if (tags) {
      if (auto ok = src.register_unicode_fold(); !ok) return ok.error();
      if (auto ok = dst.register_unicode_fold(); !ok) return ok.error();
      if (auto ok = old_source.stage(); !ok) return ok.error();
      if (auto ok = old_target.stage(); !ok) return ok.error();
    }
    std::map<std::string,Lookup> in_source,in_target;
    for (const auto& [name,t] : tables) {
      in_source.try_emplace(name,from.raw,t,old_source.staged() && name.starts_with("tag_"));
      in_target.try_emplace(name,target,t,old_target.staged() && name.starts_with("tag_"));
    }
    MergeJson omitted=MergeJson::array();
    // Row selection is deterministic, so the pre-pass and the plan pass agree.
    auto present=[&](const std::string& id) {
      return options.present_assets.contains(id) || (options.endpoint_exists && options.endpoint_exists(id));
    };
    auto include=[&](const std::string& name,const MergeJson& row,bool record) {
      bool chosen=selected.empty() || selected.contains(name);
      if (name == "attention_marks") {
        const auto& id = row.at("asset_id").get_ref<const std::string&>();
        if (!chosen || (options.asset_ids && !options.asset_ids->contains(id))) return false;
        if (!options.other_library && (!options.asset_ids || options.asset_ids->at(id) == id)) return true;
        if (record) omitted.push_back({{"table",name},{"key",{{"asset_id",id}}},{"class","not_selected"},
          {"action","skip"},{"result","not_transferred"},{"reason",options.other_library ? "other_library" : "copy_identity"}});
        return false;
      }
      if(!options.asset_ids)return chosen;
      chosen=false;
      if(name=="collection_items" || name=="suggestion_decisions") {
        const auto id=row["asset_id"].get<std::string>();chosen=options.asset_ids->contains(id);
        if(chosen && name=="suggestion_decisions" && options.asset_ids->at(id)!=id) {
          if(record)omitted.push_back({{"table",name},{"key",{{"decision_id",row["decision_id"]}}},{"class","not_selected"},
            {"action","skip"},{"result","not_transferred"},{"reason","copy_identity"}});
          chosen=false;
        }
      }
      else if(name=="relations") {
        const auto a=row["a_asset"].get<std::string>(),b=row["b_asset"].get<std::string>();
        const auto& ids=*options.asset_ids;
        chosen=(ids.contains(a)||ids.contains(b)) && present(a) && present(b) &&
          (!ids.contains(a)||ids.at(a)==a) && (!ids.contains(b)||ids.at(b)==b);
        if(record && !chosen && (ids.contains(a)||ids.contains(b))) {
          const bool copied=(ids.contains(a)&&ids.at(a)!=a)||(ids.contains(b)&&ids.at(b)!=b);
          omitted.push_back({{"table",name},{"key",{{"rel_id",row["rel_id"]}}},{"class","not_selected"},
            {"action","skip"},{"result","not_transferred"},{"reason",copied?"independent_copy_relation":"missing_endpoint"}});
        }
      }
      return chosen;
    };
    auto stream=[&](const std::string& name,const std::function<void(MergeJson&)>& visit) {
      const auto& t=tables.at(name);
      const auto table = old_source.staged() && name.starts_with("tag_") ? "normalized_"+name : name;
      Statement rows(from.raw,"SELECT * FROM "+quote(table)+" ORDER BY "+key_order(t));
      for(int rc=rows.step();rc!=SQLITE_DONE;rc=rows.step()) {
        if(rc!=SQLITE_ROW)throw sql_error(from.raw,rc);
        if(options.stop.stop_requested())throw failure(Errc::cancelled,"am.backup.cancelled");
        auto row=read_row(rows.raw,t);visit(row);
      }
    };
    // Parent tables keep only keys (and collection parents), never whole rows.
    std::map<std::string,std::set<std::string>> chosen_keys;
    std::map<std::string,std::vector<MergeJson>> appended;
    std::vector<std::pair<MergeJson,MergeJson>> collection_rows; // coll_id, parent_id in emission order
    auto parent=[&](const std::string& name,const std::string& key,MergeJson value) {
      while(!value.is_null()) {
        MergeJson lookup={{key,value}};
        if(in_target.at(name).find(lookup))return;
        if(chosen_keys[name].contains(value.dump()))return;
        const auto found=in_source.at(name).find(lookup);
        if(!found)throw failure(Errc::corrupt_data,"am.backup.check_failed","Missing parent");
        chosen_keys[name].insert(value.dump());appended[name].push_back(value);
        if(name=="collections")collection_rows.emplace_back(value,(*found)["parent_id"]);
        value=name=="collections"?(*found)["parent_id"]:MergeJson(nullptr);
      }
    };
    for(const auto& name:names) {
      const bool parent_table=name=="collections" || name=="tag_dict";
      const bool child_table=name=="collection_items" || name=="tag_aliases" || name=="tag_relations";
      const bool omits = (options.asset_ids && (name=="relations" || name=="suggestion_decisions")) ||
                         (name=="attention_marks" && (options.asset_ids || options.other_library));
      if(!parent_table && !child_table && !omits)continue;
      stream(name,[&](MergeJson& row) {
        if(!include(name,row,true))return;
        if(name=="collections"){chosen_keys[name].insert(row["coll_id"].dump());collection_rows.emplace_back(row["coll_id"],row["parent_id"]);}
        else if(name=="tag_dict")chosen_keys[name].insert(row["tag"].dump());
        else if(name=="collection_items")parent("collections","coll_id",row["coll_id"]);
        else if(name=="tag_aliases")parent("tag_dict","tag",row["tag"]);
        else if(name=="tag_relations"){parent("tag_dict","tag",row["tag_a"]);parent("tag_dict","tag",row["tag_b"]);}
      });
    }
    // Selected collections were recorded first; the parent chain loop also
    // visits collections appended by this loop, exactly as before.
    for(std::size_t i=0;i<collection_rows.size();++i){const auto id=collection_rows[i].second;parent("collections","coll_id",id);}
    // Parent rows precede children without recursion. Cycles retain SQLite's
    // existing deferred-FK semantics rather than adding a new format rule.
    std::vector<std::size_t> collection_order;
    {
      std::map<std::string,std::size_t> indices;
      for(std::size_t i=0;i<collection_rows.size();++i)indices[collection_rows[i].first.dump()]=i;
      std::vector<std::vector<std::size_t>> children(collection_rows.size());
      std::vector<unsigned> degree(collection_rows.size());std::set<std::size_t> ready;
      for(std::size_t i=0;i<collection_rows.size();++i) {
        const auto& parent_id=collection_rows[i].second;
        if(!parent_id.is_null())if(const auto found=indices.find(parent_id.dump());found!=indices.end()) {
          degree[i]=1;children[found->second].push_back(i);
        }
        if(!degree[i])ready.insert(i);
      }
      std::vector<bool> emitted(collection_rows.size());
      while(!ready.empty()) {
        const auto index=*ready.begin();ready.erase(ready.begin());emitted[index]=true;
        collection_order.push_back(index);
        for(const auto child:children[index])if(--degree[child]==0)ready.insert(child);
      }
      for(std::size_t i=0;i<collection_rows.size();++i)if(!emitted[i])collection_order.push_back(i);
    }
    {Statement check(target,"PRAGMA foreign_key_check");const auto rc=check.step();
      if(rc!=SQLITE_DONE) {
        if(rc!=SQLITE_ROW)throw sql_error(target,rc);
        return failure(Errc::corrupt_data,"am.backup.check_failed","foreign_key_check");
      }}
    UserdataMergeResult result;result.plan=std::move(omitted);
    struct Pending { const MergeTable* table;MergeJson row;std::optional<MergeJson> before; };
    std::vector<Pending> pending;
    for(const auto& name:names) {
      const auto& t=tables.at(name);
      CollisionModel collisions;
      for(const auto& u:unique_indexes(target,t))collisions.checks.emplace_back(target,scratch.raw,t,u);
      std::vector<std::string> claims;
      auto plan=[&](MergeJson row) {
        if(options.stop.stop_requested())throw failure(Errc::cancelled,"am.backup.cancelled");
        if(options.asset_ids && row.contains("asset_id"))row["asset_id"]=options.asset_ids->at(row["asset_id"].get<std::string>());
        auto old=in_target.at(name).find(row);
        const std::string cls=!old?"absent":*old==row?"identical":"conflict";
        MergeJson key=MergeJson::object();for(const auto& column:t.keys)key[column]=row[column];
        MergeJson item={{"table",name},{"key",key},{"class",cls},{"automatic_parent",!selected.empty()&&!selected.contains(name)}};
        std::string action=cls=="absent"?"insert":cls=="identical"?"none":options.on_conflict;
        if(cls=="conflict" && action.empty()){result.unresolved=true;item["actions"]={"keep","backup"};action="unresolved";}
        if(cls=="conflict" && action=="backup" && !options.yes)result.confirmation_required=true;
        item["action"]=action;
        if(action=="insert" || action=="backup") {
          const auto identity=key_text(t,row);
          if(collisions.collides(row,identity,claims)) {
            item["result"]="key_collision";result.partial=true;
          } else {
            collisions.written(identity,action=="backup",claims);
            if(action=="insert")++result.inserted;else ++result.updated;
            item["result"]="planned";
            pending.push_back({&t,std::move(row),std::move(old)});
          }
        } else item["result"]=action=="unresolved"?"unresolved":"unchanged";
        result.plan.push_back(std::move(item));
      };
      if(name=="collections") {
        for(const auto index:collection_order) {
          auto row=in_source.at(name).find(MergeJson{{"coll_id",collection_rows[index].first}});
          if(!row)throw failure(Errc::conflict,"am.backup.conflict","Backup user data changed during planning");
          plan(std::move(*row));
        }
      } else {
        stream(name,[&](MergeJson& row){if(include(name,row,false))plan(std::move(row));});
        if(const auto found=appended.find(name);found!=appended.end() && name=="tag_dict")
          for(const auto& value:found->second) {
            auto row=in_source.at(name).find(MergeJson{{"tag",value}});
            if(!row)throw failure(Errc::conflict,"am.backup.conflict","Backup user data changed during planning");
            plan(std::move(*row));
          }
      }
    }
    if(!options.dry_run && !result.unresolved && !result.confirmation_required) {
      if(options.before_apply){auto ready=options.before_apply();if(!ready)return ready.error();}
      execute(target,"BEGIN IMMEDIATE");
      struct Rollback { sqlite3* db;bool committed=false;~Rollback(){if(!committed)sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);} } actual{target};
      execute(target,"PRAGMA defer_foreign_keys=ON");
      if (tags) {
        // Do not overwrite rows from the planning snapshot. Recompute under
        // the write lock and check each pending change against the live keys.
        if (old_target.staged()) {
          for (const auto& [name,t] : tables) if (name.starts_with("tag_")) {
            in_target.erase(name);
            in_target.try_emplace(name,target,t);
          }
          if (auto ok = old_target.clear(); !ok) return ok.error();
        }
        if (auto ok = old_target.stage(); !ok) return ok.error();
        if (auto ok = old_target.apply(); !ok) return ok.error();
      }
      std::map<std::string,Writer> writers;
      std::size_t changed=0;
      for(const auto& item:pending) {
        if(options.stop.stop_requested())return failure(Errc::cancelled,"am.backup.cancelled");
        const auto current=in_target.at(item.table->name).find(item.row);
        if(current.has_value()!=item.before.has_value() || (current && *current!=*item.before))
          return failure(Errc::conflict,"am.backup.conflict","User data changed after planning");
        auto writer=writers.find(item.table->name);
        if(writer==writers.end())writer=writers.try_emplace(item.table->name,target,*item.table).first;
        const auto written=writer->second.write(item.row,item.before.has_value());
        if(written!=SQLITE_DONE)throw sql_error(target,written);
        ++changed;
        if(options.after_row){auto observed=options.after_row(item.table->name,changed);if(!observed)return observed.error();}
      }
      if (tags) {
        if (auto ok = old_target.check_aliases(); !ok) return ok.error();
      }
      Statement integrity(target,"PRAGMA foreign_key_check");const auto checked=integrity.step();
      if(checked!=SQLITE_DONE) {
        if(checked!=SQLITE_ROW)throw sql_error(target,checked);
        return failure(Errc::corrupt_data,"am.backup.check_failed","foreign_key_check");
      }
      execute(target,"COMMIT");actual.committed=true;result.committed=true;
      for(auto& row:result.plan)if(row["result"]=="planned")row["result"]="applied";
    }
    return result;
  } catch(const Error& e){return e;}
  catch(const std::bad_alloc&){return failure(Errc::resource_exhausted,"am.backup.out_of_memory");}
  catch(const std::exception& e){return failure(Errc::io_error,"am.backup.io_error",e.what());}
  catch(...){return failure(Errc::internal,"am.backup.internal");}
}
Result<std::optional<std::set<std::string>>> indexed_present_assets(sqlite3* index,const std::filesystem::path& library_root) {
  try {
    if(!index)return failure(Errc::invalid_argument,"am.backup.database_invalid");
    Statement meta(index,"SELECT value FROM meta WHERE key='rebuild_required'");
    const auto rc=meta.step();
    if(rc==SQLITE_ROW && cell(meta.raw,0)==MergeJson("1"))return std::optional<std::set<std::string>>{};
    if(rc!=SQLITE_ROW && rc!=SQLITE_DONE)throw sql_error(index,rc);
    // A row counts only while its file exists (stat, no read): a ZIP removed
    // outside the program before the next sync is not present (T-057).
    Statement query(index,"SELECT asset_id,rel_path FROM assets WHERE health!='missing'");
    std::set<std::string> found;
    for(int step=query.step();step!=SQLITE_DONE;step=query.step()) {
      if(step!=SQLITE_ROW)throw sql_error(index,step);
      const auto rel=cell(query.raw,1).get<std::string>();
      std::error_code ec;
      const auto status=std::filesystem::symlink_status(paths::native(library_root/std::filesystem::path(std::u8string(rel.begin(),rel.end()))),ec);
      if(ec && ec!=std::errc::no_such_file_or_directory && ec!=std::errc::not_a_directory)throw std::filesystem::filesystem_error("Asset stat failed",ec);
      if(std::filesystem::is_regular_file(status))found.insert(cell(query.raw,0).get<std::string>());
    }
    return std::optional<std::set<std::string>>(std::move(found));
  } catch(const Error& e){return e;}
  catch(const std::bad_alloc&){return failure(Errc::resource_exhausted,"am.backup.out_of_memory");}
  catch(const std::exception& e){return failure(Errc::io_error,"am.backup.io_error",e.what());}
  catch(...){return failure(Errc::internal,"am.backup.internal");}
}
Result<std::optional<IndexedAsset>> indexed_asset(sqlite3* index,std::string_view asset_id) {
  try {
    if(!index)return failure(Errc::invalid_argument,"am.backup.database_invalid");
    Statement query(index,"SELECT rel_path,zip_size,manifest_sha256,health,revision,zip_mtime_ns,in_trash FROM assets WHERE asset_id=?");
    query.bind(1,MergeJson(std::string(asset_id)));
    const auto rc=query.step();
    if(rc==SQLITE_DONE)return std::optional<IndexedAsset>{};
    if(rc!=SQLITE_ROW)throw sql_error(index,rc);
    IndexedAsset a;
    a.rel_path=cell(query.raw,0).get<std::string>();a.zip_size=cell(query.raw,1).get<std::string>();
    a.manifest_sha256=cell(query.raw,2).get<std::string>();a.health=cell(query.raw,3).get<std::string>();
    a.revision=static_cast<std::uint64_t>(sqlite3_column_int64(query.raw,4));a.zip_mtime_ns=sqlite3_column_int64(query.raw,5);
    a.in_trash=sqlite3_column_int(query.raw,6)!=0;
    return std::optional<IndexedAsset>(std::move(a));
  } catch(const Error& e){return e;}
  catch(const std::bad_alloc&){return failure(Errc::resource_exhausted,"am.backup.out_of_memory");}
  catch(const std::exception& e){return failure(Errc::io_error,"am.backup.io_error",e.what());}
  catch(...){return failure(Errc::internal,"am.backup.internal");}
}
Result<std::int64_t> file_mtime_ns(const std::filesystem::path& path) {
  try {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if(!GetFileAttributesExW(paths::native(path).c_str(),GetFileExInfoStandard,&data))
      return failure(Errc::io_error,"am.backup.io_error","File stat failed");
    const auto ticks=(std::uint64_t(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime;
    return (static_cast<std::int64_t>(ticks)-116444736000000000LL)*100;
#else
    const auto time=std::filesystem::file_time_type::clock::to_sys(std::filesystem::last_write_time(paths::native(path)));
    return std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
#endif
  } catch(const std::exception& e){return failure(Errc::io_error,"am.backup.io_error",e.what());}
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
namespace {
template<class T,class F> Result<T> schedule_guard(F&& fn) {
  try { return fn(); }
  catch(const Error& e) { return e; }
  catch(const std::bad_alloc&) { return failure(Errc::resource_exhausted,"am.backup.out_of_memory"); }
  catch(const std::exception& e) { return failure(Errc::io_error,"am.backup.database_error",e.what()); }
  catch(...) { return failure(Errc::internal,"am.backup.internal"); }
}
void execute(Statement& q) { const auto rc=q.step();if(rc!=SQLITE_DONE)throw sql_error(q.db,rc); }
}
Result<std::optional<BackupSchedule>> backup_schedule(sqlite3* state) {
  return schedule_guard<std::optional<BackupSchedule>>([&]() -> std::optional<BackupSchedule> {
    StateLock lock(state);require_schedule(state);
    Statement q(state,"SELECT target_path,interval_seconds,include_trash,verify_source,last_run,last_success,last_failure,last_error,last_job_id,last_finished_attempt FROM backup_schedule WHERE singleton=1");
    const auto rc=q.step();if(rc==SQLITE_DONE)return {};if(rc!=SQLITE_ROW)throw sql_error(state,rc);
    BackupSchedule s;s.to=*optional_text(q.raw,0);s.interval_seconds=sqlite3_column_int64(q.raw,1);
    s.include_trash=sqlite3_column_int(q.raw,2)!=0;s.verify_source=sqlite3_column_int(q.raw,3)!=0;
    s.last_run=optional_integer(q.raw,4);s.last_success=optional_integer(q.raw,5);s.last_failure=optional_integer(q.raw,6);
    s.last_error=optional_text(q.raw,7);s.last_job_id=optional_text(q.raw,8);s.last_finished_attempt=optional_integer(q.raw,9);
    // The schedule points to the last attempt. Keep state v2/v3 readable
    // without adding a column or requiring a modern result from old jobs.
    if(s.last_job_id) {
      Statement job(state,"SELECT state,result_json FROM jobs WHERE job_id=?");
      job.bind(1,*s.last_job_id);
      const auto step=job.step();
      if(step==SQLITE_ROW) {
        s.last_outcome=optional_text(job.raw,0);
        if(s.last_outcome=="succeeded") {
          const auto text=optional_text(job.raw,1);
          const auto result=text?MergeJson::parse(*text,nullptr,false):MergeJson::object();
          if(result.is_object()) {
            if(result.contains("completeness") && result["completeness"].is_string())
              s.last_completeness=result["completeness"].get<std::string>();
            if(s.last_completeness=="partial")s.last_outcome="partial";
            else if(result.contains("known_source_damage") && !result["known_source_damage"].empty())
              s.last_outcome="source_damaged";
            else if(result.value("exit_code",0)!=0)
              s.last_outcome=s.last_completeness=="complete"?"source_damaged":"partial";
          }
        }
      } else if(step!=SQLITE_DONE)throw sql_error(state,step);
    }
    return s;
  });
}
Result<void> set_backup_schedule(sqlite3* state,const BackupSchedule& s) {
  return schedule_guard<void>([&]() -> Result<void> {
    StateLock lock(state);require_schedule(state);
    if(s.to.empty()||s.interval_seconds<3600)return failure(Errc::invalid_argument,"am.backup.schedule_invalid");
    Statement q(state,"INSERT INTO backup_schedule(singleton,target_path,interval_seconds,include_trash,verify_source) VALUES(1,?,?,?,?) ON CONFLICT(singleton) DO UPDATE SET target_path=excluded.target_path,interval_seconds=excluded.interval_seconds,include_trash=excluded.include_trash,verify_source=excluded.verify_source,last_run=NULL,last_success=NULL,last_failure=NULL,last_error=NULL,last_job_id=NULL,last_finished_attempt=NULL");
    q.bind(1,s.to);q.bind(2,s.interval_seconds);q.bind(3,s.include_trash?1:0);q.bind(4,s.verify_source?1:0);execute(q);return {};
  });
}
Result<void> clear_backup_schedule(sqlite3* state) {
  return schedule_guard<void>([&]() -> Result<void> {StateLock lock(state);require_schedule(state);Statement q(state,"DELETE FROM backup_schedule");execute(q);return {};});
}
Result<void> backup_schedule_started(sqlite3* state,std::string_view id,std::int64_t now) {
  return schedule_guard<void>([&]() -> Result<void> {
    StateLock lock(state);require_schedule(state);
    Statement q(state,"UPDATE backup_schedule SET last_run=? WHERE singleton=1 AND last_job_id=?");q.bind(1,now);q.bind(2,std::string(id));execute(q);return {};
  });
}
namespace {
void reconcile(sqlite3* state, BackupSchedule& s, std::int64_t now) {
    if(s.last_job_id) {
      Statement job(state,"SELECT state,error_json,attempt FROM jobs WHERE job_id=?");job.bind(1,*s.last_job_id);
      const auto rc=job.step();if(rc!=SQLITE_ROW&&rc!=SQLITE_DONE)throw sql_error(state,rc);
      const auto status=rc==SQLITE_ROW?*optional_text(job.raw,0):std::string{};
      const auto attempt=rc==SQLITE_ROW?sqlite3_column_int64(job.raw,2):0;
      if((status=="succeeded"||status=="failed"||status=="cancelled")&&s.last_finished_attempt!=attempt) {
        const bool success=s.last_outcome=="succeeded";
        Statement done(state,success?
          "UPDATE backup_schedule SET last_success=?,last_error=NULL,last_finished_attempt=? WHERE singleton=1":
          "UPDATE backup_schedule SET last_failure=?,last_error=?,last_finished_attempt=? WHERE singleton=1");
        done.bind(1,now);
        if(!success) {
          std::string code=status=="cancelled"?"cancelled":"unknown";
          if(auto text=optional_text(job.raw,1)) {const auto error=MergeJson::parse(*text,nullptr,false);if(error.is_object())code=error.value("message_id",error.value("code",code));}
          if(s.last_outcome=="partial")code="am.backup.partial";
          if(s.last_outcome=="source_damaged")code="am.backup.source_damaged";
          done.bind(2,code);
        }
        done.bind(success?2:3,attempt);
        execute(done);s.last_finished_attempt=attempt;if(success)s.last_success=now;
      }
    }
}

bool due_locked(sqlite3* state, const BackupSchedule& s, std::int64_t now) {
    Statement active(state,"SELECT 1 FROM jobs WHERE type='library.backup' AND json_extract(params_json,'$.scheduled')=1 AND state NOT IN ('succeeded','failed','cancelled') LIMIT 1");
    const auto found=active.step();if(found!=SQLITE_ROW&&found!=SQLITE_DONE)throw sql_error(state,found);
    // An unsuccessful attempt anchors its next due date too: no failure loop.
    const auto anchor=std::max(s.last_run.value_or(0),s.last_success.value_or(0));
    const bool due=now>=anchor&&static_cast<std::uint64_t>(now)-static_cast<std::uint64_t>(anchor)>=static_cast<std::uint64_t>(s.interval_seconds);
    return found != SQLITE_ROW && (!s.last_run || due);
}
}  // namespace

Result<bool> backup_due(sqlite3* state, std::int64_t now) {
  return schedule_guard<bool>([&]() -> Result<bool> {
    StateLock lock(state);
    auto loaded = backup_schedule(state);
    if (!loaded) return loaded.error();
    return *loaded && due_locked(state, **loaded, now);
  });
}

Result<void> finish_backup_schedule(sqlite3* state, std::int64_t now) {
  return schedule_guard<void>([&]() -> Result<void> {
    StateLock lock(state);
    auto connection = am::db::Connection::borrow(state);
    auto transaction = am::db::Transaction::begin(connection);
    if (!transaction) return transaction.error();
    auto loaded = backup_schedule(state);
    if (!loaded) return loaded.error();
    if (*loaded) reconcile(state, **loaded, now);
    return transaction->commit();
  });
}

Result<std::optional<std::string>> queue_backup_schedule(sqlite3* state,std::int64_t now) {
  return schedule_guard<std::optional<std::string>>([&]() -> std::optional<std::string> {
    StateLock lock(state);require_schedule(state);auto connection=am::db::Connection::borrow(state);
    auto begun=am::db::Transaction::begin(connection);if(!begun)throw begun.error();auto transaction=std::move(*begun);
    auto loaded=backup_schedule(state);if(!loaded)throw loaded.error();if(!*loaded)return {};
    auto s=**loaded;
    reconcile(state, s, now);
    if (!due_locked(state, s, now)) {
      auto committed=transaction.commit();if(!committed)throw committed.error();return {};
    }
    const auto id=Uuid::v4().to_string();
    const MergeJson params{{"to",s.to},{"include_trash",s.include_trash},{"verify_source",s.verify_source},{"scheduled",true}};
    std::int64_t position=0;
    {Statement maximum(state,"SELECT COALESCE(MAX(position),0) FROM jobs WHERE parent_id IS NULL");const auto rc=maximum.step();if(rc!=SQLITE_ROW)throw sql_error(state,rc);position=sqlite3_column_int64(maximum.raw,0);}
    if(position==(std::numeric_limits<std::int64_t>::max)())throw Error::make(Errc::invalid_argument,"Job position overflow").id("am.jobs.position_overflow");
    Statement job(state,"INSERT INTO jobs(job_id,type,params_json,state,priority,position,created_at) VALUES(?,'library.backup',?,'queued',0,?,?)");
    job.bind(1,id);job.bind(2,params.dump());job.bind(3,position+1);job.bind(4,schedule_timestamp(now));execute(job);
    Statement update(state,"UPDATE backup_schedule SET last_run=?,last_job_id=?,last_finished_attempt=NULL WHERE singleton=1");update.bind(1,now);update.bind(2,id);execute(update);
    auto committed=transaction.commit();if(!committed)throw committed.error();return id;
  });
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
