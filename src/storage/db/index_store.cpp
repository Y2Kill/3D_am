#include "am/storage/db/index_store.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <limits>
#include <map>
#include <tuple>
#include <variant>

#include "am/domain/file_types.hpp"
#include "am/foundation/tag_key.hpp"
#include "am/foundation/uuid.hpp"
#include "index_schema.hpp"

namespace am::db {
std::string_view index_date_key(IndexDate field) noexcept {
  // Extract at compile time, never from a user-supplied database.
  constexpr auto expression = [](std::string_view prefix) {
    constexpr std::string_view ddl(index_schema_sql, sizeof(index_schema_sql) - 1);
    const auto marker = ddl.find(prefix);
    if (marker == ddl.npos) return std::string_view{};
    const auto start = ddl.find_first_not_of(" \t\r\n", marker + prefix.size());
    const auto end = ddl.find(", asset_id", start);
    if (end == ddl.npos || end > ddl.find(';', start)) return std::string_view{};
    return ddl.substr(start, end - start);
  };
  constexpr auto created = expression("CREATE INDEX assets_created ON assets(");
  constexpr auto modified = expression("CREATE INDEX assets_modified ON assets(");
  static_assert(!created.empty() && !modified.empty());
  return field == IndexDate::created ? created : modified;
}

namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
template <class T, class F>
Result<T> guard(F&& f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Index allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception& e) {
    return Error::make(Errc::io_error, "Index operation failed", e.what()).id("am.db.index");
  } catch (...) {
    return Error::make(Errc::internal, "Index operation failed").id("am.db.index");
  }
}
bool sqlite_corruption(const Error& error) {
  // sqlite_error maps only SQLITE_CORRUPT and SQLITE_NOTADB to this code.
  return error.code == Errc::corrupt_data && error.component == "storage.db";
}
void flag_corrupt_index(const Connection& connection) noexcept {
  try {
    (void)connection.exec("INSERT INTO meta(key,value) VALUES('rebuild_required','1') "
                          "ON CONFLICT(key) DO UPDATE SET value='1'; "
                          "INSERT INTO meta(key,value) VALUES('database_check_failed','1') "
                          "ON CONFLICT(key) DO UPDATE SET value='1'");
  } catch (...) {}
}
template <class T, class F>
Result<T> guard(const Connection& connection, F&& f) {
  auto result = guard<T>(std::forward<F>(f));
  if (!result && sqlite_corruption(result.error())) flag_corrupt_index(connection);
  return result;
}
}  // namespace

// Statements stay on the transaction's connection and are finalized before commit or rollback.
class IndexStatements {
 public:
  explicit IndexStatements(Connection& connection, bool shadow = false) : connection_(connection), shadow_(shadow) {}

  Statement& get(std::string_view sql) {
    auto it = statements_.find(sql);
    if (it == statements_.end()) {
      auto text = std::string(sql);
      // Only the fixed INSERT/DELETE/rowid queries in put and erase use this
      // path. Qualify table operands, never columns (e.g. fts_assets.sources).
      if (shadow_) {
        for (const auto keyword : {std::string_view("INTO "), std::string_view("FROM ")}) {
          std::size_t pos = 0;
          while ((pos = text.find(keyword, pos)) != text.npos) {
            pos += keyword.size();
            if (text.compare(pos, 10, "json_each(") != 0) text.insert(pos, "build_");
          }
        }
      }
      return statements_.emplace(sql, take(connection_.prepare(text))).first->second;
    }
    take(it->second.reset());
    return it->second;
  }

 private:
  Connection& connection_;
  bool shadow_;
  std::map<std::string, Statement, std::less<>> statements_;
};

namespace {
Error inactive_transaction() {
  return Error::make(Errc::invalid_argument, "Transaction is not active").id("am.db.transaction");
}
constexpr std::string_view insert_image_sql =
    "INSERT INTO image_hashes(asset_id,ref,sha256,algo_ver,phash,dhash,w,h) VALUES(?,?,?,?,?,?,?,?)";
using Cell = std::variant<std::monostate, std::string_view, std::int64_t, double>;
Cell cell(const std::optional<std::string>& s) { return s ? Cell(std::string_view(*s)) : Cell{}; }
Cell cell(const std::optional<double>& d) { return d ? Cell(*d) : Cell{}; }
void insert_row(IndexStatements& statements, std::string_view sql, std::initializer_list<Cell> cells) {
  auto& s = statements.get(sql);
  int index = 0;
  for (const auto& v : cells) {
    ++index;
    std::visit(
        [&](const auto& x) {
          using T = std::decay_t<decltype(x)>;
          if constexpr (std::is_same_v<T, std::monostate>)
            take(s.bind_null(index));
          else
            take(s.bind(index, x));
        },
        v);
  }
  take(s.step());
}
void insert_formats(IndexStatements& statements, std::string_view id, std::string_view formats) {
  insert_row(statements, "INSERT INTO asset_formats(asset_id,type_id) SELECT DISTINCT ?,value FROM json_each(?)",
             {id, formats});
}
void erase(IndexStatements& statements, std::string_view id) {
  // Foreign keys cascade ordinary children and ownership maps after the FTS rows are removed.
  for (const auto* sql : {
      "DELETE FROM fts_assets WHERE rowid=(SELECT rowid FROM assets WHERE asset_id=?)",
      "DELETE FROM fts_names WHERE rowid IN (SELECT fts_rowid FROM fts_names_owner WHERE asset_id=?)",
      "DELETE FROM fts_docs WHERE rowid IN (SELECT fts_rowid FROM fts_docs_owner WHERE asset_id=?)",
      "DELETE FROM assets WHERE asset_id=?"}) {
    auto& s = statements.get(sql);
    take(s.bind(1, id));
    take(s.step());
  }
}
void put(IndexStatements& statements, const IndexRecord& r, bool replace = true) {
  const auto& a = r.summary;
  const auto& id = a.asset_id;
  if (replace) erase(statements, id);
  insert_row(
      statements,
      "INSERT INTO assets(asset_id,revision,rel_path,in_trash,zip_size,zip_mtime_ns,manifest_sha256,"
      "format_major,format_minor,title,"
      "description,created_at,modified_at,incomplete,health,health_detail,primary_preview,file_count,"
      "content_bytes,formats,manifest_json,set_sha256,stream_damage) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
      {id,
       a.revision,
       r.rel_path,
       std::int64_t(a.in_trash),
       r.zip_size,
       r.zip_mtime_ns,
       r.manifest_sha256,
       r.format_major,
       r.format_minor,
       cell(a.title),
       cell(r.description),
       r.created_at,
       r.modified_at,
       std::int64_t(r.incomplete),
       a.health,
       cell(r.health_detail),
       cell(r.primary_preview),
       a.file_count,
       cell(a.content_bytes),
       r.formats,
       r.manifest_json,
       cell(r.set_sha256),
       std::int64_t(r.stream_damage)});
  // Project the summary even when V3 failed or a newer minor has no validated child rows.
  insert_formats(statements, id, r.formats);
  for (const auto& f : r.files)
    insert_row(statements, "INSERT INTO files(asset_id,file_id,storage_path,name,size,sha256,origin_kind,type_id,name_key)"
                           " VALUES(?,?,?,?,?,?,?,?,?)",
               {id, f.id, f.storage_path, f.name, f.size, f.sha256, f.origin_kind, cell(f.type_id), f.name_key});
  for (const auto& image : r.images)
    insert_row(statements, insert_image_sql,
               {id, image.ref, image.sha256, image.algo_ver, image.phash, image.dhash, image.w, image.h});
  for (const auto& e : r.entries)
    insert_row(statements, "INSERT INTO input_entries(asset_id,entry_id,input_id,object_id,src_path,src_name,"
                           "entry_kind,size,crc32,result,file_id) VALUES(?,?,?,?,?,?,?,?,?,?,?)",
               {id, e.id, e.input_id, e.object_id, e.path, e.name, e.kind, cell(e.size), cell(e.crc32), e.result,
                cell(e.file_id)});
  for (const auto& o : r.objects)
    insert_row(statements, "INSERT INTO input_objects(asset_id,object_id,input_id,kind,volume_index,original_name,"
                           "size,sha256,name_key) VALUES(?,?,?,?,?,?,?,?,?)",
               {id, o.id, o.input_id, o.kind, o.volume_index, o.name, cell(o.size), cell(o.sha256), o.name_key});
  if (!r.minhash_sig.empty()) {
    auto& signature = statements.get("INSERT INTO asset_minhash(asset_id,sig) VALUES(?,?)");
    take(signature.bind(1, id));
    take(signature.bind_blob(2, r.minhash_sig));
    take(signature.step());
    static const std::string insert_bands = [] {
      std::string sql = "INSERT INTO asset_lsh(band,bucket,asset_id) VALUES";
      for (std::size_t band = 0; band < std::tuple_size_v<decltype(IndexRecord::lsh_buckets)>; ++band) {
        if (band != 0) sql += ',';
        sql += "(" + std::to_string(band) + ",?,?)";
      }
      return sql;
    }();
    auto& bands = statements.get(insert_bands);
    int parameter = 0;
    for (auto bucket : r.lsh_buckets) {
      take(bands.bind(++parameter, bucket));
      take(bands.bind(++parameter, id));
    }
    take(bands.step());
  }
  for (const auto& s : r.sources)
    insert_row(statements, "INSERT INTO sources(asset_id,source_id,kind,name,url) VALUES(?,?,?,?,?)",
               {id, s.id, s.kind, cell(s.name), cell(s.url)});
  for (const auto& t : r.tags)
    insert_row(statements, "INSERT INTO asset_tags(asset_id,tag,tag_key) VALUES(?,?,?)",
               {id, t, take(unicode::tag_search_key(t))});
  for (const auto& p : r.categories)
    insert_row(statements, "INSERT INTO asset_categories(asset_id,path) VALUES(?,?)", {id, p});
  for (const auto& f : r.fields)
    insert_row(statements, "INSERT INTO asset_fields(asset_id,scope,owner_id,field_id,type_id,num,txt,unit)"
                           " VALUES(?,?,?,?,?,?,?,?)",
               {id, f.scope, f.owner_id, f.field_id, cell(f.type_id), cell(f.num), cell(f.txt), cell(f.unit)});
  auto& asset_row = statements.get("SELECT rowid FROM assets WHERE asset_id=?");
  take(asset_row.bind(1, id));
  take(asset_row.step());
  const auto asset_rowid = asset_row.integer(0);
  take(asset_row.step());
  insert_row(
      statements, "INSERT INTO fts_assets(rowid,asset_id,title,description,authors,tags,sources) VALUES(?,?,?,?,?,?,?)",
      {asset_rowid, id, cell(a.title), cell(r.description), r.authors_text, r.tags_text, r.sources_text});
  for (const auto& n : r.names) {
    auto& owner = statements.get("INSERT INTO fts_names_owner(asset_id) VALUES(?) RETURNING fts_rowid");
    take(owner.bind(1, id)); take(owner.step());
    const auto rowid = owner.integer(0); take(owner.step());
    insert_row(statements, "INSERT INTO fts_names(rowid,asset_id,name) VALUES(?,?,?)", {rowid, id, n});
  }
}
void meta(IndexStatements& statements, std::string_view key, std::string_view value) {
  auto& s = statements.get("INSERT INTO meta(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value");
  take(s.bind(1, key));
  take(s.bind(2, value));
  take(s.step());
}
void advance_generation(IndexStatements& statements) {
  std::int64_t generation = 0;
  auto& q = statements.get("SELECT value FROM meta WHERE key='index_generation'");
  if (take(q.step()) == Step::row) {
    const auto text = take(q.text(0));
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), generation);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || generation < 0)
      throw Error::make(Errc::corrupt_data, "Invalid index generation").id("am.db.index");
    take(q.step());
  }
  if (generation == std::numeric_limits<std::int64_t>::max())
    throw Error::make(Errc::resource_exhausted, "Index generation exhausted").id("am.db.index");
  meta(statements, "index_generation", std::to_string(generation + 1));
}
void mark_row(IndexStatements& statements, const IndexMark& mark) {
  auto& s = statements.get(mark.stat ? "UPDATE assets SET health=?,health_detail=?,stream_damage=?,zip_size=?,"
                                       "zip_mtime_ns=?,rel_path=?,in_trash=? WHERE asset_id=?"
                                     : "UPDATE assets SET health=?,health_detail=?,stream_damage=? WHERE asset_id=?");
  take(s.bind(1, mark.health));
  take(s.bind(2, mark.health_detail));
  take(s.bind(3, std::int64_t(mark.stream_damage)));
  if (mark.stat) {
    take(s.bind(4, mark.stat->zip_size));
    take(s.bind(5, mark.stat->zip_mtime_ns));
    take(s.bind(6, mark.stat->rel_path));
    take(s.bind(7, std::int64_t(mark.stat->in_trash)));
    take(s.bind(8, mark.asset_id));
  } else
    take(s.bind(4, mark.asset_id));
  take(s.step());
}
}  // namespace
namespace {
// The borrowed connection is FULLMUTEX. Take its recursive mutex for the whole
// transaction, including the DDL cache reset, just like metadata::Locked.
struct IndexLock {
  sqlite3_mutex* mutex;
  explicit IndexLock(sqlite3* db) : mutex(sqlite3_db_mutex(db)) { sqlite3_mutex_enter(mutex); }
  ~IndexLock() { sqlite3_mutex_leave(mutex); }
  IndexLock(const IndexLock&) = delete;
};

struct Object {
  std::string type, owner;
  std::optional<std::string> sql;
  bool operator==(const Object&) const = default;
};
using Schema = std::map<std::string, Object>;
Schema objects(Connection& db) {
  auto q = take(db.prepare("SELECT type,name,tbl_name,sql FROM main.sqlite_schema"));
  Schema rows;
  while (take(q.step()) == Step::row) {
    Object o{take(q.text(0)), take(q.text(2)), {}};
    if (!q.is_null(3)) o.sql = take(q.text(3));
    rows.emplace(take(q.text(1)), std::move(o));
  }
  return rows;
}
void require_schema(bool ok) {
  if (!ok) throw Error::make(Errc::corrupt_data, "Index schema mismatch during swap").id("am.db.index");
}
struct Reference {
  Schema rows;
  std::vector<std::string> tables;
  std::string create;
};
const Reference& reference() {
  static const Reference ref = [] {
    sqlite3* raw = nullptr;
    const auto rc = sqlite3_open(":memory:", &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> owner(raw, sqlite3_close_v2);
    if (rc != SQLITE_OK) throw sqlite_error(raw, "am.db.open", rc);
    auto db = Connection::borrow(raw);
    take(db.exec(index_schema_sql));
    Reference r{objects(db), {}, {}};
    // Only top-level DDL from the embedded schema, in creation order.
    auto q = take(db.prepare(
        "SELECT s.name FROM sqlite_schema s JOIN pragma_table_list t ON t.name=s.tbl_name AND t.schema='main' "
        "WHERE t.type IN ('table','virtual') AND s.sql IS NOT NULL ORDER BY s.rowid"));
    while (take(q.step()) == Step::row) {
      const auto name = take(q.text(0));
      const auto& o = r.rows.at(name);
      auto sql = o.sql.value();
      auto prefix = [&](const std::string& marker) {
        auto pos = sql.find(marker);
        require_schema(pos != sql.npos);
        sql.insert(pos + marker.find_last_of(' ') + 1, "build_");
      };
      if (o.type == "table") {
        r.tables.push_back(name);
        prefix("TABLE " + name);
        if (sql.find("REFERENCES assets(") != sql.npos) prefix("REFERENCES assets");
      } else {
        prefix("INDEX " + name);
        prefix("ON " + o.owner + "(");
      }
      r.create += sql + ";\n";
    }
    require_schema(!r.tables.empty() && r.tables.front() == "meta");
    return r;
  }();
  return ref;
}
struct RestorePragma {
  sqlite3* raw;
  const char* sql;
  ~RestorePragma() { sqlite3_exec(raw, sql, nullptr, nullptr, nullptr); }
};
}  // namespace

DeferredCheckpoints::DeferredCheckpoints(sqlite3* index) : index_(index) {
  const char* path = sqlite3_db_filename(index, "main");
  if (!path || !*path ||
      sqlite3_open_v2(path, &side_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
    // Ordinary automatic checkpoints still work, only slower.
    sqlite3_close(side_);
    side_ = nullptr;
    return;
  }
  // Same durability as the index connection, which can always be rebuilt.
  sqlite3_exec(side_, "PRAGMA synchronous=NORMAL", nullptr, nullptr, nullptr);
  sqlite3_wal_hook(index_, &DeferredCheckpoints::committed, this);
}
DeferredCheckpoints::~DeferredCheckpoints() {
  if (!side_) return;
  sqlite3_wal_autocheckpoint(index_, 1000);  // SQLite default; replaces the hook.
  sqlite3_close(side_);
}
int DeferredCheckpoints::committed(void* self, sqlite3*, const char* database, int pages) {
  if (std::string_view(database) == "main") static_cast<DeferredCheckpoints*>(self)->pages_ = pages;
  return SQLITE_OK;
}
void DeferredCheckpoints::truncate() noexcept {
  try_truncate_wal(index_, side_);
}
void DeferredCheckpoints::run(bool force) {
  if (!side_) return;
  const int pages = pages_;
  // A completed checkpoint lets the next writer restart the WAL. A pinned
  // reader prevents that, so retry only after the same amount again.
  if (pages < done_) done_ = 0;
  if (!force) {
    // An HDD writes a few scattered pages as slowly as a long run of them, so
    // let the WAL grow to half of the file. Then the number of checkpoints is
    // logarithmic, and WAL plus new tables fit the reserve of shadow_space.
    // The floor is 64 MiB at the default page size. Both are hypotheses.
    const int added = pages - done_;
    if (added < 16384) return;
    std::int64_t file = 0;
    if (sqlite3_stmt* q = nullptr; sqlite3_prepare_v2(side_, "PRAGMA page_count", -1, &q, nullptr) == SQLITE_OK) {
      if (sqlite3_step(q) == SQLITE_ROW) file = sqlite3_column_int64(q, 0);
      sqlite3_finalize(q);
    }
    if (added < file / 2) return;
  }
  // Passive: never waits for readers or writers. SQLite also ignores failures
  // of automatic checkpoints, and the frames stay in the WAL.
  sqlite3_wal_checkpoint_v2(side_, "main", SQLITE_CHECKPOINT_PASSIVE, nullptr, nullptr);
  done_ = pages;
}

Result<std::uint64_t> IndexStore::shadow_space() const {
  return guard<std::uint64_t>([&]() -> Result<std::uint64_t> {
    IndexLock lock(raw_);
    auto q = take(db_.prepare("SELECT (page_count-freelist_count)*page_size "
                              "FROM pragma_page_count,pragma_freelist_count,pragma_page_size"));
    take(q.step());
    // Hypothesis: reserve a second live set plus one set for a pinned WAL.
    return static_cast<std::uint64_t>(q.integer(0)) * 2;
  });
}
Result<void> IndexStore::shadow_batch(std::span<const IndexRecord> records, std::span<const std::string> remove) {
  return guard<void>([&]() -> Result<void> {
    IndexLock lock(raw_);
    std::optional<Transaction> tx;
    if (sqlite3_get_autocommit(raw_)) tx = take(Transaction::begin(db_));
    {
      IndexStatements statements(db_, true);
      for (const auto& id : remove) erase(statements, id);
      for (const auto& row : records) put(statements, row, false);
    }
    if (tx) take(tx->commit());
    return {};
  });
}
Result<Transaction> IndexStore::begin_shadow_build() {
  return guard<Transaction>([&]() -> Result<Transaction> {
    IndexLock lock(raw_);
    return Transaction::begin(db_);
  });
}

Result<void> IndexStore::create_shadow() {
  return guard<void>([&]() -> Result<void> {
    IndexLock lock(raw_);
    auto tx = take(Transaction::begin(db_));
    take(db_.exec(reference().create));
    take(tx.commit());
    return {};
  });
}

Result<void> IndexStore::publish_shadow(std::string_view rebuilt_at, const std::function<void()>& before_commit) {
  return guard<void>([&]() -> Result<void> {
    IndexLock lock(raw_);
    const auto& ref = reference();
    if (take(get_meta("database_check_failed")) == "1")
      return Error::make(Errc::corrupt_data, "Refusing to publish over a damaged database").id("am.db.index");
    // Destroy the transaction before RESET on every exit, including failed COMMIT.
    RestorePragma reset{raw_, "PRAGMA writable_schema=RESET"};
    auto tx = take(Transaction::begin(db_));
    for (const auto& name : ref.tables)
      take(db_.exec("ALTER TABLE main." + name + " RENAME TO old_" + name));
    for (const auto& name : ref.tables)
      take(db_.exec("ALTER TABLE main.build_" + name + " RENAME TO " + name));

    // RENAME preserves explicit index names and changes quoting, including
    // inside FTS5. Only rewrite known identities, never page numbers.
    take(db_.exec("PRAGMA writable_schema=ON"));
    {
      IndexStatements statements(db_);
      for (const auto& [name, obj] : ref.rows) {
        if (!obj.sql) continue;
        if (obj.type == "index") {
          const auto old = "old_" + name;
          const auto build = "build_" + name;
          const auto owner = "old_" + obj.owner;
          const auto from = "INDEX " + name + " ";
          const auto to = "INDEX " + old + " ";
          insert_row(statements, "UPDATE main.sqlite_schema SET name=?,sql=replace(sql,?,?) "
                                 "WHERE type='index' AND name=? AND tbl_name=?",
                     {old, from, to, name, owner});
          require_schema(sqlite3_changes(raw_) == 1);
          insert_row(statements, "UPDATE main.sqlite_schema SET name=?,sql=? "
                                 "WHERE type='index' AND name=? AND tbl_name=?",
                     {name, *obj.sql, build, obj.owner});
        } else {
          require_schema(obj.type == "table");
          insert_row(statements, "UPDATE main.sqlite_schema SET sql=? WHERE type='table' AND name=? AND tbl_name=?",
                     {*obj.sql, name, obj.owner});
        }
        require_schema(sqlite3_changes(raw_) == 1);
      }
    }
    take(db_.exec("PRAGMA writable_schema=OFF"));
    auto actual = objects(db_);
    std::erase_if(actual, [](const auto& row) { return row.second.owner.starts_with("old_"); });
    require_schema(actual == ref.rows);
    take(db_.exec("INSERT INTO meta SELECT * FROM old_meta ORDER BY rowid;"
                  "INSERT INTO suggestions SELECT s.* FROM old_suggestions s "
                  "WHERE EXISTS(SELECT 1 FROM assets a WHERE a.asset_id=s.asset_id);"
                  "UPDATE assets AS a SET health='corrupt',health_detail=o.health_detail,stream_damage=1 "
                  "FROM old_assets o WHERE o.stream_damage=1 AND a.asset_id=o.asset_id "
                  "AND a.zip_size=o.zip_size AND a.zip_mtime_ns=o.zip_mtime_ns"));
    {
      IndexStatements statements(db_);
      meta(statements, "index_instance", Uuid::v7().to_string());
      meta(statements, "rebuild_required", "0");
      meta(statements, "rebuilt_at", rebuilt_at);
      meta(statements, "file_types_version", std::to_string(file_types::version));
      advance_generation(statements);
    }
    if (before_commit) before_commit();
    take(tx.commit());
    return {};
  });
}

Result<void> IndexStore::discard_shadow(bool published, std::chrono::nanoseconds* peak, std::recursive_mutex* gate) {
  return guard<void>([&]() -> Result<void> {
    const auto& names = reference().tables;
    for (auto i = names.rbegin(); i != names.rend(); ++i) {
      std::unique_lock<std::recursive_mutex> owner;
      if (gate) owner = std::unique_lock(*gate);
      auto start = std::chrono::steady_clock::now();
      IndexLock lock(raw_);
      {
        RestorePragma restore{raw_, "PRAGMA foreign_keys=ON"};
        take(db_.exec("PRAGMA foreign_keys=OFF"));
        auto tx = take(Transaction::begin(db_));
        take(db_.exec(std::string("DROP TABLE IF EXISTS main.") + (published ? "old_" : "build_") + *i));
        take(tx.commit());
      }
      if (peak) *peak = std::max(*peak, std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now() - start));
    }
    return {};
  });
}

Result<void> IndexStore::replace(IndexRecord r, bool preserve_suggestions) {
  return guard<void>(db_, [&]() -> Result<void> {
    auto tx = take(Transaction::begin(db_));
    {
      auto damage = take(db_.prepare("SELECT health_detail FROM assets WHERE asset_id=? AND zip_size=? "
                                     "AND zip_mtime_ns=? AND stream_damage=1"));
      take(damage.bind(1,r.summary.asset_id)); take(damage.bind(2,r.zip_size)); take(damage.bind(3,r.zip_mtime_ns));
      if (take(damage.step()) == Step::row) {
        r.summary.health = "corrupt";
        r.health_detail = take(damage.text(0));
        r.stream_damage = true;
      }
    }
    {
      IndexStatements statements(db_);
      // Replacing the asset cascades to its children. Keep suggestions only
      // across metadata-only commits, inside this same transaction.
      if (preserve_suggestions) {
        take(db_.exec("CREATE TEMP TABLE IF NOT EXISTS kept_suggestions AS SELECT * FROM suggestions WHERE 0"));
        auto keep = take(db_.prepare("INSERT INTO temp.kept_suggestions SELECT * FROM suggestions WHERE asset_id=?"));
        take(keep.bind(1, r.summary.asset_id));
        take(keep.step());
      }
      put(statements, r);
      if (preserve_suggestions)
        take(db_.exec("INSERT INTO suggestions SELECT * FROM temp.kept_suggestions; DELETE FROM temp.kept_suggestions"));
      advance_generation(statements);
    }
    take(tx.commit());
    return {};
  });
}
Result<void> IndexStore::remove(std::string_view id) {
  return guard<void>(db_, [&]() -> Result<void> {
    auto tx = take(Transaction::begin(db_));
    {
      IndexStatements statements(db_);
      erase(statements, id);
      advance_generation(statements);
    }
    take(tx.commit());
    return {};
  });
}
Result<IndexTransaction> IndexStore::begin_rebuild() {
  return guard<IndexTransaction>(db_, [&]() -> Result<IndexTransaction> {
    auto tx = take(Transaction::begin(db_));
    take(db_.exec("DELETE FROM fts_assets; DELETE FROM fts_names; DELETE FROM fts_docs; DELETE FROM assets;"));
    IndexTransaction rebuild(*this, std::move(tx), true);
    meta(*rebuild.statements_, "index_instance", Uuid::v7().to_string());
    return rebuild;
  });
}
Result<IndexTransaction> IndexStore::begin_sync() {
  return guard<IndexTransaction>(db_,
      [&]() -> Result<IndexTransaction> { return IndexTransaction(*this, take(Transaction::begin(db_))); });
}
IndexTransaction::IndexTransaction(IndexStore& s, Transaction&& t, bool empty)
    : store_(&s), transaction_(std::move(t)), statements_(std::make_unique<IndexStatements>(s.db_)),
      empty_rebuild_(empty) {}
IndexTransaction::IndexTransaction(IndexTransaction&& other) noexcept
    : store_(std::exchange(other.store_, nullptr)), transaction_(std::move(other.transaction_)),
      statements_(std::move(other.statements_)), empty_rebuild_(other.empty_rebuild_), corrupt_(other.corrupt_),
      dirty_(other.dirty_), failure_(std::move(other.failure_)) {}
IndexTransaction& IndexTransaction::operator=(IndexTransaction&& other) noexcept {
  if (this != &other) {
    finish();
    store_ = std::exchange(other.store_, nullptr); transaction_ = std::move(other.transaction_);
    statements_ = std::move(other.statements_);
    empty_rebuild_ = other.empty_rebuild_; corrupt_ = other.corrupt_; dirty_ = other.dirty_;
    failure_ = std::move(other.failure_);
  }
  return *this;
}
void IndexTransaction::finish() noexcept {
  // Roll back first: the durable corruption marker must survive the failed transaction.
  statements_.reset();
  transaction_.reset();
  if (store_ && corrupt_) flag_corrupt_index(store_->db_);
  if (store_ && empty_rebuild_) try_truncate_wal(store_->raw_);
}
IndexTransaction::~IndexTransaction() { finish(); }
Result<void> IndexTransaction::observed(Result<void> result) {
  if (!result) {
    if (!failure_) failure_ = result.error();
    if (sqlite_corruption(result.error())) corrupt_ = true;
  }
  return result;
}
Result<void> IndexTransaction::insert(const IndexRecord& r) {
  if (!statements_) return inactive_transaction();
  return observed(guard<void>([&]() -> Result<void> {
    put(*statements_, r, !empty_rebuild_);
    dirty_ = true;
    return {};
  }));
}
Result<void> IndexTransaction::mark(const IndexMark& mark) {
  if (!statements_) return inactive_transaction();
  return observed(guard<void>([&]() -> Result<void> {
    mark_row(*statements_, mark);
    dirty_ = true;
    return {};
  }));
}
Result<bool> IndexTransaction::images(std::string_view asset, std::vector<IndexedImage> images) {
  if (!statements_) return inactive_transaction();
  auto result = guard<bool>([&]() -> Result<bool> {
    auto& db = store_->db_;
    auto q =
        take(db.prepare("SELECT ref,sha256,phash,dhash,w,h,algo_ver FROM image_hashes WHERE asset_id=? ORDER BY ref"));
    take(q.bind(1, asset));
    std::vector<IndexedImage> previous;
    while (take(q.step()) == Step::row)
      previous.push_back(
          {take(q.text(0)), take(q.text(1)), q.integer(2), q.integer(3), q.integer(4), q.integer(5), q.integer(6)});
    std::sort(images.begin(), images.end(), [](const auto& a, const auto& b) { return a.ref < b.ref; });
    if (previous == images) return false;
    auto erase = take(db.prepare("DELETE FROM image_hashes WHERE asset_id=?"));
    take(erase.bind(1, asset));
    take(erase.step());
    for (const auto& im : images)
      insert_row(*statements_, insert_image_sql,
                 {asset, im.ref, im.sha256, im.algo_ver, im.phash, im.dhash, im.w, im.h});
    dirty_ = true;
    return true;
  });
  if (!result) (void)observed(result.error());
  return result;
}
Result<void> IndexTransaction::commit() {
  if (failure_) return *failure_;
  if (!statements_) return inactive_transaction();
  return observed(guard<void>([&]() -> Result<void> {
    if (dirty_) advance_generation(*statements_);
    statements_.reset();
    return transaction_->commit();
  }));
}
Result<void> IndexTransaction::commit(std::string_view time) {
  if (failure_) return *failure_;
  if (!statements_) return inactive_transaction();
  return observed(guard<void>([&]() -> Result<void> {
    meta(*statements_, "rebuild_required", "0");
    meta(*statements_, "rebuilt_at", time);
    meta(*statements_, "file_types_version", std::to_string(file_types::version));
    advance_generation(*statements_);
    statements_.reset();
    take(transaction_->commit());
    return {};
  }));
}
Result<void> IndexStore::refresh_formats(const std::function<Result<std::string>(std::string_view)>& project) {
  return guard<void>(db_, [&]() -> Result<void> {
    // Catalog holds the library writer lock. Do not open a write transaction on a warm start.
    if (const auto version = take(get_meta("file_types_version"))) {
      unsigned parsed = 0;
      const auto end = version->data() + version->size();
      auto result = std::from_chars(version->data(), end, parsed);
      if (result.ec != std::errc{} || result.ptr != end)
        return Error::make(Errc::corrupt_data, "Invalid file type registry version").id("am.db.index");
      if (parsed >= file_types::version) return {};
    }
    auto tx = take(Transaction::begin(db_));
    IndexStatements statements(db_);
    std::string id;
    bool changed = false;
    for (;;) {
      auto& q = statements.get("SELECT asset_id,manifest_json,formats FROM assets "
                               "WHERE asset_id>? ORDER BY asset_id LIMIT 1");
      take(q.bind(1, id));
      if (take(q.step()) == Step::done) break;
      id = take(q.text(0));
      const auto formats = take(project(take(q.text(1))));
      const bool same = !q.is_null(2) && take(q.text(2)) == formats;
      take(q.reset());  // Never iterate an active cursor while modifying its table.
      if (same) continue;
      insert_row(statements, "UPDATE assets SET formats=? WHERE asset_id=?", {formats, id});
      insert_row(statements, "DELETE FROM asset_formats WHERE asset_id=?", {id});
      insert_formats(statements, id, formats);
      changed = true;
    }
    if (changed) advance_generation(statements);
    meta(statements, "file_types_version", std::to_string(file_types::version));
    return tx.commit();
  });
}

Result<void> IndexStore::mark_rebuild_required() {
  return set_meta("rebuild_required", "1");
}
Result<std::optional<std::string>> IndexStore::get_meta(std::string_view key) const {
  return guard<std::optional<std::string>>(db_, [&]() -> Result<std::optional<std::string>> {
    auto s = take(db_.prepare("SELECT value FROM meta WHERE key=?"));
    take(s.bind(1,key));
    if (take(s.step()) != Step::row) return std::optional<std::string>{};
    return std::optional(take(s.text(0)));
  });
}
Result<void> IndexStore::set_meta(std::string_view key, std::string_view value) {
  return guard<void>(db_, [&]() -> Result<void> {
    IndexStatements statements(db_);
    meta(statements, key, value);
    return {};
  });
}
Result<void> IndexStore::mark(const IndexMark& mark) {
  return guard<void>(db_, [&]() -> Result<void> {
    auto tx = take(Transaction::begin(db_));
    {
      IndexStatements statements(db_);
      mark_row(statements, mark);
      advance_generation(statements);
    }
    take(tx.commit());
    return {};
  });
}
Result<std::vector<IndexState>> IndexStore::sync_state(std::string_view asset_id) const {
  return guard<std::vector<IndexState>>(db_, [&]() -> Result<std::vector<IndexState>> {
    const std::string columns =
        "SELECT asset_id,rel_path,zip_size,health,zip_mtime_ns,coalesce(health_detail,''),stream_damage,"
        "revision,manifest_sha256,in_trash FROM assets ";
    auto statement = take(db_.prepare(columns + (asset_id.empty() ? "ORDER BY asset_id" : "WHERE asset_id=?")));
    if (!asset_id.empty()) take(statement.bind(1, asset_id));
    std::vector<IndexState> rows;
    while (take(statement.step()) == Step::row)
      rows.push_back({take(statement.text(0)), take(statement.text(1)), take(statement.text(2)),
                      take(statement.text(3)), statement.integer(4), take(statement.text(5)), statement.integer(6) != 0,
                      statement.integer(7), take(statement.text(8)), statement.integer(9) != 0});
    return rows;
  });
}
Result<TrashSummary> summarize_trash(const std::vector<std::string>& sizes) {
  return guard<TrashSummary>([&]() -> Result<TrashSummary> {
    std::uint64_t total = 0;
    bool overflow = false;
    for (const auto& s : sizes) {
      std::uint64_t n = 0;
      const auto parsed = std::from_chars(s.data(), s.data() + s.size(), n);
      if (s.empty() || (s.size() > 1 && s.front() == '0') || parsed.ec != std::errc{} ||
          parsed.ptr != s.data() + s.size())
        return Error::make(Errc::corrupt_data, "Invalid indexed ZIP size").id("am.db.index");
      if (n > UINT64_MAX - total)
        overflow = true;
      else if (!overflow)
        total += n;
    }
    return TrashSummary{static_cast<std::uint64_t>(sizes.size()),
                        overflow ? std::nullopt : std::optional(std::to_string(total))};
  });
}
Result<TrashSummary> IndexStore::trash_summary() const {
  return guard<TrashSummary>(db_, [&]() -> Result<TrashSummary> {
    auto s = take(db_.prepare("SELECT zip_size FROM assets WHERE in_trash=1 ORDER BY asset_id"));
    std::vector<std::string> sizes;
    while (take(s.step()) == Step::row) sizes.push_back(take(s.text(0)));
    return summarize_trash(sizes);
  });
}
Result<bool> IndexStore::rebuild_required() const {
  return guard<bool>(db_, [&]() -> Result<bool> {
    auto s = take(db_.prepare("SELECT value FROM meta WHERE key='rebuild_required'"));
    return take(s.step()) != Step::row || take(s.text(0)) != "0";
  });
}
Result<std::int64_t> IndexStore::count() const {
  return guard<std::int64_t>(db_, [&]() -> Result<std::int64_t> {
    auto s = take(db_.prepare("SELECT count(*) FROM assets"));
    take(s.step());
    return s.integer(0);
  });
}
Result<std::vector<IndexSummary>> IndexStore::list(bool trash) const {
  return guard<std::vector<IndexSummary>>(db_, [&]() -> Result<std::vector<IndexSummary>> {
    auto s =
        take(db_.prepare("SELECT asset_id,revision,title,health,file_count,content_bytes,in_trash FROM assets WHERE ? "
                         "OR in_trash=0 ORDER BY asset_id"));
    take(s.bind(1, std::int64_t(trash)));
    std::vector<IndexSummary> rows;
    while (take(s.step()) == Step::row) {
      IndexSummary r;
      r.asset_id = take(s.text(0));
      r.revision = s.integer(1);
      if (!s.is_null(2)) r.title = take(s.text(2));
      r.health = take(s.text(3));
      r.file_count = s.integer(4);
      if (!s.is_null(5)) r.content_bytes = take(s.text(5));
      r.in_trash = s.integer(6) != 0;
      rows.push_back(std::move(r));
    }
    return rows;
  });
}
}  // namespace am::db
