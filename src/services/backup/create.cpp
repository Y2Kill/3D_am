#include "detail.hpp"
#include "am/services/backup/preview.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <tuple>

namespace am::backup {
namespace {
using namespace detail;
void flush_stage(const Path& stage, const BackupOptions& options) {
#ifdef _WIN32
  if (!options.hooks.before_directory_sync) return;
#endif
  // A reversed preorder visits each child before its parent.
  std::vector<Path> directories{stage.parent_path(),stage};
  for (const auto& entry : fs::recursive_directory_iterator(paths::native(stage))) {
    stop(options);
    if (entry.is_directory()) directories.push_back(stage / entry.path().lexically_relative(paths::native(stage)));
  }
  for (auto it=directories.rbegin();it!=directories.rend();++it) {
    stop(options);
    if (options.hooks.before_directory_sync) take(options.hooks.before_directory_sync(*it));
    take(storage::fs::sync_directory(*it));
  }
}
void add_size(U64& total, U64 bytes, U64 maximum) {
  if (bytes > maximum || bytes > std::numeric_limits<U64>::max() - total)
    throw error(Errc::insufficient_space, "am.backup.insufficient_space");
  total += bytes;
}
void source_check(Json& record, const repository::AssetSnapshot& snapshot, const BackupOptions& options) {
  record["source_check"] = "not_checked";
  if (!options.verify_source) return;
  const auto checked = take(repository::verify_snapshot(snapshot, {}, options.stop));
  if (checked.error && (checked.error->code == Errc::cancelled || checked.error->code == Errc::resource_exhausted)) throw *checked.error;
  const bool failed = checked.v1 == repository::CheckStatus::failed || checked.v2 == repository::CheckStatus::failed ||
    checked.v3 == repository::CheckStatus::failed || (checked.error && checked.error->code != Errc::unsupported) ||
    std::any_of(checked.v4.begin(), checked.v4.end(), [](const auto& item) { return item.status == repository::StreamStatus::failed; });
  const bool partial = checked.format_support == repository::FormatSupport::newer_minor || checked.v3 != repository::CheckStatus::passed ||
    checked.container_verification == repository::ContainerVerification::partial;
  record["source_check"] = failed ? "failed" : partial ? "partial" : "passed";
  if (failed || partial) record["source_check_code"] = std::string(errc_name(
      checked.error ? checked.error->code : failed ? Errc::corrupt_data : Errc::unsupported));
}
} // namespace
Result<Estimate> estimate(const std::filesystem::path& root, const std::filesystem::path& destination,
                          const BackupOptions& options) {
  return detail::guard<Estimate>([&] {
    using namespace detail;
    validate_destination(root, destination, true);
    take(probe_directory_publication(destination, options));
    auto opening = options.storage;
    opening.mode = library::Mode::read_only;
    auto source = take(library::Library::open(root, opening));
    auto* index = source.database(library::DatabaseKind::index);
    if (!index) throw error(Errc::unsupported, "am.backup.index_unavailable_walk");
    auto connection = db::Connection::borrow(index);
    auto query = take(connection.prepare("SELECT COALESCE(SUM(CAST(zip_size AS INTEGER)),0), "
                                 "COALESCE(MAX(CAST(zip_size AS INTEGER)),0) FROM assets "
                                 "WHERE health != 'missing' AND (in_trash=0 OR ?1)"));
    take(query.bind(1, std::int64_t(options.include_trash)));
    if (take(query.step()) != db::Step::row) throw error(Errc::io_error, "am.backup.database_error");
    const auto maximum = options.hooks.max_file_size.value_or(take(repository::detect_storage_capabilities(destination)).max_file_size);
    if (static_cast<U64>(query.integer(1)) > maximum)
      throw error(Errc::insufficient_space, "am.backup.insufficient_space");
    Estimate result;
    result.needed = static_cast<U64>(query.integer(0));
    const auto data = take(library::inspect_userdata(source.database(library::DatabaseKind::userdata)));
    add_size(result.needed, data.page_count * data.page_size, maximum);
    add_size(result.needed, fs::file_size(paths::native(root / "am-library.toml")), maximum);
    result.available = options.hooks.available_space ? options.hooks.available_space(destination)
                                                    : fs::space(paths::native(destination)).available;
    return result;
  });
}
Result<Outcome> create(catalog::Catalog& catalog, const std::filesystem::path& destination, const BackupOptions& options) {
  return detail::guard<Outcome>([&] {
    using namespace detail;
    const auto& root=catalog.library().root();
    stop(options);
    validate_destination(root, destination, true);
    take(probe_directory_publication(destination,options));
    const auto config = read_text(root / "am-library.toml", std::numeric_limits<std::size_t>::max(), options);
    const auto parsed_config = take(library::Library::parse_config(config));
    if (parsed_config.library_id != catalog.library().config().library_id)
      throw error(Errc::conflict, "am.backup.check_failed");
    const auto userdata = take(library::inspect_userdata(catalog.library().database(library::DatabaseKind::userdata)));
    std::vector<Error> foreign;
    const auto caps = take(repository::detect_storage_capabilities(destination));
    const auto maximum = options.hooks.max_file_size.value_or(caps.max_file_size);
    U64 needed = 0;
    add_size(needed, static_cast<U64>(config.size()), maximum);
    if (userdata.page_size && userdata.page_count > std::numeric_limits<U64>::max() / userdata.page_size)
      throw error(Errc::insufficient_space, "am.backup.insufficient_space");
    add_size(needed, userdata.page_count * userdata.page_size, maximum);
    auto cleaned = clean_orphans(destination, options);
    if(options.job_id) {
      const auto id=Uuid::parse_canonical(*options.job_id);
      if(!id||id->version()!=4)throw error(Errc::invalid_argument,"am.backup.checkpoint_invalid");
    }
    Temporary temporary{fs::absolute(destination) / (".am-backup-" + options.job_id.value_or(Uuid::v4().to_string()) + ".partial"),false};
    if(options.job_id&&fs::exists(paths::native(temporary.path))) {
      // Only this job's private stage is eligible for immediate recovery. The
      // lease proves it is not still in use; other orphans retain T-038's age.
      auto abandoned=take(library::lease_backup_directory(temporary.path,true));
      fs::remove_all(paths::native(temporary.path));abandoned.reset();++cleaned;
    }
    if (!fs::create_directory(paths::native(temporary.path))) throw error(Errc::conflict, "am.backup.target_exists");
    temporary.owned = true; // A colliding pre-existing directory never belongs to this request.
    auto lease = take(library::lease_backup_directory(temporary.path));
    hit(options, Point::temporary_created, temporary.path);
    fs::create_directories(paths::native(temporary.path / "library/.am"));
    if(options.hooks.progress)options.hooks.progress("epoch",0,0);
    repository::BackupEpochOptions capture;capture.stop=options.stop;capture.include_trash=options.include_trash;capture.max_sources=options.max_epoch_sources;
    capture.identity_follows_name=options.hooks.identity_follows_name;
    auto epoch=take(catalog.library().assets().begin_backup_epoch(capture));
    hit(options,Point::epoch_opened,temporary.path);
    U64 zip_total=0;
    for(const auto& source:epoch.sources()) {
      if(source.source){add_size(needed,source.source->size(),maximum);zip_total+=source.source->size();}
      else if(epoch.fallback()) {
        const auto path=root/(source.placement=="assets"?Path("assets")/source.ref.asset_id.substr(34):Path("trash"))/(source.ref.asset_id+".zip");
        if(safe_regular(path)){const auto size=fs::file_size(paths::native(path));add_size(needed,size,maximum);zip_total+=size;}
      }
    }
    const auto available=options.hooks.available_space?options.hooks.available_space(destination):fs::space(paths::native(destination)).available;
    if(available<needed)throw error(Errc::insufficient_space,"am.backup.insufficient_space");
    for(const auto& path:epoch.foreign_files())foreign.push_back(error(Errc::unsupported,"am.backup.foreign_file",u8(path)).with_severity(Severity::warning));
    // T-054: where retained descriptors cannot prove identity (WSL drvfs), commits
    // wait for the whole copy; say so instead of failing on a concurrent commit.
    if(epoch.fallback_reason()==repository::BackupEpochFallback::identity_follows_name)
      foreign.push_back(error(Errc::unsupported,"am.backup.owner_lock_mode").with_severity(Severity::warning));
    else if(epoch.fallback())foreign.push_back(error(Errc::unsupported,"am.backup.epoch_unavailable").with_severity(Severity::info));
    if(options.hooks.progress)options.hooks.progress("userdata",0,0);
    library::DatabaseCopyOptions copy;copy.stop=options.stop;
    copy.after_step=[&](int remaining,int total)->Result<void>{return guard<void>([&]{hit(options,Point::userdata_step,temporary.path,static_cast<U64>(total-remaining));});};
    const auto database=temporary.path/"library/.am/userdata.sqlite";
    take(library::backup_database_epoch(catalog.library().database(library::DatabaseKind::userdata),database,copy));
    if(!epoch.fallback()){epoch.release();hit(options,Point::epoch_released,temporary.path);}
    BackupOptions fixed = options;
    const auto now = options.hooks.clock ? options.hooks.clock() : std::chrono::system_clock::now();
    fixed.hooks.clock = [now] { return now; };
    Json manifest{{"format","am-backup"},{"version",1},{"library_id",parsed_config.library_id},
      {"created_at",timestamp(fixed)},{"application_version",options.application_version},{"mode","full"},
      {"trash_included",options.include_trash},{"completeness","complete"},{"failed",Json::array()},{"assets",Json::array()}};
    std::size_t processed=0;
    U64 completed_bytes=0;
    auto streaming=options;
    if(options.hooks.progress)streaming.hooks.progress=[&](std::string_view stage,U64 done,U64 total) {
      if(stage=="copy_bytes")options.hooks.progress(stage,completed_bytes+done,zip_total);
      else options.hooks.progress(stage,done,total);
    };
    for (const auto& entry : epoch.sources()) {
      stop(options);
      if(options.hooks.progress)options.hooks.progress("copy",processed,epoch.sources().size());
      const auto& id=entry.ref.asset_id;
      const auto target = temporary.path / asset_path(id, entry.placement);
      bool source_failed = false;
      const auto original=root/(entry.placement=="assets"?Path("assets")/id.substr(34):Path("trash"))/(id+".zip");
      auto snapshot=epoch.fallback()?
        (safe_regular(original)?catalog.library().assets().snapshot(entry.ref,true):Result<repository::AssetSnapshot>(error(Errc::io_error,"am.backup.path_invalid",u8(original)))):
        catalog.library().assets().snapshot(entry);
      std::optional<Error> failure;
      if (!snapshot) failure = snapshot.error();
      else {
        fs::create_directories(paths::native(target.parent_path()));
        try {
          Json record{{"asset_id",id},{"placement",entry.placement},{"path",u8(asset_path(id,entry.placement))},
            {"revision",snapshot->revision()},{"manifest_sha256",snapshot->base().manifest_sha256}};
          source_check(record, *snapshot, options);
          const auto copied = copy_source(snapshot->archive().source(), target, streaming, &source_failed);
          if(!epoch.fallback()) {
            const auto checked=entry.check_identity();
            if(!checked){source_failed=true;throw checked.error();}
          }
          record["size"] = std::to_string(copied.size); record["sha256"] = copied.sha256;
          manifest["assets"].push_back(std::move(record));
        } catch (const Error& value) {
          if (!source_failed || value.code == Errc::cancelled) throw;
          failure = value;
          std::error_code ignored; fs::remove(paths::native(target),ignored);
        }
      }
      if (failure) {
        if (failure->code == Errc::cancelled || failure->code == Errc::resource_exhausted) throw *failure;
        manifest["failed"].push_back({{"asset_id",id},{"placement",entry.placement},{"code",failure->message_id=="am.backup.source_changed"?failure->message_id:std::string(errc_name(failure->code))}});
      }
      ++processed;
      if(entry.source)completed_bytes+=entry.source->size();
      else if(snapshot)completed_bytes+=snapshot->archive().source()->size();
    }
    write_text(temporary.path / "library/am-library.toml", config, options);
    const auto config_digest = hash_file(temporary.path / "library/am-library.toml",options);
    manifest["config"] = {{"path","library/am-library.toml"},{"size",std::to_string(config_digest.size)},{"sha256",config_digest.sha256}};
    const auto info = take(library::inspect_userdata(database,userdata.schema_version));
    const auto database_digest = hash_file(database,options);
    manifest["userdata"] = {{"path","library/.am/userdata.sqlite"},{"schema_version",info.schema_version},
      {"size",std::to_string(database_digest.size)},{"sha256",database_digest.sha256}};
    if (!manifest["failed"].empty()) { manifest["completeness"] = "partial"; manifest["reason"] = "unreadable_assets"; }
    take(parse_manifest(manifest.dump(),options.max_manifest_bytes));
    write_text(temporary.path / "backup-manifest.json",manifest.dump(2) + "\n",options);
    hit(options,Point::manifest_written,temporary.path);
    VerifyOptions checking; static_cast<CommonOptions&>(checking) = options;
    if(options.hooks.progress)options.hooks.progress("verify",0,needed);
    auto result = take(verify(temporary.path,checking));
    result.diagnostics.insert(result.diagnostics.end(),foreign.begin(),foreign.end());
    if (result.status == Status::check_failed) throw error(Errc::io_error,"am.backup.check_failed");
    hit(options,Point::before_publish,temporary.path);
    if(options.hooks.progress)options.hooks.progress("publish",needed,needed);
    fs::last_write_time(paths::native(temporary.path),fs::file_time_type::clock::now());
    flush_stage(temporary.path,options);
    lease.reset();
    const auto name = "am-backup-" + parsed_config.library_id + "-" + timestamp(fixed,true);
    const auto manifest_digest=hash_file(temporary.path/"backup-manifest.json",options);
    Json checkpoint;
    Path published;
    for (int suffix = 1; suffix <= 99; ++suffix) {
      const auto target = fs::absolute(destination) / (name + (suffix == 1 ? "" : "-" + std::to_string(suffix)));
      if(paths::node_info(target))continue;
      result.value["path"]=u8(target);result.value["orphans_removed"]=cleaned;
      result.value["epoch"]={{"mode",epoch.fallback()?"owner_lock":"retained_sources"},{"pause_ns",epoch.pause_nanoseconds()},{"pause_complete",!epoch.fallback()},{"retained_sources",epoch.retained_sources()}};
      checkpoint={{"checkpoint",{{"kind","backup.publish"},{"phase","prepared"},{"target_name",u8(target.filename())},
        {"manifest_sha256",manifest_digest.sha256},{"manifest_size",manifest_digest.size},{"result",result.value}}}};
      checkpoint["checkpoint"]["diagnostics"]=Json::array();
      for(const auto& d:result.diagnostics)checkpoint["checkpoint"]["diagnostics"].push_back({{"code",std::string(errc_name(d.code))},{"message_id",d.message_id}});
      // A durable intent also closes the publish -> checkpoint crash window.
      if(options.checkpoint)take(options.checkpoint(checkpoint));
      stop(options);
      const auto done = storage::fs::publish_no_replace(temporary.path,target);
      if (done) {
        published = target; temporary.owned = false;
        if (!done->durable) result.diagnostics.push_back(storage::fs::publish_not_durable_warning(target));
        break;
      }
      if (done.error().code != Errc::conflict) publication(done);
    }
    if (published.empty()) throw error(Errc::conflict,"am.backup.target_exists");
    epoch.release();
    result.value["epoch"]["pause_ns"]=epoch.pause_nanoseconds();
    result.value["epoch"]["pause_complete"]=true;
    checkpoint["checkpoint"]["result"]["epoch"]=result.value["epoch"];
    checkpoint["checkpoint"]["phase"]="published";
    if(options.checkpoint)take(options.checkpoint(checkpoint));
    // Publication wins a late stop. This observation never removes the final directory.
    if (options.hooks.point) take(options.hooks.point(Point::after_publish,published,0));
    result.value["path"] = u8(published); result.value["orphans_removed"] = cleaned;
    db::LogEntry log; log.level = result.status == Status::success ? "info" : "warning"; log.code = "backup";log.job_id=options.job_id;
    log.message = Json{{"library_id",parsed_config.library_id},{"assets",manifest["assets"].size()},
      {"completeness",manifest["completeness"]},{"outcome",result.status == Status::success ? "success" : "partial"},{"scheduled",options.scheduled}}.dump();
    log.detail_json = Json{{"target_path",u8(published)},{"epoch",result.value["epoch"]}}.dump();
    const auto logged = catalog.operation_log().append(log);
    if (!logged) { auto warning = logged.error(); warning.severity = Severity::warning; result.diagnostics.push_back(std::move(warning)); }
    for (const auto& warning : catalog.open_report().warnings) result.diagnostics.push_back(warning);
    return result;
  });
}
Result<Outcome> create(const std::filesystem::path& root,const std::filesystem::path& destination,const BackupOptions& options) {
  return detail::guard<Outcome>([&] {
    detail::stop(options);detail::validate_destination(root,destination,true);
    auto opening=options.storage;opening.mode=library::Mode::read_write;
    const auto capabilities=opening.capabilities?static_cast<repository::StorageCapabilities>(*opening.capabilities):detail::take(repository::detect_storage_capabilities(root));
    if(capabilities.mode!=repository::StorageMode::read_only_default&&(!opening.capabilities||opening.capabilities->writable))
      detail::take(probe_directory_publication(destination,options));
    auto catalog=detail::take(catalog::Catalog::open(root,opening));
    return detail::take(create(catalog,destination,options));
  });
}
} // namespace am::backup
