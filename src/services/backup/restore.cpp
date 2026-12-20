#include "detail.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>

namespace am::backup {
namespace detail {
Json damaged_assets(const Path& root, const Json& manifest, const CommonOptions& options) {
  Json damaged = Json::array();
  for (const auto& record : manifest["assets"]) {
    stop(options);
    repository::ContainerVerifyOptions settings; settings.level = repository::VerifyLevel::quick;
    const auto checked = repository::verify_container(root / from_u8(record["path"].get<std::string>()),settings);
    if (!checked && checked.error().code != Errc::corrupt_data && checked.error().code != Errc::unsupported)
      throw checked.error();
    if (!checked || checked->v1 != repository::CheckStatus::passed ||
        (checked->v2 != repository::CheckStatus::passed && checked->v2 != repository::CheckStatus::not_applicable_newer_minor) ||
        checked->v3 == repository::CheckStatus::failed || checked->error)
      damaged.push_back({{"asset_id",record["asset_id"]},{"message_id","am.backup.asset_damaged"}});
  }
  return damaged;
}
Result<Outcome> restore_impl(const Path& root, const Path& destination, const RestoreOptions& options, const Json* verified) {
  return detail::guard<Outcome>([&] {
    using namespace detail;
    stop(options);
    validate_destination(root,destination,false);
    if (fs::exists(paths::native(destination)) && !fs::is_empty(paths::native(destination)))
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
    if (!verified) result = take(verify(root,checking));
    if (result.status == Status::check_failed) throw error(Errc::corrupt_data,"am.backup.check_failed");
    const auto manifest = verified ? *verified : load_manifest(root,options);
    if (verified) {
      result.value = {{"library_id",manifest["library_id"]},{"completeness",manifest["completeness"]},{"failed",manifest["failed"]}};
      if (manifest["completeness"] == "partial") result.status = Status::partial;
      known_damage(result,manifest);
    }
    const auto damaged = damaged_assets(root,manifest,options);
    if (!damaged.empty() && !options.skip_damaged) {
      refuse(result,error(Errc::corrupt_data,"am.backup.asset_damaged"));
      result.value["damaged_assets"] = damaged;
      return result;
    }
    if (!damaged.empty()) { result.status = Status::partial; result.value["skipped_damaged"] = damaged; }
    std::size_t restored_count = 0;
    if (manifest["completeness"] == "partial" && !options.allow_partial)
      throw error(Errc::incomplete,"am.backup.partial");
    Temporary temporary{target.parent_path() / (".am-restore-" + Uuid::v4().to_string()),false};
    if (!fs::create_directory(paths::native(temporary.path))) throw error(Errc::conflict,"am.backup.target_exists");
    temporary.owned = true;
    hit(options,Point::restore_temporary_created,temporary.path);
    library::InitOptions init;
    init.config_toml = read_text(root / "library/am-library.toml",std::numeric_limits<std::size_t>::max(),options);
    take(library::Library::init(temporary.path,init));
    {
      auto library = take(library::Library::open(temporary.path,opening));
      for (const auto& record : manifest["assets"]) {
        stop(options);
        if (std::any_of(damaged.begin(),damaged.end(),[&](const auto& row) { if(options.hooks.on_damage_lookup) options.hooks.on_damage_lookup(); return row["asset_id"] == record["asset_id"]; })) continue;
        repository::RestoreBackupRequest request;
        request.source = root / from_u8(record["path"].get<std::string>());
        request.asset_id = record["asset_id"].get<std::string>();
        request.revision = record["revision"].get<U64>(); request.size = number(record["size"]);
        request.sha256 = record["sha256"].get<std::string>(); request.manifest_sha256 = record["manifest_sha256"].get<std::string>();
        request.stop = options.stop;
        const auto imported = take(library.assets().restore_backup(request));
        if (record["placement"] == "trash") take(library.assets().trash(imported.ref));
        const auto written = temporary.path / asset_path(request.asset_id,record["placement"].get<std::string>()).lexically_relative("library");
        const auto digest = hash_file(written,options);
        if (digest.size != request.size || digest.sha256 != request.sha256) throw error(Errc::io_error,"am.backup.check_failed");
        ++restored_count;
        hit(options,Point::restore_asset,temporary.path);
      }
    } // Close every database connection before restoring userdata through SQLite.
    library::DatabaseCopyOptions copying; copying.stop = options.stop;
    take(library::restore_database(root / "library/.am/userdata.sqlite",temporary.path / ".am/userdata.sqlite",copying));
    {
      auto catalog = take(catalog::Catalog::open(temporary.path,opening));
      const auto rebuilt = take(catalog.indexer().rebuild());
      if (!rebuilt.skipped.empty() || take(catalog.indexer().rebuild_required()))
        throw error(Errc::corrupt_data,"am.backup.check_failed","Restored index rebuild");
    }
    hit(options,Point::restore_before_publish,temporary.path);
    if (fs::exists(paths::native(target))) {
      if (!fs::is_empty(paths::native(target)) || !fs::remove(paths::native(target)))
        throw error(Errc::conflict,"am.backup.target_exists");
    }
    const auto durable = publication(storage::fs::publish_no_replace(temporary.path,target)).durable;
    temporary.owned = false;
    if (!durable) result.diagnostics.push_back(storage::fs::publish_not_durable_warning(target));
    if (options.hooks.point) take(options.hooks.point(Point::restore_after_publish,target,0));
    result.value["path"] = u8(target); result.value["restored"] = restored_count;
    return result;
  });
}
Result<Outcome> restore_checked(const Path& root, const Path& destination, const RestoreOptions& options, const Json& manifest) {
  return restore_impl(root,destination,options,&manifest);
}
} // namespace detail
Result<Outcome> restore(const std::filesystem::path& root, const std::filesystem::path& destination, const RestoreOptions& options) {
  return detail::restore_impl(root,destination,options,nullptr);
}
} // namespace am::backup
