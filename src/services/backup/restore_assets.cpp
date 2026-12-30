#include "detail.hpp"
#include "am/services/backup/preview.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <set>
#include <optional>

namespace am::backup {
namespace {
using namespace detail;
repository::RestoreBackupRequest request(const Path& root,const Json& record,const CommonOptions& options) {
  repository::RestoreBackupRequest r;r.source=root/from_u8(record["path"].get<std::string>());
  r.asset_id=record["asset_id"].get<std::string>();r.revision=record["revision"].get<U64>();
  r.size=number(record["size"]);r.sha256=record["sha256"].get<std::string>();
  r.manifest_sha256=record["manifest_sha256"].get<std::string>();r.stop=options.stop;return r;
}
struct CurrentAsset {
  U64 revision=0;
  std::string manifest_sha256;
  bool in_trash=false;
};
// Index facts are used only for a healthy row whose path, size and mtime match
// the file on disk (the sync-by-stat rule); anything else reads the ZIP.
Result<CurrentAsset> current_asset(catalog::Catalog& catalog,const repository::AssetRef& ref,sqlite3* index,const Path& path,bool trash) {
  if(index && !path.empty()) {
    auto row=library::indexed_asset(index,ref.asset_id);
    if(!row)return row.error();
    if(*row && ((*row)->health=="ok" || (*row)->health=="warn") && (*row)->in_trash==trash) {
      std::error_code ec;const auto size=fs::file_size(paths::native(path),ec);
      const auto mtime=library::file_mtime_ns(path);
      const auto expected=u8(asset_path(ref.asset_id,trash?"trash":"assets").lexically_relative("library"));
      if(!ec && mtime && std::to_string(size)==(*row)->zip_size && *mtime==(*row)->zip_mtime_ns && (*row)->rel_path==expected)
        return CurrentAsset{(*row)->revision,(*row)->manifest_sha256,trash};
    }
  }
  auto snapshot=catalog.library().assets().snapshot(ref,true);
  if(!snapshot)return snapshot.error();
  return CurrentAsset{snapshot->revision(),snapshot->base().manifest_sha256,snapshot->in_trash()};
}
}
namespace {
Result<Outcome> restore_assets_impl(const detail::Path& root, const detail::Path& target,
                                    catalog::Catalog* owner, const RestoreAssetsOptions& options,
                                    RestoreReview* review = nullptr) {
  return detail::guard<Outcome>([&] {
    using namespace detail;
    if (owner && owner->library().mode() != library::Mode::read_write)
      throw error(Errc::read_only, "am.library.storage_read_only");
    stop(options);
    if(options.all==!options.asset_ids.empty() || (options.on_conflict!="" && options.on_conflict!="skip" && options.on_conflict!="replace" && options.on_conflict!="copy"))
      throw error(Errc::invalid_argument,"am.backup.target_invalid","Choose IDs or --all and a valid conflict policy");
    validate_destination(root,target,true);
    VerifyOptions checking;static_cast<CommonOptions&>(checking)=options;
    mark(options,"assets.start");
    CheckedBackup checked;
    auto out=check_for_restore(root,target,checking,checked,&options);
    mark(options,"assets.verified");
    auto manifest=std::move(checked.manifest);
    if (review && manifest_digest(manifest) != review->manifest_digest)
      throw error(Errc::conflict, "am.backup.check_failed");
    mark(options,"assets.manifest_loaded");
    out.status=Status::success;
    std::erase_if(out.diagnostics,[](const auto& e){return e.message_id=="am.backup.source_damaged";});
    out.value.erase("known_source_damage");
    std::set<std::string> wanted(options.asset_ids.begin(),options.asset_ids.end());
    std::map<std::string,Json*> chosen;
    for(auto& row:manifest["assets"])if(options.all || wanted.contains(row["asset_id"].get<std::string>())) {
      const auto id=row["asset_id"].get<std::string>();chosen.emplace(id,&row);wanted.erase(id);
    }
    Json plan=Json::array();
    for(const auto& row:manifest["failed"])if(options.all || wanted.contains(row["asset_id"].get<std::string>())) {
      plan.push_back({{"asset_id",row["asset_id"]},{"class","unavailable"},{"action","skip"},{"result","source_unavailable"}});
      out.status=Status::partial;wanted.erase(row["asset_id"].get<std::string>());
    }
    if(!wanted.empty())throw error(Errc::not_found,"am.backup.asset_not_in_backup",*wanted.begin());
    std::optional<catalog::Catalog> opened;
    auto& catalog = writable_target(target, owner, opened, options);
    out.diagnostics.insert(out.diagnostics.end(),catalog.open_report().warnings.begin(),catalog.open_report().warnings.end());
    const bool other_library = manifest["library_id"] != catalog.library().config().library_id;
    if(other_library && !options.allow_other_library) {
      refuse(out,error(Errc::invalid_argument,"am.backup.foreign_library"),true);return out;
    }
    // The selected records move out of the manifest in AssetID order, then the
    // manifest is released: nothing below reads it (T-056: one copy of a record).
    Json selected=Json::object();selected["assets"]=Json::array();
    for(const auto& [id,row]:chosen){(void)id;selected["assets"].push_back(std::move(*row));}
    chosen.clear();manifest=Json();
    std::map<std::string,const Json*> records;
    for(const auto& row:selected["assets"])records.emplace(row["asset_id"].get<std::string>(),&row);
    mark(options,"assets.selected");
    // Present assets and per-asset facts come from a compatible index; a
    // directory walk runs at most once, only when the index needs a rebuild.
    sqlite3* const index=catalog.library().database(library::DatabaseKind::index);
    const auto& index_info=catalog.library().database_info(library::DatabaseKind::index);
    std::optional<std::set<std::string>> present_before;
    if(index && index_info.rebuild_required==std::optional<bool>(false))present_before=take(library::indexed_present_assets(index,target));
    const bool use_index=present_before.has_value();
    if(!use_index) {
      out.diagnostics.push_back(error(Errc::incomplete,"am.backup.index_unavailable_walk").with_severity(Severity::warning));
      present_before.emplace();
      for(const auto placement:{"assets","trash"}) {
        if(options.hooks.on_walk)options.hooks.on_walk(target/placement);
        for(const auto& e:fs::recursive_directory_iterator(paths::native(target/placement)))
          if(e.is_regular_file() && e.path().extension()==".zip")present_before->insert(u8(e.path().stem()));
      }
    }
    mark(options,"assets.present_known");
    known_damage(out,selected);
    const auto& damaged=checked.damaged;
    // Lookup set instead of a scan of `damaged` per record (T-057).
    std::map<std::string,std::string> losses;
    for(const auto& d:damaged) losses.emplace(d["asset_id"].get<std::string>(),d["reason"].get<std::string>());
    mark(options,"assets.damage_checked");
    bool unresolved=false,confirmation=false,unreadable_replace=false;
    std::size_t copies_count=0;
    std::map<std::string,std::string> expected_assets;
    for(const auto& [id,pointer]:records) {
      stop(options);const Json& record=*pointer;
      const auto& policy = review && review->conflicts.contains(id) ? review->conflicts.at(id) : options.on_conflict;
      if (!policy.empty() && policy != "skip" && policy != "replace" && policy != "copy")
        throw error(Errc::invalid_argument, "am.backup.conflict");
      Json item={{"asset_id",id},{"backup",{{"revision",record["revision"]},{"manifest_sha256",record["manifest_sha256"]},
          {"size",record["size"]},{"placement",record["placement"]}}}};
      if(auto loss=losses.find(id);loss!=losses.end()) {
        item["reason"]=loss->second;
        item["class"]="damaged";item["action"]="skip";item["result"]="am.backup.asset_damaged";
        plan.push_back(item);out.status=Status::partial;continue;
      }
      const repository::AssetRef ref{catalog.library().config().library_id,id};
      const auto active_path=target/asset_path(id,"assets").lexically_relative("library");
      const auto trash_path=target/asset_path(id,"trash").lexically_relative("library");
      const bool active_exists=fs::exists(paths::native(active_path)),trash_exists=fs::exists(paths::native(trash_path));
      if(active_exists && trash_exists)throw error(Errc::conflict,"am.repo.asset_id_exists",id);
      const auto existing=current_asset(catalog,ref,use_index?index:nullptr,active_exists?active_path:trash_exists?trash_path:Path{},trash_exists);
      if(!existing && (existing.error().code==Errc::resource_exhausted || existing.error().code==Errc::cancelled))throw existing.error();
      const bool unreadable=!existing && (active_exists || trash_exists);
      if(!existing && !unreadable && existing.error().code!=Errc::not_found)throw existing.error();
      if(!existing && !unreadable) {item["class"]="absent";item["action"]="restore";item["target_placement"]=record["placement"];expected_assets[id]=id;}
      else {
        const auto placement=unreadable?(trash_exists?"trash":"assets"):(existing->in_trash?"trash":"assets");
        const auto path=placement==std::string_view("trash")?trash_path:active_path;
        auto digest=guard<FileDigest>([&]{return hash_file(path,options);});
        if(!digest && (digest.error().code==Errc::resource_exhausted || digest.error().code==Errc::cancelled))throw digest.error();
        if(!digest && !unreadable)throw digest.error();
        item["current"]={{"revision",unreadable?Json(nullptr):Json(existing->revision)},
          {"manifest_sha256",unreadable?Json(nullptr):Json(existing->manifest_sha256)},
          {"size",digest?Json(std::to_string(digest->size)):Json(nullptr)},
          {"sha256",digest?Json(digest->sha256):Json(nullptr)},{"placement",placement}};
        if(!digest){std::error_code ec;const auto size=fs::file_size(paths::native(path),ec);if(!ec)item["current"]["size"]=std::to_string(size);}
        item["target_placement"]=placement;
        const bool identical=!unreadable && digest->sha256==record["sha256"].get<std::string>() && existing->manifest_sha256==record["manifest_sha256"].get<std::string>();
        item["class"]=identical?"identical":"conflict";
        item["target_newer"]=unreadable?Json(nullptr):Json(existing->revision>record["revision"].get<U64>());
        item["action"]=identical?"none":policy.empty()?"unresolved":policy;
        if(unreadable){
          item["current_unreadable"]=true;item["actions"]={"skip","copy"};
          if(digest){item["actions"].push_back("replace");item["preserve"]="hardlink";}
        }
        if(identical)expected_assets[id]=id;
        else if(policy.empty()){unresolved=true;if(!unreadable)item["actions"]={"skip","replace","copy"};}
        else if(policy=="replace") {
          if(unreadable && !digest){unreadable_replace=true;item["problem"]={{"message_id","am.backup.current_unreadable"}};}
          else {confirmation=!options.yes;expected_assets[id]=id;}
        }
        else if(policy=="copy") {
          auto next = Uuid::v4().to_string();
          if (review) next = review->copies.try_emplace(id, next).first->second;
          item["new_asset_id"]=next;expected_assets[id]=next;
          const auto copies=take(library::backup_copies(catalog.library().database(library::DatabaseKind::index),id));
          item["existing_copies"]=copies;copies_count+=copies.size();
        }
      }
      item["result"]="planned";plan.push_back(std::move(item));
    }
    mark(options,"assets.planned");
    out.value["assets"]=std::move(plan);out.value["dry_run"]=options.dry_run;
    mark(options,"assets.plan_stored");
    if(copies_count) {
      out.value["copy_exists_count"]=copies_count;
      out.diagnostics.push_back(error(Errc::ok,"am.backup.copy_exists",std::to_string(copies_count)).with_severity(Severity::info));
    }
    if(unreadable_replace){refuse(out,error(Errc::unsupported,"am.backup.current_unreadable"));return out;}
    library::UserdataMergeOptions merge;
    merge.other_library = other_library;
    merge.asset_ids=expected_assets;merge.on_conflict=options.on_conflict=="replace"?"backup":options.on_conflict=="skip"||options.on_conflict=="copy"?"keep":"";
    merge.yes=options.yes;merge.dry_run=true;merge.stop=options.stop;
    merge.endpoint_exists=[&](std::string_view id) {
      if(!Uuid::parse_canonical(id))return false;
      for(const auto placement:{"assets","trash"}) {
        const auto path=target/asset_path(id,placement).lexically_relative("library");
        if(safe_regular(path))return true;
      }
      return false;
    };
    merge.present_assets=*present_before;
    for(const auto& [old_id,next]:expected_assets){merge.present_assets.insert(old_id);merge.present_assets.insert(next);}
    if(options.with_userdata) {
      auto merged=take(library::merge_userdata(catalog.library().database(library::DatabaseKind::userdata),checked.database,merge));
      mark(options,"assets.userdata_planned");
      merge_result(out,merged);mark(options,"assets.userdata_plan_stored");unresolved=unresolved||merged.unresolved;confirmation=confirmation||merged.confirmation_required;
    }
    if(unresolved){refuse(out,error(Errc::conflict,"am.backup.conflict"));return out;}
    if (review) {
      // Compare the plan produced by this very pass, before even logging a skip.
      out.value["dry_run"] = true;
      if (options.dry_run || review->approved != out.value) {
        return out;
      }
      out.value["dry_run"] = false;
    }
    if(confirmation){refuse(out,error(Errc::invalid_argument,"am.backup.confirmation_required"),true);return out;}
    if(options.dry_run) {if(out.status==Status::partial){out.value["would_be_partial"]=true;out.status=Status::success;}return out;}
    std::map<std::string,std::string> actual;
    auto log_asset=[&](Json& item) {
      item["revision_before"]=item.contains("current")?item["current"]["revision"]:Json(nullptr);
      if(!item.contains("revision_after"))item["revision_after"]=item["result"]=="identical" || item["result"]=="skipped"?item["revision_before"]:Json(nullptr);
      db::LogEntry entry;entry.code="restore_backup";entry.level=item["result"]=="failed"?"warning":"info";
      entry.asset_id=item.value("restored_asset_id",item["asset_id"].get<std::string>());
      entry.message=item.dump();entry.detail_json=Json{{"backup_path",u8(root)}}.dump();
      const auto logged=catalog.operation_log().append(entry);
      if(!logged)out.diagnostics.push_back(Error(logged.error()).with_severity(Severity::warning));
    };
    std::size_t completed = 0;
    for(auto& item:out.value["assets"]) {
      if (options.hooks.progress) options.hooks.progress("restore", completed++, out.value["assets"].size());
      const auto id=item["asset_id"].get<std::string>(),action=item["action"].get<std::string>();
      if(action=="none"){item["result"]="identical";actual[id]=id;log_asset(item);continue;}
      if(action=="skip") {if(item["result"]=="planned")item["result"]="skipped";log_asset(item);continue;}
      if(options.stop.stop_requested()){item["result"]="cancelled";out.status=Status::partial;log_asset(item);continue;}
      auto before=guard<void>([&]{hit(options,Point::restore_before_publish,target);});
      if(!before) {
        out.status=Status::partial;item["result"]="failed";item["problem"]={{"message_id",before.error().message_id},{"code",std::string(errc_name(before.error().code))}};
        out.diagnostics.push_back(Error(before.error()).with_severity(Severity::warning));log_asset(item);continue;
      }
      auto r=request(root,*records.at(id),options);
      if(action=="replace") {
        if(item.value("current_unreadable",false))
          r.expected_unreadable=repository::FileEvidence{number(item["current"]["size"]),item["current"]["sha256"].get<std::string>()};
        else {
          r.expected_revision=item["current"]["revision"].get<U64>();r.expected_manifest_sha256=item["current"]["manifest_sha256"].get<std::string>();
        }
      }
      r.target_in_trash=item["target_placement"]=="trash";
      auto changed=action=="copy" ? [&]() -> Result<repository::ChangeResult> {
        auto copied=catalog.library().assets().copy_backup(r,item["new_asset_id"].get<std::string>());
        if(!copied)return copied.error();
        return std::move(copied->change);
      }() : catalog.library().assets().restore_backup(r);
      if(!changed) {
        out.status=Status::partial;item["result"]="failed";item["problem"]={{"message_id",changed.error().message_id},{"code",std::string(errc_name(changed.error().code))}};
        out.diagnostics.push_back(Error(changed.error()).with_severity(Severity::warning));log_asset(item);continue;
      }
      const auto next=changed->ref.asset_id;actual[id]=next;item["result"]="restored";item["restored_asset_id"]=next;item["revision_after"]=changed->revision;
      if(r.expected_unreadable) {
        item["result"]="replaced";item["replaced_unreadable"]=true;
        item["preserved"]=changed->commit->preserved;item["preserve"]=changed->commit->preserve_kind;
      }
      log_asset(item);
      auto after=guard<void>([&]{hit(options,Point::restore_asset,target);});
      if(!after){out.status=Status::partial;out.diagnostics.push_back(Error(after.error()).with_severity(Severity::warning));}
    }
    mark(options,"assets.applied");
    if(options.with_userdata) {
      // The dry-run userdata plan is replaced by the final one; until then it is
      // kept as compact text (T-056) and restored only if the final merge fails,
      // so the document of a failed merge stays as before. The key keeps its place.
      std::optional<std::string> dry_userdata;
      if(out.value.contains("userdata")){dry_userdata=out.value["userdata"].dump();out.value["userdata"]=Json(nullptr);}
      merge.asset_ids=actual;merge.dry_run=false;
      // Relations are limited to the asset identities that really exist now:
      // the assets present before the run plus those this run published.
      merge.present_assets=std::move(*present_before);
      for(const auto& [old_id,next]:actual){(void)old_id;merge.present_assets.insert(next);}
      auto merged=library::merge_userdata(catalog.library().database(library::DatabaseKind::userdata),checked.database,merge);
      if(!merged){
        if(dry_userdata)out.value["userdata"]=Json::parse(*dry_userdata);
        out.status=Status::partial;out.diagnostics.push_back(Error(merged.error()).with_severity(Severity::warning));out.value["userdata_error"]=merged.error().message_id;
      }
      else {
        merge_result(out,*merged);
        if(out.status==Status::refused || out.status==Status::invalid_arguments)out.status=Status::partial;
        if(merged->committed)log_merge(catalog,out,root,*merged);
      }
    }
    mark(options,"assets.userdata_merged");
    out.diagnostics.insert(out.diagnostics.end(),catalog.operation_warnings().begin(),catalog.operation_warnings().end());
    return out;
  });
}
} // namespace
Result<Outcome> restore_assets(const detail::Path& root, const detail::Path& target, const RestoreAssetsOptions& options) {
  return restore_assets_impl(root, target, nullptr, options);
}
Result<Outcome> restore_assets(const detail::Path& root, catalog::Catalog& owner, const RestoreAssetsOptions& options) {
  return restore_assets_impl(root, owner.library().root(), &owner, options);
}
Result<Outcome> restore_reviewed(const detail::Path& root, catalog::Catalog& owner,
                                  const RestoreAssetsOptions& options, RestoreReview& review) {
  return restore_assets_impl(root, owner.library().root(), &owner, options, &review);
}
} // namespace am::backup
