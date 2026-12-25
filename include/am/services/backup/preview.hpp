#pragma once

#include "am/services/backup/backup.hpp"

namespace am::backup {
struct Estimate {
  std::uint64_t needed = 0, available = 0;
};
// Index-based hint only. Creation measures the actual snapshot again.
Result<Estimate> estimate(const std::filesystem::path& root, const std::filesystem::path& destination,
                          const BackupOptions& = {});
}  // namespace am::backup
