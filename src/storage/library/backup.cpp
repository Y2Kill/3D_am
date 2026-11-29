#include "am/storage/library/backup.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/foundation/paths.hpp"
#include <sqlite3.h>
#include <memory>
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
