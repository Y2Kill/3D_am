#pragma once
#include "am/storage/library/backup.hpp"

namespace am::library {
// Full restore can report a deferred dictionary conversion without treating
// an intact, successfully copied database as a failed restore.
Result<void> restore_database(const std::filesystem::path& source, const std::filesystem::path& destination,
                              const DatabaseCopyOptions& options, std::optional<Error>& warning);
}  // namespace am::library
