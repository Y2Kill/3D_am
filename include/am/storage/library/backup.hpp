#pragma once
#include <filesystem>
#include <functional>
#include <stop_token>
#include "am/storage/library/library.hpp"

namespace am::library {
struct DatabaseCopyOptions {
  int pages_per_step = 32; // hypothesis: cancellation and fault-injection granularity
  std::stop_token stop;
  // Internal request-local tests/fault injection, never a plugin extension point.
  std::function<Result<void>(int remaining, int total)> after_step;
};
struct UserdataInfo {
  int schema_version = 0;
  std::uint64_t page_count = 0, page_size = 0;
};
// Reads the existing connection, including committed WAL pages. Does not checkpoint it.
Result<UserdataInfo> inspect_userdata(sqlite3*, std::optional<int> expected_version = {});
// A closed backup snapshot: inspect only the recorded main file, ignoring any
// unlisted WAL/journal sidecars. Does not create SQLite working files.
Result<UserdataInfo> inspect_userdata(const std::filesystem::path&, std::optional<int> expected_version = {});
// The destination must not exist. SQLite writes the copy; no filesystem copying.
Result<void> backup_database(sqlite3* source, const std::filesystem::path& destination,
                             const DatabaseCopyOptions& = {});
// Explicit replacement of a private, initialized database using SQLite's backup API.
// Callers must close every destination connection first; source is a closed
// backup snapshot opened immutable/read-only, never supplemented by sidecars.
Result<void> restore_database(const std::filesystem::path& source, const std::filesystem::path& destination,
                              const DatabaseCopyOptions& = {});
// An active temporary backup directory must not be removed by another backup's
// orphan collector. Release the lease before publishing on Windows. No sidecar.
Result<std::shared_ptr<void>> lease_backup_directory(const std::filesystem::path&, bool for_cleanup = false);
} // namespace am::library
