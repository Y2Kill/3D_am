#include "detail.hpp"
#include "am/storage/asset_zip/profile.hpp"
#include <array>
#include <set>

namespace am::backup {
namespace {
using namespace detail;
void structure(const Path& root, const Json& manifest, const VerifyOptions& options) {
  for (const auto& record : manifest["assets"]) {
    stop(options);
    const auto path = root / from_u8(record["path"].get<std::string>());
    if (options.hooks.on_open) options.hooks.on_open(path,false);
    const auto zip = take(asset_zip::ZipArchive::open(take(asset_zip::file_source(path))));
    if (!take(asset_zip::check_normative_profile(zip)).empty() || zip.entries().empty() || zip.entries()[0].raw_name != "manifest.json")
      throw error(Errc::corrupt_data,"am.backup.check_failed","ZIP V1 profile");
    manifest::CodecLimits limits;
    if (zip.entries()[0].uncompressed_size > limits.max_bytes) throw error(Errc::corrupt_data,"am.backup.check_failed","Asset manifest byte limit");
    asset_zip::ReadBudget budget(limits.max_bytes);
    auto stream = take(zip.open_entry(0,budget));
    std::array<std::byte,65536> block{};
    std::string text;
    for (;;) { stop(options); const auto count = take(stream.read(block)); if (!count) break;
      text.append(reinterpret_cast<const char*>(block.data()),count); }
    const auto document = take(manifest::parse_manifest(text,limits));
    const auto& asset = document.known()["asset"];
    if (asset["id"] != record["asset_id"] || asset["revision"] != record["revision"])
      throw error(Errc::corrupt_data,"am.backup.check_failed","Asset identity or revision");
  }
  const auto database = root / "library/.am/userdata.sqlite";
  if (options.hooks.on_open) options.hooks.on_open(database,false);
  take(library::inspect_userdata(database,manifest["userdata"]["schema_version"].get<int>()));
  const auto config = take(library::Library::parse_config(read_text(root / "library/am-library.toml",std::numeric_limits<std::size_t>::max(),options)));
  if (config.library_id != manifest["library_id"].get<std::string>()) throw error(Errc::corrupt_data,"am.backup.check_failed","Library identity");
}
Outcome check(const Path& root, const VerifyOptions& options) {
  const auto manifest = load_manifest(root,options);
  Outcome result;
  result.value = {{"library_id",manifest["library_id"]},{"level",level_name(options.level)},
    {"completeness",manifest["completeness"]},{"assets",manifest["assets"].size()},{"failed",manifest["failed"]}};
  if (manifest["completeness"] == "partial") result.status = Status::partial;
  // Records are referenced, not copied (T-056).
  std::vector<const Json*> files;
  for (const auto& record : manifest["assets"]) files.push_back(&record);
  files.push_back(&manifest["userdata"]); files.push_back(&manifest["config"]);
  mark(options,"verify.files_listed");
  std::set<std::string> listed;
  for (const auto* pointer : files) {
    const auto& file = *pointer;
    stop(options);
    const auto relative = file["path"].get<std::string>();
    listed.insert(relative);
    const auto path = root / from_u8(relative);
    if (!safe_regular(path) || fs::file_size(paths::native(path)) != number(file["size"]))
      throw error(Errc::corrupt_data,"am.backup.check_failed",relative + ": missing file or size mismatch");
  }
  Json extra = Json::array();
  for (const auto& entry : fs::recursive_directory_iterator(paths::native(root / "library"))) {
    if (entry.is_regular_file()) {
      const auto relative = u8(entry.path().lexically_relative(paths::native(root)));
      if (!listed.contains(relative)) extra.push_back(relative);
    }
  }
  if (!extra.empty()) {
    result.value["extra_files"] = std::move(extra);
    result.diagnostics.push_back(error(Errc::conflict,"am.backup.extra_files").with_severity(Severity::warning));
  }
  if (options.level != Level::copied) structure(root,manifest,options);
  if (options.level == Level::content || options.level == Level::trial) {
    for (const auto* pointer : files) {
      const auto& file = *pointer;
      const auto path=root / from_u8(file["path"].get<std::string>());
      if(options.hooks.on_hash)options.hooks.on_hash(path);
      const auto digest = hash_file(path,options);
      if (digest.sha256 != file["sha256"].get<std::string>()) throw error(Errc::corrupt_data,"am.backup.check_failed",file["path"].get<std::string>() + ": SHA-256 mismatch");
    }
  }
  mark(options,"verify.hashed");
  known_damage(result,manifest);
  if (options.level == Level::trial) {
    if (options.work.empty()) throw error(Errc::invalid_argument,"am.backup.target_invalid","trial requires work directory");
    validate_destination(root,options.work,false);
    if (fs::exists(paths::native(options.work)) && !fs::is_empty(paths::native(options.work)))
      throw error(Errc::conflict,"am.backup.target_exists");
    RestoreOptions restoring; static_cast<CommonOptions&>(restoring) = options;
    restoring.allow_partial = true; // Explicit trial checks all available bytes, including a partial backup.
    restoring.skip_damaged = true;
    const auto restored=take(detail::restore_checked(root,options.work,restoring,manifest));
    Temporary temporary{options.work};
    auto opening = options.storage; opening.mode = library::Mode::read_only;
    auto catalog = take(catalog::Catalog::open(options.work,opening));
    catalog::LibraryVerifyOptions verifying; verifying.level = catalog::LibraryVerifyLevel::full;
    verifying.cancelled = [&] { return options.stop.stop_requested(); };
    const auto checked = take(catalog.verify(verifying));
    stop(options);
    if (checked.database_failed) throw error(Errc::corrupt_data,"am.backup.check_failed","Restored database verification");
    std::set<std::string> known;
    for (const auto& asset : manifest["assets"]) if (asset["source_check"] == "failed") known.insert(asset["asset_id"].get<std::string>());
    if(restored.value.contains("skipped_damaged"))for(const auto& skipped:restored.value["skipped_damaged"])
      if(!known.contains(skipped["asset_id"].get<std::string>()))throw error(Errc::corrupt_data,"am.backup.check_failed","Unexpected structural damage in trial");
    for (const auto& item : checked.items) {
      if ((item.status == "corrupt" || item.status == "unreadable") && !known.contains(item.asset_id))
        throw error(Errc::corrupt_data,"am.backup.check_failed",item.asset_id + ": trial verification");
    }
    result.value["trial"] = {{"checked",checked.checked},{"known_source_damage",known.size()}};
    if(restored.value.contains("skipped_damaged"))result.value["trial"]["skipped_known_source_damage"]=restored.value["skipped_damaged"];
  }
  result.value["verified"] = true;
  return result;
}
} // namespace
Result<Outcome> verify(const std::filesystem::path& root, const VerifyOptions& options) {
  return detail::guard<Outcome>([&]() -> Result<Outcome> {
    try { return check(fs::absolute(root),options); }
    catch (const Error& value) {
      if (value.code != Errc::corrupt_data) return value;
      Outcome result; result.status = Status::check_failed;
      result.value = {{"verified",false},{"level",level_name(options.level)},{"message_id",value.message_id},{"detail",value.ctx.detail}};
      result.diagnostics.push_back(value);
      return result;
    }
  });
}
} // namespace am::backup
