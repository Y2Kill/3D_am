#pragma once

#include "am/services/backup/backup.hpp"
#include <map>

namespace am::backup {
struct Estimate {
  std::uint64_t needed = 0, available = 0;
};
// Index-based hint only. Creation measures the actual snapshot again.
Result<Estimate> estimate(const std::filesystem::path& root, const std::filesystem::path& destination,
                          const BackupOptions& = {});
// The GUI keeps this receipt between verification, dry run and application.
// Copy IDs are allocated once per review so dependent user-data keys are stable.
struct RestoreReview {
  std::string manifest_digest;
  std::map<std::string, std::string> conflicts, copies;
  Json approved;
};
Result<Json> inspect_copy(const std::filesystem::path&, const CommonOptions& = {});
Result<Outcome> verify_for_review(const std::filesystem::path&, const VerifyOptions&);
Result<Outcome> restore_reviewed(const std::filesystem::path&, const std::filesystem::path&,
                                  const RestoreOptions&, const RestoreReview&);
Result<Outcome> restore_reviewed(const std::filesystem::path&, catalog::Catalog&,
                                  const RestoreAssetsOptions&, RestoreReview&);
}  // namespace am::backup
