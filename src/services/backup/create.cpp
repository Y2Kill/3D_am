#include "detail.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <tuple>

namespace am::backup {
namespace {
using namespace detail;
struct Candidate { std::string id, placement; Path path; };
std::vector<Candidate> candidates(const Path& root, bool trash, std::vector<Error>& warnings) {
  std::vector<Candidate> result;
  for (const auto placement : {"assets", "trash"}) {
    if (std::string_view(placement) == "trash" && !trash) continue;
    for (const auto& entry : fs::recursive_directory_iterator(paths::native(root / placement))) {
      if (entry.is_directory()) continue;
      if (entry.path().extension() != ".zip") {
        warnings.push_back(error(Errc::unsupported,"am.backup.foreign_file",u8(entry.path())).with_severity(Severity::warning));
        continue;
      }
      const auto id = u8(entry.path().stem());
      const auto parsed = Uuid::parse_canonical(id);
      if (!parsed || parsed->version() != 4) {
        warnings.push_back(error(Errc::unsupported,"am.backup.foreign_file",u8(entry.path())).with_severity(Severity::warning));
        continue;
      }
      const auto relative = asset_path(id, placement).lexically_relative("library");
      if (entry.path().lexically_relative(paths::native(root)) != relative) {
        warnings.push_back(error(Errc::unsupported,"am.backup.foreign_file",u8(entry.path())).with_severity(Severity::warning));
        continue;
      }
      result.push_back({id, placement, entry.path()});
    }
  }
  std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return std::tie(a.placement,a.id) < std::tie(b.placement,b.id); });
  return result;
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
Result<Outcome> create(const std::filesystem::path& root, const std::filesystem::path& destination, const BackupOptions& options) {
  return detail::guard<Outcome>([&] {
    using namespace detail;
    stop(options);
    validate_destination(root, destination, true);
    auto opening = options.storage;
    opening.mode = library::Mode::read_write;
    const auto capabilities = opening.capabilities ? static_cast<repository::StorageCapabilities>(*opening.capabilities)
      : take(repository::detect_storage_capabilities(root));
    // Preserve the product's source-access refusal before probing a write target.
    // With write access, reject an unsupported target before opening writer DBs.
    if (capabilities.mode != repository::StorageMode::read_only_default &&
        (!opening.capabilities || opening.capabilities->writable))
      take(probe_directory_publication(destination,options));
    auto catalog = take(catalog::Catalog::open(root, opening)); // Owner survives every copy and publication.
    const auto config = read_text(root / "am-library.toml", std::numeric_limits<std::size_t>::max(), options);
    const auto parsed_config = take(library::Library::parse_config(config));
    if (parsed_config.library_id != catalog.library().config().library_id)
      throw error(Errc::conflict, "am.backup.check_failed");
    const auto userdata = take(library::inspect_userdata(catalog.library().database(library::DatabaseKind::userdata)));
    std::vector<Error> foreign;
    const auto entries = candidates(fs::absolute(root), options.include_trash,foreign);
    const auto caps = take(repository::detect_storage_capabilities(destination));
    const auto maximum = options.hooks.max_file_size.value_or(caps.max_file_size);
    U64 needed = 0;
    add_size(needed, static_cast<U64>(config.size()), maximum);
    if (userdata.page_size && userdata.page_count > std::numeric_limits<U64>::max() / userdata.page_size)
      throw error(Errc::insufficient_space, "am.backup.insufficient_space");
    add_size(needed, userdata.page_count * userdata.page_size, maximum);
    for (const auto& entry : entries) if (safe_regular(entry.path)) add_size(needed, fs::file_size(entry.path), maximum);
    const auto available = options.hooks.available_space ? options.hooks.available_space(destination) : fs::space(paths::native(destination)).available;
    if (available < needed) throw error(Errc::insufficient_space, "am.backup.insufficient_space");
    const auto cleaned = clean_orphans(destination, options);
    Temporary temporary{fs::absolute(destination) / (".am-backup-" + Uuid::v4().to_string() + ".partial"),false};
    if (!fs::create_directory(paths::native(temporary.path))) throw error(Errc::conflict, "am.backup.target_exists");
    temporary.owned = true; // A colliding pre-existing directory never belongs to this request.
    auto lease = take(library::lease_backup_directory(temporary.path));
    hit(options, Point::temporary_created, temporary.path);
    fs::create_directories(paths::native(temporary.path / "library/.am"));
    BackupOptions fixed = options;
    const auto now = options.hooks.clock ? options.hooks.clock() : std::chrono::system_clock::now();
    fixed.hooks.clock = [now] { return now; };
    Json manifest{{"format","am-backup"},{"version",1},{"library_id",parsed_config.library_id},
      {"created_at",timestamp(fixed)},{"application_version",options.application_version},{"mode","full"},
      {"trash_included",options.include_trash},{"completeness","complete"},{"failed",Json::array()},{"assets",Json::array()}};
    for (const auto& entry : entries) {
      stop(options);
      const auto target = temporary.path / asset_path(entry.id, entry.placement);
      bool source_failed = false;
      auto snapshot = safe_regular(entry.path) ? catalog.library().assets().snapshot({parsed_config.library_id,entry.id}, true)
        : Result<repository::AssetSnapshot>(error(Errc::io_error,"am.backup.path_invalid",u8(entry.path)));
      std::optional<Error> failure;
      if (!snapshot) failure = snapshot.error();
      else {
        fs::create_directories(paths::native(target.parent_path()));
        try {
          Json record{{"asset_id",entry.id},{"placement",entry.placement},{"path",u8(asset_path(entry.id,entry.placement))},
            {"revision",snapshot->revision()},{"manifest_sha256",snapshot->base().manifest_sha256}};
          source_check(record, *snapshot, options);
          const auto copied = copy_source(snapshot->archive().source(), target, options, &source_failed);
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
        manifest["failed"].push_back({{"asset_id",entry.id},{"placement",entry.placement},{"code",std::string(errc_name(failure->code))}});
      }
    }
    write_text(temporary.path / "library/am-library.toml", config, options);
    const auto config_digest = hash_file(temporary.path / "library/am-library.toml",options);
    manifest["config"] = {{"path","library/am-library.toml"},{"size",std::to_string(config_digest.size)},{"sha256",config_digest.sha256}};
    library::DatabaseCopyOptions copy;
    copy.stop = options.stop;
    copy.after_step = [&](int remaining, int total) -> Result<void> {
      return guard<void>([&] { hit(options,Point::userdata_step,temporary.path,static_cast<U64>(total-remaining)); });
    };
    const auto database = temporary.path / "library/.am/userdata.sqlite";
    take(library::backup_database(catalog.library().database(library::DatabaseKind::userdata),database,copy));
    const auto info = take(library::inspect_userdata(database,userdata.schema_version));
    const auto database_digest = hash_file(database,options);
    manifest["userdata"] = {{"path","library/.am/userdata.sqlite"},{"schema_version",info.schema_version},
      {"size",std::to_string(database_digest.size)},{"sha256",database_digest.sha256}};
    if (!manifest["failed"].empty()) { manifest["completeness"] = "partial"; manifest["reason"] = "unreadable_assets"; }
    take(parse_manifest(manifest.dump(),options.max_manifest_bytes));
    write_text(temporary.path / "backup-manifest.json",manifest.dump(2) + "\n",options);
    hit(options,Point::manifest_written,temporary.path);
    VerifyOptions checking; static_cast<CommonOptions&>(checking) = options;
    auto result = take(verify(temporary.path,checking));
    result.diagnostics.insert(result.diagnostics.end(),foreign.begin(),foreign.end());
    if (result.status == Status::check_failed) throw error(Errc::io_error,"am.backup.check_failed");
    hit(options,Point::before_publish,temporary.path);
    fs::last_write_time(paths::native(temporary.path),fs::file_time_type::clock::now());
    lease.reset();
    const auto name = "am-backup-" + parsed_config.library_id + "-" + timestamp(fixed,true);
    Path published;
    for (int suffix = 1; suffix <= 99; ++suffix) {
      const auto target = fs::absolute(destination) / (name + (suffix == 1 ? "" : "-" + std::to_string(suffix)));
      const auto done = storage::fs::publish_no_replace(temporary.path,target);
      if (done) { published = target; temporary.owned = false; break; }
      if (done.error().code != Errc::conflict) publication(done);
    }
    if (published.empty()) throw error(Errc::conflict,"am.backup.target_exists");
    // Publication wins a late stop. This observation never removes the final directory.
    if (options.hooks.point) take(options.hooks.point(Point::after_publish,published,0));
    result.value["path"] = u8(published); result.value["orphans_removed"] = cleaned;
    db::LogEntry log; log.level = result.status == Status::success ? "info" : "warning"; log.code = "backup";
    log.message = Json{{"library_id",parsed_config.library_id},{"assets",manifest["assets"].size()},
      {"completeness",manifest["completeness"]},{"outcome",result.status == Status::success ? "success" : "partial"}}.dump();
    log.detail_json = Json{{"target_path",u8(published)}}.dump();
    const auto logged = catalog.operation_log().append(log);
    if (!logged) { auto warning = logged.error(); warning.severity = Severity::warning; result.diagnostics.push_back(std::move(warning)); }
    for (const auto& warning : catalog.open_report().warnings) result.diagnostics.push_back(warning);
    return result;
  });
}
} // namespace am::backup
