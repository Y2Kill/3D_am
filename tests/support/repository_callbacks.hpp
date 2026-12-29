#pragma once

#include <stdexcept>
#include "am/storage/library/library.hpp"

namespace am::test {
// Install callbacks on the real owner's repository during quiescent test setup.
// The repository, its journal, write lock and backup gate stay in place.
class ScopedRepositoryCallbacks {
  std::optional<library::Library> owned_;
  repository::RepositoryOptions callbacks_;
  repository::AssetRepository& repo_;

  static library::Library open(const std::filesystem::path& root, const repository::RepositoryOptions& setup) {
    library::OpenOptions options;
    options.mode = setup.mode;
    options.sqlite_busy_wait = setup.sqlite_busy_wait;
    options.application_version = setup.application_version;
    if (setup.capabilities)
      static_cast<repository::StorageCapabilities&>(options.capabilities.emplace()) = *setup.capabilities;
    auto result = library::Library::open(root,options);
    if (!result) throw std::runtime_error(to_log_string(result.error()));
    return std::move(result).value();
  }
 public:
  ScopedRepositoryCallbacks(library::Library& library, repository::RepositoryOptions setup)
    : callbacks_(std::move(setup)), repo_(library.assets()) { repo_.swap_test_callbacks(callbacks_); }
  ScopedRepositoryCallbacks(const std::filesystem::path& root, repository::RepositoryOptions setup)
    : owned_(open(root,setup)), callbacks_(std::move(setup)), repo_(owned_->assets()) { repo_.swap_test_callbacks(callbacks_); }
  ScopedRepositoryCallbacks(const ScopedRepositoryCallbacks&) = delete;
  ScopedRepositoryCallbacks& operator=(const ScopedRepositoryCallbacks&) = delete;
  ~ScopedRepositoryCallbacks() { repo_.swap_test_callbacks(callbacks_); }
  repository::AssetRepository& assets() const { return repo_; }
};
}  // namespace am::test
