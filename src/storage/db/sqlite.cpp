#include "am/foundation/log.hpp"
#include "am/storage/db/sqlite.hpp"

#include <sqlite3.h>

#include <climits>
#include <cerrno>
#include <exception>
#include <algorithm>
#include <memory>
#include <thread>

#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/tag_key.hpp"

namespace am::db {
namespace {
Error error(sqlite3* db, std::string id, int code = SQLITE_ERROR) {
  if ((code & 0xff) == SQLITE_INTERRUPT)
    return Error::make(Errc::cancelled, "Query interrupted").in("storage.db").id("am.cancelled");
  if (auto space = insufficient_space_error(db, code)) return *space;
  const auto primary = code & 0xff;
  const auto kind = primary == SQLITE_NOMEM ? Errc::resource_exhausted
                    : primary == SQLITE_CORRUPT || primary == SQLITE_NOTADB ? Errc::corrupt_data
                    : code == SQLITE_READONLY                        ? Errc::read_only
                    : primary == SQLITE_BUSY || primary == SQLITE_LOCKED ? Errc::locked
                                                                   : Errc::io_error;
  const char* database="unknown";
  if(db)if(const char* path=sqlite3_db_filename(db,"main")){const auto text=std::string_view(path);const auto slash=text.find_last_of("/\\");const auto file=slash==std::string_view::npos?text:text.substr(slash+1);if(file=="state.sqlite")database="state";else if(file=="userdata.sqlite")database="userdata";else if(file=="index.sqlite")database="index";}
  auto result=Error::make(kind, "SQLite operation failed", db ? sqlite3_errmsg(db) : "No database connection")
      .in("storage.db")
      .id(std::move(id));
  if(kind==Errc::corrupt_data)AM_LOG(error,"storage.db","db.corrupt","Database corruption",{{"database",std::string(database)}},&result);
  return result;
}
constexpr char pending_truncate[] = "3D_am.pending_wal_truncate";
struct BusyWait {
  bool skip = false;
  std::chrono::milliseconds limit;
  std::chrono::steady_clock::time_point started;
  static int retry(void* context, int count) noexcept {
    try {
      auto& self = *static_cast<BusyWait*>(context);
      if (self.skip) return 0;
      const auto now = std::chrono::steady_clock::now();
      if (count == 0) self.started = now;
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - self.started);
      if (elapsed >= self.limit) return 0;
      // Hypothesis: exponential pauses from 1 to 50 ms, sharing one attempt budget.
      const std::chrono::milliseconds pause{std::min(50, 1 << std::clamp(count, 0, 6))};
      std::this_thread::sleep_for(std::min(pause, self.limit - elapsed));
      // Compare milliseconds: converting an arbitrary positive budget to nanoseconds can overflow.
      return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - self.started) < self.limit ? 1 : 0;
    } catch (...) { return 0; } // Never unwind through SQLite's C callback.
  }
};
template <class T, class F>
Result<T> guard(F&& f) {
  try {
    return f();
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "SQLite allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception& e) {
    return Error::make(Errc::io_error, "SQLite operation failed", e.what()).id("am.db.error");
  } catch (...) {
    return Error::make(Errc::internal, "SQLite operation failed").id("am.db.error");
  }
}
}  // namespace
Error sqlite_error(sqlite3* db, std::string id, int code) { return error(db, std::move(id), code); }
Result<void> install_busy_handler(sqlite3* db, std::chrono::milliseconds wait) {
  return guard<void>([&]() -> Result<void> {
    if (!db || wait.count() <= 0)
      return Error::make(Errc::invalid_argument, "SQLite busy wait must be positive").in("storage.db").id("am.db.busy_wait_invalid");
    auto context = std::make_unique<BusyWait>();
    context->limit = wait;
    // Client data survives Connection moves/borrows and close_v2's deferred close.
    sqlite3_busy_handler(db, nullptr, nullptr);
    auto* raw = context.release();
    const int attached = sqlite3_set_clientdata(db, "3D_am.sqlite_busy_wait", raw,
        [](void* value) { delete static_cast<BusyWait*>(value); });
    // SQLite calls the destructor even if attaching fails with SQLITE_NOMEM.
    if (attached != SQLITE_OK) return error(db, "am.db.busy_handler", attached);
    const int installed = sqlite3_busy_handler(db, BusyWait::retry, raw);
    if (installed != SQLITE_OK) return error(db, "am.db.busy_handler", installed);
    return {};
  });
}
bool wal_truncation_pending(sqlite3* owner) noexcept {
  return sqlite3_get_clientdata(owner, pending_truncate) != nullptr;
}
void try_truncate_wal(sqlite3* owner, sqlite3* side) noexcept {
  auto* db = side ? side : owner;
  // TRUNCATE calls the busy handler even for readers. Keep the ordinary
  // contention policy intact for every other statement on this connection.
  auto* mutex = sqlite3_db_mutex(db);
  sqlite3_mutex_enter(mutex);
  auto* wait = static_cast<BusyWait*>(sqlite3_get_clientdata(db, "3D_am.sqlite_busy_wait"));
  if (wait) wait->skip = true;
  // SQLite retains committed frames on BUSY, FULL and I/O errors. As with
  // auto-checkpointing, a maintenance failure cannot undo a successful commit.
  const int rc = sqlite3_wal_checkpoint_v2(db, "main", SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr);
  if (wait) wait->skip = false;
  sqlite3_mutex_leave(mutex);
  // A non-owning marker survives closing the side connection. Release its
  // mutex first so the checkpoint never holds both connection locks.
  sqlite3_set_clientdata(owner, pending_truncate, rc == SQLITE_OK ? nullptr : owner, nullptr);
}
std::optional<Error> insufficient_space_error(sqlite3* db, int code) {
  const auto primary = code & 0xff;
  const auto native = db ? sqlite3_system_errno(db) : 0;
  bool full = primary == SQLITE_FULL;
  if (primary == SQLITE_IOERR) {
    full = native == ENOSPC;
#ifdef EDQUOT
    full = full || native == EDQUOT;
#endif
#ifdef _WIN32
    // sqlite3_system_errno returns the Windows VFS error, not a CRT errno.
    full = full || native == 112 /* ERROR_DISK_FULL */ || native == 39 /* ERROR_HANDLE_DISK_FULL */;
#endif
  }
  if (!full) return {};
  return Error::make(Errc::insufficient_space, "Insufficient space for database operation",
                     db ? sqlite3_errmsg(db) : "SQLite database is full")
      .in("storage.db").id("am.db.insufficient_space")
      .allow(ErrorAction::free_space).allow(ErrorAction::abort);
}
Statement::Statement(sqlite3_stmt* s) noexcept : stmt_(s) {}
Statement::Statement(Statement&& s) noexcept : stmt_(std::exchange(s.stmt_, nullptr)) {}
Statement& Statement::operator=(Statement&& s) noexcept {
  if (this != &s) {
    sqlite3_finalize(stmt_);
    stmt_ = std::exchange(s.stmt_, nullptr);
  }
  return *this;
}
Statement::~Statement() { sqlite3_finalize(stmt_); }
Result<void> Statement::bind(int i, std::string_view s) {
  return guard<void>([&]() -> Result<void> {
    const int rc = sqlite3_bind_text64(stmt_, i, s.empty() ? "" : s.data(), s.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
    if (rc != SQLITE_OK) return error(sqlite3_db_handle(stmt_), "am.db.bind", rc);
    return {};
  });
}
Result<void> Statement::bind(int i, std::int64_t v) {
  return guard<void>([&]() -> Result<void> {
    const int rc = sqlite3_bind_int64(stmt_, i, v);
    if (rc != SQLITE_OK) return error(sqlite3_db_handle(stmt_), "am.db.bind", rc);
    return {};
  });
}
Result<void> Statement::bind(int i, double v) {
  return guard<void>([&]() -> Result<void> {
    const int rc = sqlite3_bind_double(stmt_, i, v);
    if (rc != SQLITE_OK) return error(sqlite3_db_handle(stmt_), "am.db.bind", rc);
    return {};
  });
}
Result<void> Statement::bind_blob(int i, std::span<const std::byte> bytes) {
  return guard<void>([&]() -> Result<void> {
    // A null pointer means SQL NULL, even when the length is zero.
    const int rc = bytes.empty() ? sqlite3_bind_zeroblob(stmt_, i, 0)
                                 : sqlite3_bind_blob64(stmt_, i, bytes.data(), bytes.size(), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) return error(sqlite3_db_handle(stmt_), "am.db.bind", rc);
    return {};
  });
}
Result<void> Statement::reset() {
  return guard<void>([&]() -> Result<void> {
    const int rc = sqlite3_reset(stmt_);
    if (rc != SQLITE_OK) return error(sqlite3_db_handle(stmt_), "am.db.step", rc);
    return {};
  });
}
Result<void> Statement::bind_null(int i) {
  return guard<void>([&]() -> Result<void> {
    const int rc = sqlite3_bind_null(stmt_, i);
    if (rc != SQLITE_OK) return error(sqlite3_db_handle(stmt_), "am.db.bind", rc);
    return {};
  });
}
Result<Step> Statement::step() {
  return guard<Step>([&]() -> Result<Step> {
    const int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW) return Step::row;
    if (rc == SQLITE_DONE) return Step::done;
    return error(sqlite3_db_handle(stmt_), "am.db.step", rc);
  });
}
bool Statement::is_null(int c) const noexcept { return sqlite3_column_type(stmt_, c) == SQLITE_NULL; }
Result<std::string> Statement::text(int c) const {
  return guard<std::string>([&]() -> Result<std::string> {
    const auto* s = sqlite3_column_text(stmt_, c);
    const auto n = sqlite3_column_bytes(stmt_, c);
    if (!s && !is_null(c)) return error(sqlite3_db_handle(stmt_), "am.db.error", SQLITE_NOMEM);
    return s ? std::string(reinterpret_cast<const char*>(s), static_cast<std::size_t>(n)) : std::string{};
  });
}
std::int64_t Statement::integer(int c) const noexcept { return sqlite3_column_int64(stmt_, c); }
double Statement::real(int c) const noexcept { return sqlite3_column_double(stmt_, c); }
Connection::Connection(sqlite3* p, bool owned) noexcept : db_(p), owned_(owned) {}
std::string Connection::read_uri(const std::filesystem::path& path, bool immutable) {
  const auto absolute = std::filesystem::absolute(path).generic_u8string();
  std::string uri = "file:";
  constexpr char hex[] = "0123456789ABCDEF";
  for (unsigned char c : absolute) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '/' || c == ':' || c == '-' || c == '.' || c == '_' || c == '~') uri += static_cast<char>(c);
    else { uri += '%'; uri += hex[c >> 4]; uri += hex[c & 15]; }
  }
  return uri + (immutable ? "?mode=ro&immutable=1" : "?mode=ro");
}
Result<Connection> Connection::open_readonly(const std::filesystem::path& path, bool immutable) {
  return guard<Connection>([&]() -> Result<Connection> {
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(read_uri(path, immutable).c_str(), &raw,
                                   SQLITE_OPEN_URI | SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr);
    Connection c(raw, true);
    if (rc != SQLITE_OK) return error(raw, "am.db.open", rc);
    auto busy = install_busy_handler(raw);
    if (!busy) return busy.error();
    return c;
  });
}
Result<void> Connection::register_unicode_fold() {
  const auto fold = [](sqlite3_context* ctx, int, sqlite3_value** args) noexcept {
    try {
      if (sqlite3_value_type(args[0]) == SQLITE_NULL) { sqlite3_result_null(ctx); return; }
      auto s = reinterpret_cast<const char*>(sqlite3_value_text(args[0]));
      if (!s) { sqlite3_result_error_nomem(ctx); return; }
      const std::string_view text(s, static_cast<std::size_t>(sqlite3_value_bytes(args[0])));
      auto value = sqlite3_user_data(ctx) ? unicode::tag_search_key(text) : unicode::simple_casefold(text);
      if (!value) {
        if (value.error().code == Errc::resource_exhausted) sqlite3_result_error_nomem(ctx);
        else sqlite3_result_error(ctx, "Invalid Unicode text", -1);
        return;
      }
      sqlite3_result_text64(ctx,value->data(),value->size(),SQLITE_TRANSIENT,SQLITE_UTF8);
    } catch (...) { sqlite3_result_error_nomem(ctx); }
  };
  constexpr auto flags = SQLITE_UTF8 | SQLITE_DETERMINISTIC | SQLITE_INNOCUOUS;
  int rc = sqlite3_create_function_v2(db_, "am_fold", 1, flags, nullptr, fold, nullptr, nullptr, nullptr);
  if (rc != SQLITE_OK) return error(db_, "am.db.open", rc);
  rc = sqlite3_create_function_v2(db_, "am_tag_key", 1, flags, db_, fold, nullptr, nullptr, nullptr);
  if (rc != SQLITE_OK) return error(db_, "am.db.open", rc);
  return {};
}
ProgressHandler::ProgressHandler(sqlite3* db, int interval, std::function<bool()> interrupted)
    : db_(db), interrupted_(std::make_unique<std::function<bool()>>(std::move(interrupted))) {
  sqlite3_progress_handler(db_, interval, [](void* data) noexcept -> int {
    try { return (*static_cast<std::function<bool()>*>(data))() ? 1 : 0; }
    catch (...) { return 1; }
  }, interrupted_.get());
}
ProgressHandler::ProgressHandler(ProgressHandler&& other) noexcept
    : db_(std::exchange(other.db_, nullptr)), interrupted_(std::move(other.interrupted_)) {}
ProgressHandler::~ProgressHandler() {
  if (db_) sqlite3_progress_handler(db_, 0, nullptr, nullptr);
}
Result<ProgressHandler> Connection::progress_handler(int interval, std::function<bool()> interrupted) {
  return guard<ProgressHandler>([&]() -> Result<ProgressHandler> {
    if (interval <= 0 || !interrupted)
      return Error::make(Errc::invalid_argument, "Invalid progress handler").id("am.invalid_argument");
    return ProgressHandler(db_, interval, std::move(interrupted));
  });
}
Connection Connection::borrow(sqlite3* p) noexcept { return Connection(p, false); }
Connection::Connection(Connection&& c) noexcept
    : db_(std::exchange(c.db_, nullptr)), owned_(std::exchange(c.owned_, false)) {}
Connection& Connection::operator=(Connection&& c) noexcept {
  if (this != &c) {
    if (owned_) sqlite3_close_v2(db_);
    db_ = std::exchange(c.db_, nullptr);
    owned_ = std::exchange(c.owned_, false);
  }
  return *this;
}
Connection::~Connection() {
  if (owned_) sqlite3_close_v2(db_);
}
Result<Connection> Connection::open(const std::filesystem::path& p, bool ro, std::chrono::milliseconds wait) {
  return guard<Connection>([&]() -> Result<Connection> {
    if (wait.count() <= 0)
      return Error::make(Errc::invalid_argument, "SQLite busy wait must be positive").in("storage.db").id("am.db.busy_wait_invalid");
    const auto name = paths::native(p).u8string();
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(
        reinterpret_cast<const char*>(name.c_str()), &raw,
        (ro ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) | SQLITE_OPEN_FULLMUTEX, nullptr);
    Connection c(raw, true);
    if (rc != SQLITE_OK) return error(raw, "am.db.open", rc);
    auto installed = install_busy_handler(raw, wait);
    if (!installed) return installed.error();
    return c;
  });
}
Result<Statement> Connection::prepare(std::string_view sql) const {
  return guard<Statement>([&]() -> Result<Statement> {
    if (!db_ || sql.size() > INT_MAX) return error(db_, "am.db.prepare");
    sqlite3_stmt* raw = nullptr;
    const int rc = sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &raw, nullptr);
    Statement s(raw);
    if (rc != SQLITE_OK || !raw) return error(db_, "am.db.prepare", rc);
    return s;
  });
}
Result<void> Connection::exec(std::string_view sql) const {
  return guard<void>([&]() -> Result<void> {
    if (!db_) return error(db_, "am.db.exec");
    const std::string text(sql);
    const int rc = sqlite3_exec(db_, text.c_str(), nullptr, nullptr, nullptr);
    if (rc != SQLITE_OK) return error(db_, "am.db.exec", rc);
    return {};
  });
}
Transaction::Transaction(Connection& c) noexcept : db_(&c) {}
Result<Transaction> Transaction::begin(Connection& c) {
  auto r = c.exec("BEGIN IMMEDIATE");
  if (!r) return r.error();
  return Transaction(c);
}
Transaction::Transaction(Transaction&& t) noexcept : db_(std::exchange(t.db_, nullptr)) {}
Transaction& Transaction::operator=(Transaction&& t) noexcept {
  if (this != &t) {
    if (db_) (void)db_->exec("ROLLBACK");
    db_ = std::exchange(t.db_, nullptr);
  }
  return *this;
}
Transaction::~Transaction() {
  if (db_) (void)db_->exec("ROLLBACK");
}
Result<void> Transaction::commit() {
  if (!db_) return Error::make(Errc::invalid_argument, "Transaction is not active").id("am.db.transaction");
  auto r = db_->exec("COMMIT");
  if (r) db_ = nullptr;
  return r;
}
}  // namespace am::db
