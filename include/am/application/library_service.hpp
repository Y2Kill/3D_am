#pragma once
#include <stop_token>
#include <functional>
#include "am/application/asset_service.hpp"
#include "am/storage/db/operation_log.hpp"
#include "am/services/backup/backup.hpp"
#include "am/contracts/command.hpp"
namespace am::application {
struct LibraryLogOutcome {
  std::string json;
  std::vector<db::LogEntry> entries;
  std::vector<Error> diagnostics;
};
Result<LibraryLogOutcome> library_log(const std::filesystem::path&, const db::LogQuery& = {});
Result<AssetOutcome> rename_library(const std::filesystem::path&, const std::string& name,
                                    std::string_view expected = {}, library::OpenOptions = {},
                                    std::function<Result<void>()> before_replace = {});
Result<AssetOutcome> init_library(const std::filesystem::path&, const std::string& name = {});
Result<AssetOutcome> backup_library(const std::filesystem::path&, const std::filesystem::path&, const backup::BackupOptions& = {});
Result<AssetOutcome> verify_backup(const std::filesystem::path&, const backup::VerifyOptions& = {});
Result<AssetOutcome> restore_backup(const std::filesystem::path&, const std::filesystem::path&, const backup::RestoreOptions& = {});
Result<AssetOutcome> restore_backup_assets(const std::filesystem::path&, const std::filesystem::path&, const backup::RestoreAssetsOptions&);
Result<AssetOutcome> restore_backup_userdata(const std::filesystem::path&, const std::filesystem::path&, const backup::RestoreUserdataOptions& = {});
Result<void> register_backup_commands(contracts::ICommandSink&, const backup::CommonOptions& = {});
// A GUI opening can retain this idle reader while its independent workers connect.
Result<AssetOutcome> inspect_library(const std::filesystem::path&,
                                     std::shared_ptr<library::Library>* keep_open = nullptr,
                                     bool* check_session = nullptr);
// Open the inspected library through ordinary recovery. Progress is for a
// fallback rebuild only. The optional observer runs inside the sync transaction.
Result<void> reconcile_library(const std::filesystem::path&, std::string_view expected_id, std::stop_token,
                               std::function<void(std::size_t, std::size_t)> progress,
                               std::function<Result<void>(std::size_t)> after_sync_change = {});
Result<AssetOutcome> rebuild_library(const std::filesystem::path&, std::string_view expected_id = {},
                                     std::stop_token stop = {},
                                     std::function<void(std::size_t, std::size_t)> progress = {});
Result<AssetOutcome> list_library(const std::filesystem::path&, bool include_trash = false);
Result<AssetOutcome> sync_library(const std::filesystem::path&, bool full = false);
Result<AssetOutcome> copy_library(const std::filesystem::path&, const std::string& asset_id, bool verbose = false);
Result<AssetOutcome> verify_library(const std::filesystem::path&, bool full = false, bool include_trash = true, bool verbose = false);
Result<AssetOutcome> trash_library(const std::filesystem::path&, const std::vector<std::string>& asset_ids);
Result<AssetOutcome> restore_library(const std::filesystem::path&, const std::vector<std::string>& asset_ids);
Result<AssetOutcome> purge_library(const std::filesystem::path&, const std::vector<std::string>& asset_ids, bool all, bool confirmed);
Result<AssetOutcome> add_ready_library(const std::filesystem::path&, const std::vector<std::filesystem::path>& sources,
                                     const std::optional<std::string>& replace_expected = {}, bool verbose = false);
}  // namespace am::application
