#include "detail.hpp"
#include "am/services/backup/preview.hpp"
#include "../../storage/library/restore_database.hpp"
#include "am/foundation/uuid.hpp"
#include <set>

namespace am::backup {
namespace detail {

Result<Outcome> restore_impl(const Path& root, const Path& destination, const RestoreOptions& options, CheckedBackup* verified, const RestoreReview* review = nullptr) {
  return detail::guard<Outcome>([&] {
    using namespace detail;
    stop(options);
    validate_destination(root,destination,false);
    const bool was_empty_directory = verified ? verified->initial_directory : fs::exists(paths::native(destination));
    if (was_empty_directory && !fs::is_empty(paths::native(destination)))
      throw error(Errc::conflict,"am.backup.target_exists");
    const auto target = fs::absolute(destination);
    auto opening = options.storage; opening.mode = library::Mode::read_write;
    const auto capabilities = opening.capabilities ? *opening.capabilities : library::StorageCapabilities{};
    const auto detected = opening.capabilities ? static_cast<repository::StorageCapabilities>(capabilities)
      : take(repository::detect_storage_capabilities(target.parent_path()));
    if (detected.mode == repository::StorageMode::read_only_default || !capabilities.writable) {
      auto denied = error(Errc::unsupported,"am.library.storage_read_only"); denied.actions = {ErrorAction::open_read_only,ErrorAction::abort}; throw denied;
    }
    take(probe_directory_publication(target.parent_path(),options));
    VerifyOptions checking; static_cast<CommonOptions&>(checking) = options;
    Outcome result;
    CheckedBackup local;
    auto& data=verified?*verified:local;
    if (!verified) result=check_for_restore(root,target,checking,data);
    // A healthy future schema did not qualify for --without-userdata before v2.
    if (data.userdata_error && data.userdata_error->message_id == "am.backup.schema_mismatch") {
      if (options.without_userdata) {
        refuse(result,error(Errc::invalid_argument,"am.backup.userdata_intact"),true);
        return result;
      }
      throw *data.userdata_error;
    }
    const auto& manifest=data.manifest;
    if (verified) {
      result.value = {{"library_id",manifest["library_id"]},{"completeness",manifest["completeness"]},{"failed",manifest["failed"]}};
      if (manifest["completeness"] == "partial") result.status = Status::partial;
      known_damage(result,manifest);
    }
    const auto& damaged = data.damaged;
    const bool no_survivors = data.copy_damage && damaged.size() == manifest["assets"].size();
    if (review) {
      if (manifest_digest(manifest) != review->manifest_digest)
        throw error(Errc::conflict, "am.backup.check_failed");
      Json plan{{"manifest_digest", review->manifest_digest}, {"path", u8(target)}, {"empty_directory", was_empty_directory},
                {"add", manifest["assets"].size() - damaged.size()}, {"damaged", damaged}, {"failed", manifest["failed"]}};
      if (data.userdata_error) plan["userdata_damaged"] = true;
      if (review->approved != plan) {
        result.value = {{"dry_run", true}, {"plan", std::move(plan)}};
        return result;
      }
    }
    if (options.without_userdata && !data.userdata_error) {
      refuse(result,error(Errc::invalid_argument,"am.backup.userdata_intact"),true);
      return result;
    }
    if (data.userdata_error) result.value["userdata_damaged"] = true;
    if (no_survivors || (!damaged.empty() && !options.skip_damaged)) {
      refuse(result,error(Errc::corrupt_data,"am.backup.asset_damaged"));
      result.value["damaged_assets"] = damaged;
      return result;
    }
    if (data.userdata_error) {
      if (!options.without_userdata)
        throw error(Errc::corrupt_data,"am.backup.database_invalid").caused_by(*data.userdata_error);
      result.status = Status::partial;
      result.value["without_userdata"] = true;
      result.diagnostics.push_back(error(Errc::corrupt_data,"am.backup.database_invalid").with_severity(Severity::warning));
    }
    if (!damaged.empty()) { result.status = Status::partial; result.value["skipped_damaged"] = damaged; }
    std::set<std::string> damaged_ids;
    for (const auto& row : damaged) damaged_ids.insert(row["asset_id"].get<std::string>());
    std::size_t restored_count = 0;
    if (manifest["completeness"] == "partial" && !options.allow_partial)
      throw error(Errc::incomplete,"am.backup.partial");
    Temporary temporary{target.parent_path() / (".am-restore-" + Uuid::v4().to_string()),false};
    if (!fs::create_directory(paths::native(temporary.path))) throw error(Errc::conflict,"am.backup.target_exists");
    temporary.owned = true;
    hit(options,Point::restore_temporary_created,temporary.path);
    library::InitOptions init;
    init.config_toml = std::move(data.config);
    take(library::Library::init(temporary.path,init));
    {
      auto library = take(library::Library::open(temporary.path,opening));
      for (const auto& record : manifest["assets"]) {
        stop(options);
        if (options.hooks.on_damage_lookup) options.hooks.on_damage_lookup();
        if (damaged_ids.contains(record["asset_id"].get_ref<const std::string&>())) continue;
        repository::RestoreBackupRequest request;
        request.source = root / from_u8(record["path"].get<std::string>());
        request.asset_id = record["asset_id"].get<std::string>();
        request.revision = record["revision"].get<U64>(); request.size = number(record["size"]);
        request.sha256 = record["sha256"].get<std::string>(); request.manifest_sha256 = record["manifest_sha256"].get<std::string>();
        request.stop = options.stop;
        auto imported = library.assets().restore_backup(request);
        if (!imported) {
          const auto& cause = imported.error();
          // Only a changed or vanished source is backup damage. A failed write
          // to the destination keeps its own message.
          if (cause.code != Errc::conflict && cause.code != Errc::corrupt_data && cause.code != Errc::not_found)
            throw Error(cause).for_asset(request.asset_id);
          throw error(cause.code,"am.backup.check_failed",request.asset_id).for_asset(request.asset_id).caused_by(cause);
        }
        if (record["placement"] == "trash") take(library.assets().trash(imported->ref));
        const auto written = temporary.path / asset_path(request.asset_id,record["placement"].get<std::string>()).lexically_relative("library");
        const auto digest = hash_file(written,options);
        if (digest.size != request.size || digest.sha256 != request.sha256) throw error(Errc::io_error,"am.backup.check_failed",request.asset_id).for_asset(request.asset_id);
        ++restored_count;
        if (options.hooks.progress) options.hooks.progress("restore", restored_count, manifest["assets"].size());
        hit(options,Point::restore_asset,temporary.path);
      }
    } // Close every database connection before restoring userdata through SQLite.
    stop(options);
    if (!options.without_userdata) {
      library::DatabaseCopyOptions copying; copying.stop = options.stop;
      std::optional<Error> dictionary_warning;
      take(library::restore_database(data.database,temporary.path / ".am/userdata.sqlite",copying,dictionary_warning));
      if (dictionary_warning) result.diagnostics.push_back(std::move(*dictionary_warning));
    } // Otherwise keep the empty schema created by Library::init.
    {
      auto catalog = take(catalog::Catalog::open(temporary.path,opening));
      const auto rebuilt = take(catalog.indexer().rebuild());
      if (!rebuilt.skipped.empty() || take(catalog.indexer().rebuild_required()))
        throw error(Errc::corrupt_data,"am.backup.check_failed","Restored index rebuild");
    }
    hit(options,Point::restore_before_publish,temporary.path);
    if (was_empty_directory) take(storage::fs::remove_empty_directory(target));
    bool durable;
    try {
      if (options.hooks.before_restore_rename) take(options.hooks.before_restore_rename());
      stop(options);
      durable = publication(storage::fs::publish_no_replace(temporary.path,target)).durable;
    } catch (...) {
      if (was_empty_directory) {
        std::error_code ignored;
        fs::create_directory(paths::native(target),ignored);
      }
      throw;
    }
    temporary.owned = false;
    if (!durable) result.diagnostics.push_back(storage::fs::publish_not_durable_warning(target));
    if (options.hooks.point) take(options.hooks.point(Point::restore_after_publish,target,0));
    result.value["path"] = u8(target); result.value["restored"] = restored_count;
    return result;
  });
}
Result<Outcome> restore_checked(const Path& root, const Path& destination, const RestoreOptions& options, CheckedBackup& data) {
  return restore_impl(root,destination,options,&data);
}
} // namespace detail
Result<Outcome> restore(const std::filesystem::path& root, const std::filesystem::path& destination, const RestoreOptions& options) {
  return detail::restore_impl(root,destination,options,nullptr);
}
Result<Outcome> restore_reviewed(const std::filesystem::path& root, const std::filesystem::path& destination,
                                  const RestoreOptions& options, const RestoreReview& review) {
  return detail::restore_impl(root, destination, options, nullptr, &review);
}
} // namespace am::backup
