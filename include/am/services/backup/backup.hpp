#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include <stop_token>
#include "am/storage/library/library.hpp"
#include "am/storage/repository/repository.hpp"
#include "am/storage/asset_zip/sink.hpp"

namespace am::catalog { class Catalog; }
namespace am::jobs { class HandlerRegistry; class ResourceManager; }
namespace am::backup {
using Json = nlohmann::ordered_json;
enum class Level { copied, structure, content, trial };
enum class Status { success, check_failed, partial, invalid_arguments, refused };
enum class Point {
  temporary_created, zip_block, userdata_step, manifest_written, before_publish, after_publish,
  restore_temporary_created, restore_asset, restore_before_publish, restore_after_publish,
  epoch_opened, epoch_released
};
std::string_view point_name(Point) noexcept;
std::string_view level_name(Level) noexcept;
struct Hooks {
  std::function<void()> on_damage_lookup;
  std::function<Result<void>(const std::filesystem::path&)> before_directory_sync;
  std::function<Result<void>()> before_restore_rename;
  // Internal request-local tests/fault injection, not CLI/plugin extension points.
  std::function<Result<void>(Point, const std::filesystem::path&, std::uint64_t)> point;
  std::function<Result<std::shared_ptr<asset_zip::RandomAccessSink>>(const std::filesystem::path&)> create_sink;
  std::function<std::uint64_t(const std::filesystem::path&)> available_space;
  std::optional<std::uint64_t> max_file_size;
  std::function<void(const std::filesystem::path&, bool writable)> on_open;
  std::function<void(const std::filesystem::path&)> on_hash; // Internal digest-pass counter.
  std::function<void(const std::filesystem::path&)> on_walk; // Internal directory-walk counter (T-055).
  std::function<Result<bool>()> identity_follows_name; // Replaces the epoch identity probe (T-054).
  std::function<void(std::string_view stage, std::uint64_t done, std::uint64_t total)> progress;
  std::function<void(std::string_view)> stage; // Internal stage marker for memory profiling (T-056).
  std::function<std::chrono::system_clock::time_point()> clock;
  std::chrono::seconds orphan_age{24 * 60 * 60}; // hypothesis, T-038
};
struct CommonOptions {
  std::string application_version = "unknown";
  // Request-local capabilities for tests; empty uses the unchanged product policy.
  library::OpenOptions storage;
  std::stop_token stop;
  Hooks hooks;
  std::size_t max_manifest_bytes = 64 * 1024 * 1024; // hypothesis, T-038
};
struct BackupOptions : CommonOptions {
  bool include_trash = true, verify_source = false;
  std::size_t max_epoch_sources = repository::backup_epoch_source_limit_hypothesis;
  // Internal request-local job context, not plugin/CLI injection points.
  std::optional<std::string> job_id;
  bool scheduled = false, enqueue_only = false;
  std::function<Result<void>(const Json&)> checkpoint;
};
struct VerifyOptions : CommonOptions {
  Level level = Level::content;
  std::filesystem::path work;
};
// Advisory only. A matching sibling does not identify the original target or owner.
struct RestoreNotice {
  std::filesystem::path path;
  std::string modified_utc;
};
std::vector<RestoreNotice> possible_restore_folders(const std::filesystem::path& destination,
                                                   std::stop_token stop = {}) noexcept;
struct RestoreOptions : CommonOptions {
  bool allow_partial = false;
  bool skip_damaged = false;
  bool without_userdata = false;
};
struct RestoreAssetsOptions : CommonOptions {
  std::vector<std::string> asset_ids;
  bool all = false, yes = false, with_userdata = false, allow_other_library = false, dry_run = false;
  std::string on_conflict; // empty, skip, replace, copy
};
struct RestoreUserdataOptions : CommonOptions {
  std::vector<std::string> tables;
  bool yes = false, allow_other_library = false, dry_run = false;
  std::string on_conflict; // empty, keep, backup
  // Internal request-local fault injection; no CLI/plugin access.
  std::function<Result<void>(std::string_view, std::size_t)> after_row;
};
struct Outcome {
  Json value = Json::object();
  Status status = Status::success;
  std::vector<Error> diagnostics;
};
// Uses an empty private directory on the destination filesystem and removes it
// immediately. Shared by backup/restore preflight and capability-based tests.
Result<void> probe_directory_publication(const std::filesystem::path& directory, const CommonOptions& = {});
Result<Outcome> create(const std::filesystem::path& library, const std::filesystem::path& destination,
                       const BackupOptions& = {});
// The caller already owns the library; used by jobs sharing its repository.
Result<Outcome> create(catalog::Catalog&, const std::filesystem::path& destination, const BackupOptions& = {});
Result<Outcome> verify(const std::filesystem::path& backup, const VerifyOptions& = {});
Result<Outcome> restore(const std::filesystem::path& backup, const std::filesystem::path& destination,
                        const RestoreOptions& = {});
Result<Outcome> restore_assets(const std::filesystem::path& backup, catalog::Catalog&, const RestoreAssetsOptions&);
Result<Outcome> restore_assets(const std::filesystem::path& backup, const std::filesystem::path& library,
                               const RestoreAssetsOptions&);
Result<Outcome> restore_userdata(const std::filesystem::path& backup, catalog::Catalog&, const RestoreUserdataOptions&);
Result<Outcome> restore_userdata(const std::filesystem::path& backup, const std::filesystem::path& library,
                                 const RestoreUserdataOptions& = {});
Result<Outcome> set_schedule(const std::filesystem::path& library, const std::filesystem::path& destination,
                             std::string_view every, const BackupOptions& = {});
Result<Outcome> show_schedule(const std::filesystem::path& library, const CommonOptions& = {});
Result<Outcome> clear_schedule(const std::filesystem::path& library, const CommonOptions& = {});
Result<void> register_backup_jobs(jobs::HandlerRegistry&, catalog::Catalog&, jobs::ResourceManager&,
                                   const BackupOptions& = {});
// Single normative source is schemas/backup.v1.schema.json, embedded at build time.
std::string_view schema_text() noexcept;
Result<Json> parse_manifest(std::string_view, std::size_t max_bytes = 64 * 1024 * 1024);
} // namespace am::backup
