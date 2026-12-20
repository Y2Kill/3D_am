#include "am/storage/fs/publish.hpp"

#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace am::storage::fs {
namespace {
Error error(Errc code, std::string_view id, std::string detail = {}) {
  auto result = Error::make(code, "Export filesystem operation failed", std::move(detail))
      .in("storage.fs").id(std::string(id));
  if (code == Errc::insufficient_space) result.actions = {ErrorAction::free_space,ErrorAction::abort};
  return result;
}
Error io(unsigned long code) {
#ifdef _WIN32
  const bool full = code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL;
#else
  const bool full = code == ENOSPC || code == EDQUOT;
#endif
  return error(full ? Errc::insufficient_space : Errc::io_error,
               full ? "am.export.insufficient_space" : "am.export.io_error", "OS error=" + std::to_string(code));
}
bool orphan_name(const std::filesystem::path& path) {
  const auto name = path.filename().u8string();
  const std::string text(name.begin(), name.end());
  std::string_view id(text);
  if (id.starts_with(".am-export-")) id.remove_prefix(11);
  else if (id.starts_with(".am-diag-")) id.remove_prefix(9);
  else return false;
  if (!id.ends_with(".tmp")) return false;
  id.remove_suffix(4);
  return Uuid::parse_canonical(id).has_value();
}
}  // namespace

Result<void> remove_empty_directory(const std::filesystem::path& target) {
  const auto info = paths::node_info(target);
  if (!info || info->kind != paths::NodeKind::directory || info->cloud_placeholder)
    return error(Errc::conflict,"am.backup.target_exists");
#ifdef _WIN32
  if (!RemoveDirectoryW(paths::native(target).c_str()))
#else
  if (::rmdir(target.c_str()) != 0)
#endif
    return error(Errc::conflict,"am.backup.target_exists");
  return {};
}
Result<void> sync_directory(const std::filesystem::path& path) {
#ifdef _WIN32
  (void)path; // Publication uses MOVEFILE_WRITE_THROUGH.
#else
  const int fd = ::open(path.c_str(),O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd == -1) return io(errno);
  const int rc = ::fsync(fd);
  const int saved = errno;
  const int closed = ::close(fd);
  if (rc != 0) return io(saved);
  if (closed != 0) return io(errno);
#endif
  return {};
}

Error publish_not_durable_warning(const std::filesystem::path& target) {
  const auto name = target.filename().u8string();
  return Error::make(Errc::incomplete, "Published file durability is unconfirmed",
                     "Directory flush after rename failed: " + std::string(name.begin(), name.end()))
      .in("storage.fs").id("am.storage.publish_not_durable").with_severity(Severity::warning);
}

Result<Published> publish_no_replace(const std::filesystem::path& temporary, const std::filesystem::path& target,
                                     const PublishOptions& options) {
  try {
    Published published;
#ifdef _WIN32
    if (!MoveFileExW(paths::native(temporary).c_str(), paths::native(target).c_str(), MOVEFILE_WRITE_THROUGH)) {
      const auto code = GetLastError();
      if (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS || paths::node_info(target))
        return error(Errc::conflict, "am.export.target_exists");
      return io(code);
    }
#else
    bool moved = false;
    int unsupported_error = ENOSYS;
#ifdef SYS_renameat2
    if (!options.unlink_after_link) {
      if (::syscall(SYS_renameat2, AT_FDCWD, temporary.c_str(), AT_FDCWD, target.c_str(), 1U) == 0) moved = true;
      else {
        const auto code = errno;
        if (code == EEXIST) return error(Errc::conflict, "am.export.target_exists");
        if (code != ENOSYS && code != EINVAL && code != EOPNOTSUPP) return io(code);
        unsupported_error = code;
      }
    }
#endif
    if (!moved) {
      std::error_code status_error;
      if (std::filesystem::is_directory(std::filesystem::symlink_status(temporary, status_error)))
        return error(Errc::unsupported, "am.storage.publish_unsupported",
                     "renameat2(RENAME_NOREPLACE): errno=" + std::to_string(unsupported_error));
      // The established atomic hard-link path for ordinary files is unchanged.
      if (::link(temporary.c_str(), target.c_str()) != 0) {
        const auto code = errno;
        if (code == EEXIST) return error(Errc::conflict, "am.export.target_exists");
        return io(code);
      }
      Result<void> removed;
      if (options.unlink_after_link) removed = options.unlink_after_link(temporary);
      else if (::unlink(temporary.c_str()) != 0) removed = io(errno);
      if (!removed)
        published.cleanup_warning = error(Errc::incomplete, "am.storage.publish_cleanup_failed",
            "Published file still has its temporary name").with_severity(Severity::warning).caused_by(removed.error());
    }
#endif
    // After the rename the target holds complete, flushed bytes. A failed directory
    // flush no longer fails publication: retrying would only collide with the
    // file that already exists (T-054).
    if (options.directory_sync) published.durable = static_cast<bool>(options.directory_sync());
#ifndef _WIN32
    else {
      const int directory = ::open(target.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
      if (directory == -1) published.durable = false;
      else {
        if (::fsync(directory) != 0) published.durable = false;
        ::close(directory);
      }
    }
#endif
    return published;
  } catch (const std::bad_alloc&) { return error(Errc::resource_exhausted, "am.export.out_of_memory"); }
  catch (const std::exception& exception) { return error(Errc::io_error, "am.export.io_error", exception.what()); }
}

Result<std::size_t> cleanup_export_orphans(const std::filesystem::path& directory, const OrphanOptions& options) {
  try {
    std::size_t removed = 0;
    for (const auto& entry : std::filesystem::directory_iterator(paths::native(directory))) {
      if (!orphan_name(entry.path())) continue;
      const auto info = paths::node_info(entry.path());
      if (!info || info->kind != paths::NodeKind::file || info->cloud_placeholder) continue;
      std::error_code ec;
      const auto modified = entry.last_write_time(ec);
      if (ec || modified >= options.now || options.now - modified <= options.age) continue;
#ifdef _WIN32
      const auto handle = CreateFileW(entry.path().c_str(), DELETE | FILE_READ_ATTRIBUTES, 0, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
      if (handle == INVALID_HANDLE_VALUE) continue;
      BY_HANDLE_FILE_INFORMATION attributes{};
      if (GetFileInformationByHandle(handle, &attributes) &&
          !(attributes.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        // Recheck age from the exclusively held object, not the earlier name.
        ULARGE_INTEGER ticks{};
        ticks.LowPart = attributes.ftLastWriteTime.dwLowDateTime;
        ticks.HighPart = attributes.ftLastWriteTime.dwHighDateTime;
        // FILETIME counts 100 ns since 1601; convert through system_clock so
        // the file_clock epoch is an implementation detail.
        using WindowsTicks = std::chrono::duration<std::int64_t, std::ratio<1,10000000>>;
        const auto unix_time = WindowsTicks(static_cast<std::int64_t>(ticks.QuadPart) - 116444736000000000LL);
        const auto current = std::chrono::clock_cast<std::chrono::file_clock>(std::chrono::system_clock::time_point(
            std::chrono::duration_cast<std::chrono::system_clock::duration>(unix_time)));
        if (current < options.now && options.now - current > options.age) {
          FILE_DISPOSITION_INFO disposition{TRUE};
          if (SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof(disposition))) ++removed;
        }
      }
      CloseHandle(handle);
#else
      const int handle = ::open(entry.path().c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
      if (handle == -1) continue;
      struct stat opened{}, named{};
      if (::flock(handle, LOCK_EX | LOCK_NB) == 0 && ::fstat(handle, &opened) == 0 && S_ISREG(opened.st_mode) &&
          ::lstat(entry.path().c_str(), &named) == 0 && opened.st_dev == named.st_dev && opened.st_ino == named.st_ino) {
        const auto current = std::filesystem::last_write_time(entry.path(), ec);
        if (!ec && current < options.now && options.now - current > options.age && ::unlink(entry.path().c_str()) == 0)
          ++removed;
      }
      ::close(handle);
#endif
    }
    return removed;
  } catch (const std::bad_alloc&) { return error(Errc::resource_exhausted, "am.export.out_of_memory"); }
  catch (const std::exception& exception) { return error(Errc::io_error, "am.export.io_error", exception.what()); }
}
}  // namespace am::storage::fs
