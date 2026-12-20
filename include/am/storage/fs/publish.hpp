#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>

#include "am/foundation/result.hpp"

namespace am::storage::fs {
// Directory-only removal never consumes a regular file at a raced name.
Result<void> remove_empty_directory(const std::filesystem::path&);
Result<void> sync_directory(const std::filesystem::path&);
struct Published {
  // False when the rename succeeded but flushing the destination directory did
  // not: the published bytes are complete, only the directory entry's durability
  // is unconfirmed. Callers report success with am.storage.publish_not_durable (T-054).
  bool durable = true;
  std::optional<Error> cleanup_warning = {};
};
struct PublishOptions {
  // Request-local test injection: replaces the post-rename directory flush.
  // Empty in normal operation; not configuration or plugin API.
  std::function<Result<void>()> directory_sync;
  // Exercises link-based publication and supplies the temporary-name removal.
  std::function<Result<void>(const std::filesystem::path&)> unlink_after_link = {};
};
// The source and target must be on the same filesystem. Never replaces any
// existing directory entry; POSIX also flushes the destination directory.
Result<Published> publish_no_replace(const std::filesystem::path& temporary, const std::filesystem::path& target,
                                     const PublishOptions& options = {});
// The warning callers attach when Published::durable is false.
Error publish_not_durable_warning(const std::filesystem::path& target);
struct OrphanOptions {
  std::chrono::seconds age{24 * 60 * 60};  // hypothesis, T-033
  std::filesystem::file_time_type now = std::filesystem::file_time_type::clock::now();
};
Result<std::size_t> cleanup_export_orphans(const std::filesystem::path&, const OrphanOptions& = {});
}  // namespace am::storage::fs
