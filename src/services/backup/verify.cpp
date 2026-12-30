#include "detail.hpp"
#include "am/services/backup/preview.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/profile.hpp"
#include <array>
#include <set>

namespace am::backup {
namespace {
using namespace detail;
void verify_digest(const Json& file, const FileDigest& digest) {
  if (digest.size != number(file["size"]) || digest.sha256 != file["sha256"].get_ref<const std::string&>())
    throw error(Errc::corrupt_data,"am.backup.check_failed",file["path"].get<std::string>() + ": SHA-256 mismatch");
}
bool check_zip(const Path& path, const Json& record, const VerifyOptions& options,
               bool content, std::string_view& reason, Json* titles) {
  if (options.hooks.on_open) options.hooks.on_open(path,false);
  const auto source = take(asset_zip::file_source(path));
  if (content) {
    if (options.hooks.on_hash) options.hooks.on_hash(path);
    const auto digest = hash_source(*source,options);
    reason = "hash_mismatch";
    verify_digest(record,digest);
    reason = "unreadable";
  }
  {
    const auto zip = take(asset_zip::ZipArchive::open(source));
    if (!take(asset_zip::check_normative_profile(zip)).empty()) {
      if (content) return false; // The whole-file digest already matched.
      throw error(Errc::corrupt_data,"am.backup.check_failed","ZIP V1 profile");
    }
    const asset_zip::EntryInfo* found = nullptr;
    for (const auto& e : zip.entries()) if (e.raw_name == "manifest.json") {
      if (found) throw error(Errc::corrupt_data,"am.backup.check_failed","Duplicate root manifest");
      found = &e;
    }
    if (!found) throw error(Errc::corrupt_data,"am.backup.check_failed","Missing root manifest");
    manifest::CodecLimits limits;
    if (found->uncompressed_size > limits.max_bytes) throw error(Errc::corrupt_data,"am.backup.check_failed","Asset manifest byte limit");
    asset_zip::ReadBudget budget(limits.max_bytes);
    auto stream = take(zip.open_entry(found->index,budget,content));
    std::array<std::byte,65536> block{};
    std::string text;
    for (;;) { stop(options); const auto count = take(stream.read(block)); if (!count) break;
      text.append(reinterpret_cast<const char*>(block.data()),count); }
    if (content && hex(*stream.verification()->sha256) != record["manifest_sha256"].get_ref<const std::string&>()) {
      reason = "hash_mismatch";
      throw error(Errc::corrupt_data,"am.backup.check_failed","Asset manifest SHA-256 mismatch");
    }
    const auto document = take(manifest::parse_manifest(text,limits));
    const auto& asset = document.known()["asset"];
    if (asset["id"] != record["asset_id"] || asset["revision"] != record["revision"])
      throw error(Errc::corrupt_data,"am.backup.check_failed","Asset identity or revision");
    if (titles && asset.contains("metadata") && asset["metadata"].contains("title") && asset["metadata"]["title"].is_string())
      (*titles)[record["asset_id"].get<std::string>()] = asset["metadata"]["title"];
  }
  if (!content) return true;
  // Quick verification and both digests use the same handle. A V2/V3
  // failure with matching bytes predates the copy, unlike a read error.
  repository::ContainerVerifyOptions settings;
  settings.level = repository::VerifyLevel::quick;
  settings.read.source = source;
  settings.read.checkpoint = [&](const auto&, U64) -> Result<void> {
    if (options.stop.stop_requested()) return error(Errc::cancelled,"am.backup.cancelled");
    return {};
  };
  auto checked = repository::verify_container(path,settings);
  const auto structural = [](const Error& e) {
    if (e.code != Errc::corrupt_data && e.code != Errc::unsupported) throw e;
    return false;
  };
  if (!checked) return structural(checked.error());
  if (checked->error) return structural(*checked->error);
  return checked->v1 == repository::CheckStatus::passed &&
    (checked->v2 == repository::CheckStatus::passed || checked->v2 == repository::CheckStatus::not_applicable_newer_minor) &&
    checked->v3 != repository::CheckStatus::failed;
}

void require_backup(const Path& root) {
  // A removed volume must never turn into a list of per-file losses.
  const auto manifest = root / "backup-manifest.json";
  if (!safe_regular(manifest) || !asset_zip::file_source(manifest))
    throw error(Errc::io_error,"am.backup.io_error",u8(manifest));
}

void require_local_failure(const Error& e) {
  switch (e.code) {
    case Errc::corrupt_data: case Errc::unsupported: case Errc::not_found:
    case Errc::io_error: case Errc::permission_denied: case Errc::invalid_argument: return;
    default: throw e;
  }
}

Path library_stage_parent(const Path& library, const VerifyOptions& options) {
  // The write-mode catalog (and its orphan recovery) opens after verification.
  const auto& caps=options.storage.capabilities;
  const auto mode=caps?caps->mode:take(repository::detect_storage_capabilities(library)).mode;
  if(mode==repository::StorageMode::read_only_default || (caps && !caps->writable))
    throw error(Errc::read_only,mode==repository::StorageMode::read_only_default?
                "am.library.storage_read_only":"am.library.not_writable").allow(ErrorAction::open_read_only);
  const auto metadata=library/".am";
  const auto temp=metadata/".am-tmp";
  auto require_directory=[](const Path& path) {
    const auto node=paths::node_info(path);
    if(!node || node->kind!=paths::NodeKind::directory || node->cloud_placeholder || node->reparse_tag)
      throw error(Errc::invalid_argument,"am.backup.target_invalid",u8(path));
  };
  require_directory(metadata);
  if(fs::symlink_status(paths::native(temp)).type()==fs::file_type::not_found)
    fs::create_directory(paths::native(temp));
  require_directory(temp);
  return temp;
}
void stage_database(CheckedBackup& data, const Path& destination, const Path& source,
                    const VerifyOptions& options, bool selective, bool& reading) {
  reading = false;
  const auto target=fs::absolute(destination);
  const auto parent=selective?library_stage_parent(target,options):target.parent_path();
  const auto& record=data.manifest["userdata"];
  const auto size=number(record["size"]);
  const auto available=options.hooks.available_space?options.hooks.available_space(parent):fs::space(paths::native(parent)).available;
  if(size>available || (options.hooks.max_file_size && size>*options.hooks.max_file_size))
    throw error(Errc::insufficient_space,"am.backup.insufficient_space");
  data.stage.path=parent/((selective?"restore-input-":".am-restore-")+Uuid::v4().to_string());
  if(!fs::create_directory(paths::native(data.stage.path)))throw error(Errc::conflict,"am.backup.target_exists");
  data.stage.owned=true;
  if(selective)data.stage_lease=take(asset_zip::file_sink(data.stage.path/".lease"));
  data.database=data.stage.path/"userdata.sqlite";
  reading = true;
  const auto input = take(asset_zip::file_source(source));
  // A local staging/write failure must never authorize dropping user data.
  const auto digest = copy_source(input,data.database,options,&reading);
  reading = true;
  verify_digest(record,digest);
}
// The schema has already fixed each relative path. Reject links and placeholders
// in its parents as well as the leaf without enumerating unrelated shards.
bool validate_selected_path(const Path& root, const Path& relative) {
  Path current = root;
  for (const auto& component : relative) {
    current /= component;
    const auto node = paths::node_info(current);
    if (!node) {
      if (node.error().code == Errc::resource_exhausted) throw node.error();
      return false; // Never open a file through an unchecked parent.
    }
    if (node->kind == paths::NodeKind::link || node->kind == paths::NodeKind::other ||
        node->reparse_tag || node->cloud_placeholder)
      throw error(Errc::corrupt_data,"am.backup.path_invalid",u8(current));
  }
  return true;
}

Outcome check(const Path& root, const VerifyOptions& options, CheckedBackup& data,
              const Path& destination, const RestoreAssetsOptions* selection, bool userdata_only, bool review = false) {
  const bool selective = selection || userdata_only;
  const bool need_userdata = !selection || selection->with_userdata;
  data.manifest=load_manifest(root,options,!selective);
  const auto& manifest=data.manifest;
  Outcome result;
  result.value = {{"library_id",manifest["library_id"]},{"level",level_name(options.level)},
    {"completeness",manifest["completeness"]},{"assets",manifest["assets"].size()},{"failed",manifest["failed"]}};
  if (manifest["completeness"] == "partial") result.status = Status::partial;
  Json titles = Json::object();
  const bool applying = !destination.empty() && options.level != Level::trial;
  const bool content = options.level == Level::content || options.level == Level::trial;
  if (review) result.value["manifest_digest"] = manifest_digest(manifest);
  std::optional<Error> first;
  auto problem = [&](const Json& file, std::string_view reason, const Error& e) {
    stop(options);
    require_local_failure(e);
    if (!first) {
      require_backup(root);
      first = e.message_id.empty() ? error(Errc::corrupt_data,"am.backup.check_failed",
                                           file.at("path").get<std::string>()).caused_by(e) : e;
    }
    if (file.contains("asset_id")) {
      data.copy_damage = true;
      data.damaged.push_back({{"asset_id",file["asset_id"]},{"message_id","am.backup.asset_damaged"},{"reason",reason}});
    } else if (&file == &manifest["userdata"]) data.userdata_error = e;
    else data.config_error = e;
  };
  // Preserve the old precedence: sizes first, then ZIPs, database and TOML.
  std::vector<const Json*> files;
  std::set<std::string> wanted;
  if (selection) wanted.insert(selection->asset_ids.begin(),selection->asset_ids.end());
  if (!userdata_only) for (const auto& record : manifest["assets"]) {
    if (!selection || selection->all || wanted.contains(record["asset_id"].get_ref<const std::string&>()))
      files.push_back(&record);
  }
  const auto asset_count = files.size();
  if (need_userdata) files.push_back(&manifest["userdata"]);
  if (!selective) files.push_back(&manifest["config"]);
  mark(options,"verify.files_listed");
  std::set<std::string> listed{"backup-manifest.json"};
  for (auto& pointer : files) {
    stop(options);
    const auto& file = *pointer;
    const auto& relative = file["path"].get_ref<const std::string&>();
    if (!selective) listed.insert(relative);
    const auto path = root / from_u8(relative);
    std::error_code ec;
    if (selective && !validate_selected_path(root,from_u8(relative))) {
      const bool missing = !fs::exists(paths::native(path),ec) && !ec;
      problem(file,missing ? "missing" : "unreadable",
              error(Errc::corrupt_data,"am.backup.check_failed",relative + ": missing file or size mismatch"));
      pointer = nullptr;
      continue;
    }
    const auto size = fs::file_size(paths::native(path),ec);
    if (ec || !safe_regular(path) || size != number(file["size"])) {
      const auto reason = ec == std::errc::no_such_file_or_directory ? "missing" : ec ? "unreadable" : "size_mismatch";
      problem(file,reason,error(Errc::corrupt_data,"am.backup.check_failed",relative + ": missing file or size mismatch"));
      pointer = nullptr;
    }
  }
  if (!selective) {
    Json extra = Json::array();
    for (const auto& entry : fs::recursive_directory_iterator(paths::native(root))) {
      stop(options);
      if (entry.is_regular_file()) {
        const auto relative = u8(entry.path().lexically_relative(paths::native(root)));
        if (!listed.contains(relative)) extra.push_back(relative);
      }
    }
    if (!extra.empty()) {
      result.value["extra_files"] = std::move(extra);
      result.diagnostics.push_back(error(Errc::conflict,"am.backup.extra_files").with_severity(Severity::warning));
    }
  } else if (!need_userdata) {
    // No database opens or digests in this mode. Warn about observable loss
    // (missing file or wrong size); only full verification can detect bit rot.
    const Path relative = "library/.am/userdata.sqlite";
    auto metadata = guard<void>([&] {
      if (!validate_selected_path(root,relative)) throw error(Errc::corrupt_data,"am.backup.database_invalid");
      std::error_code ec;
      const auto size = fs::file_size(paths::native(root/relative),ec);
      if (ec || size != number(manifest["userdata"]["size"]))
        throw error(Errc::corrupt_data,"am.backup.database_invalid");
    });
    if (!metadata) {
      require_local_failure(metadata.error());
      result.diagnostics.push_back(error(Errc::corrupt_data,"am.backup.database_invalid").with_severity(Severity::warning));
    }
  }
  if (options.level != Level::copied) {
    std::size_t done = 0;
    for (const auto* record : files) {
      stop(options);
      if (!record || !record->contains("asset_id")) continue;
      if ((review || applying) && options.hooks.progress) options.hooks.progress("verify", done++, asset_count);
      const auto& id = record->at("asset_id");
      std::string_view reason = "unreadable";
      try {
        if (!check_zip(root/from_u8(record->at("path").get<std::string>()),*record,options,content,reason,review ? &titles : nullptr))
          data.damaged.push_back({{"asset_id",id},{"message_id","am.backup.asset_damaged"},{"reason","source_damaged"}});
      } catch (const Error& e) {
        problem(*record,reason,e);
      }
    }
    const auto database=root/"library/.am/userdata.sqlite";
    if (need_userdata && !data.userdata_error) {
      bool reading = true;
      try {
        if (content && !destination.empty()) {
          if (options.hooks.on_open) options.hooks.on_open(database,false);
          if (options.hooks.on_hash) options.hooks.on_hash(database);
          stage_database(data,destination,database,options,selective,reading);
        } else if (content) {
          if (options.hooks.on_hash) options.hooks.on_hash(database);
          verify_digest(manifest["userdata"],hash_file(database,options));
        } else if (options.hooks.on_open) options.hooks.on_open(database,false);
        const auto info = take(library::inspect_userdata(data.database.empty() ? database : data.database,
                                                         manifest["userdata"]["schema_version"].get<int>()));
        if (selective && !data.database.empty() && info.schema_version < library::userdata_schema_version) {
          reading = false;  // A local migration failure is not damage in the backup.
          take(library::upgrade_staged_userdata(data.database));
        }
      } catch (const Error& e) {
        if (!reading) throw;
        problem(manifest["userdata"],{},e);
      }
    }
    if (!selective && !data.config_error) {
      try {
        const auto config_path=root/"library/am-library.toml";
        data.config=read_text(config_path,std::numeric_limits<std::size_t>::max(),options);
        const auto config=take(library::Library::parse_config(data.config));
        if (config.library_id != manifest["library_id"].get<std::string>())
          throw error(Errc::corrupt_data,"am.backup.check_failed","Library identity");
        if (content) {
          if (options.hooks.on_hash) options.hooks.on_hash(config_path);
          auto hash=take(asset_zip::Sha256::create());
          take(hash.update(std::as_bytes(std::span(data.config))));
          verify_digest(manifest["config"],{data.config.size(),hex(take(hash.finish()))});
        }
      } catch (const Error& e) {
        problem(manifest["config"],{},e);
      }
    }
  }
  mark(options,"verify.hashed");
  stop(options);
  require_backup(root);
  if (!selective) known_damage(result,manifest);
  if (review) result.value["titles"] = std::move(titles);
  if (selective && data.userdata_error) throw *data.userdata_error;
  if (applying && data.config_error) throw *data.config_error;
  if (first && !applying) {
    result.status = Status::check_failed;
    result.value["verified"] = false;
    result.value["message_id"] = first->message_id;
    result.value["detail"] = first->ctx.detail;
    result.value["damaged_assets"] = data.damaged;
    result.value["config_damaged"] = data.config_error.has_value();
    result.value["userdata_damaged"] = data.userdata_error.has_value();
    result.diagnostics.insert(result.diagnostics.begin(),std::move(*first));
    return result;
  }
  if (!applying && !data.damaged.empty()) result.value["damaged_assets"] = data.damaged;
  if (options.level == Level::trial) {
    RestoreOptions restoring; static_cast<CommonOptions&>(restoring) = options;
    restoring.allow_partial = true; // Explicit trial checks all available bytes, including a partial backup.
    restoring.skip_damaged = true;
    const auto restored=take(detail::restore_checked(root,options.work,restoring,data));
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
  result.value["verified"] = !first;
  return result;
}
} // namespace
Outcome detail::check_for_restore(const Path& root, const Path& target, const VerifyOptions& options,
                                  CheckedBackup& data, const RestoreAssetsOptions* selection, bool userdata_only) {
  try {
    return check(fs::absolute(root),options,data,target,selection,userdata_only);
  } catch (const Error& e) {
    if (e.code!=Errc::corrupt_data) throw;
    throw error(Errc::corrupt_data,"am.backup.check_failed").caused_by(e);
  }
}
std::string detail::manifest_digest(const Json& manifest) {
  const auto text = manifest.dump();
  auto hash = take(asset_zip::Sha256::create());
  take(hash.update(std::as_bytes(std::span(text))));
  return hex(take(hash.finish()));
}

Result<Json> inspect_copy(const std::filesystem::path& root, const CommonOptions& options) {
  return detail::guard<Json>([&] {
    auto manifest = detail::load_manifest(root, options);
    Json info{{"library_id", manifest["library_id"]}, {"created_at", manifest["created_at"]},
              {"completeness", manifest["completeness"]}, {"failed", manifest["failed"]},
              {"manifest_digest", detail::manifest_digest(manifest)}, {"assets", Json::array()}};
    // The display name is optional. Only a full restore needs the TOML.
    auto config = detail::guard<std::string>([&] {
      return detail::read_text(root / "library/am-library.toml", options.max_manifest_bytes, options);
    });
    if (config) {
      auto parsed = library::Library::parse_config(*config);
      if (parsed && parsed->library_id == manifest["library_id"].get<std::string>()) info["name"] = parsed->name;
    } else require_local_failure(config.error());
    detail::stop(options);
    require_backup(root);
    for (const auto& row : manifest["assets"])
      info["assets"].push_back({{"asset_id", row["asset_id"]}, {"placement", row["placement"]}});
    return info;
  });
}

static Result<Outcome> verify_impl(const std::filesystem::path& root, const VerifyOptions& options, bool review) {
  return detail::guard<Outcome>([&]() -> Result<Outcome> {
    try {
      CheckedBackup data;
      if (options.level==Level::trial) {
        if (options.work.empty()) throw error(Errc::invalid_argument,"am.backup.target_invalid","trial requires work directory");
        validate_destination(root,options.work,false);
        data.initial_directory=fs::exists(paths::native(options.work));
        if (data.initial_directory && !fs::is_empty(paths::native(options.work)))
          throw error(Errc::conflict,"am.backup.target_exists");
      }
      return check(fs::absolute(root),options,data,options.level==Level::trial?options.work:Path{},nullptr,false,review);
    }
    catch (const Error& value) {
      if (value.code != Errc::corrupt_data) return value;
      Outcome result; result.status = Status::check_failed;
      result.value = {{"verified",false},{"level",level_name(options.level)},{"message_id",value.message_id},{"detail",value.ctx.detail}};
      result.diagnostics.push_back(value);
      return result;
    }
  });
}
Result<Outcome> verify(const std::filesystem::path& root, const VerifyOptions& options) {
  return verify_impl(root, options, false);
}
Result<Outcome> verify_for_review(const std::filesystem::path& root, const VerifyOptions& options) {
  return verify_impl(root, options, true);
}
} // namespace am::backup
