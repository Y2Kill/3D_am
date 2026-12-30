#include "detail.hpp"
#include <algorithm>

namespace am::backup {
namespace detail {
void refuse(Outcome& out, Error e, bool arguments) {
  out.status=arguments?Status::invalid_arguments:Status::refused;
  out.diagnostics.insert(out.diagnostics.begin(),std::move(e));
}
void merge_result(Outcome& out,library::UserdataMergeResult& merged) {
  // Counts and the not-transferred subset are taken first; the plan rows are
  // then moved, not copied, into the outcome (T-055: one plan in memory).
  Json tables=Json::object();
  Json not_transferred=Json::array();std::size_t decisions=0;
  for(const auto& row:merged.plan) {
    const auto table=row["table"].get<std::string>(),cls=row["class"].get<std::string>();
    if(!tables.contains(table))tables[table]={{"absent",0},{"identical",0},{"conflict",0},{"key_collision",0}};
    if(!tables[table].contains(cls))tables[table][cls]=0;
    tables[table][cls]=tables[table][cls].get<std::size_t>()+1;
    if(row["result"]=="key_collision")tables[table]["key_collision"]=tables[table]["key_collision"].get<std::size_t>()+1;
    if(row["result"]=="not_transferred") {
      not_transferred.push_back(row);
      if(row["table"]=="suggestion_decisions" && row["reason"]=="copy_identity")++decisions;
    }
  }
  out.value["userdata"]={{"rows",std::move(merged.plan)},{"inserted",merged.inserted},{"updated",merged.updated},{"committed",merged.committed}};
  merged.plan=Json::array();
  out.value["userdata"]["tables"]=std::move(tables);
  if(!not_transferred.empty())out.value["userdata"]["not_transferred"]=std::move(not_transferred);
  std::erase_if(out.diagnostics,[](const auto& e){return e.message_id=="am.backup.decisions_not_transferred";});
  if(decisions) {
    out.value["userdata"]["decisions_not_transferred"]=decisions;
    out.diagnostics.push_back(error(Errc::ok,"am.backup.decisions_not_transferred",std::to_string(decisions)).with_severity(Severity::info));
  }
  if(merged.unresolved)refuse(out,error(Errc::conflict,"am.backup.conflict"));
  else if(merged.confirmation_required)refuse(out,error(Errc::invalid_argument,"am.backup.confirmation_required"),true);
  else if(merged.partial && out.status==Status::success)out.status=Status::partial;
}
void log_merge(catalog::Catalog& catalog,Outcome& out,const Path& root,const library::UserdataMergeResult& merged) {
  db::LogEntry entry;entry.code="restore_userdata";entry.level=merged.partial?"warning":"info";
  entry.message=out.value["userdata"].dump();entry.detail_json=Json{{"backup_path",u8(root)}}.dump();
  const auto logged=catalog.operation_log().append(entry);
  if(!logged)out.diagnostics.push_back(Error(logged.error()).with_severity(Severity::warning));
}
} // namespace detail
namespace {
Result<Outcome> restore_userdata_impl(const detail::Path& root, const detail::Path& target,
                                    catalog::Catalog* owner, const RestoreUserdataOptions& options) {
  return detail::guard<Outcome>([&] {
    using namespace detail;
    if (owner && owner->library().mode() != library::Mode::read_write)
      throw error(Errc::read_only, "am.library.storage_read_only");
    stop(options);validate_destination(root,target,true);
    VerifyOptions checking;static_cast<CommonOptions&>(checking)=options;
    mark(options,"userdata.start");
    CheckedBackup checked;
    auto out=check_for_restore(root,target,checking,checked,nullptr,true);
    mark(options,"userdata.verified");
    // Only the library identity is needed; the parsed manifest is released at once (T-056).
    const auto library_id=checked.manifest["library_id"];
    checked.manifest=Json();
    mark(options,"userdata.manifest_loaded");
    out.status=Status::success;
    std::erase_if(out.diagnostics,[](const auto& e){return e.message_id=="am.backup.source_damaged";});
    out.value.erase("known_source_damage");
    std::optional<catalog::Catalog> opened;
    auto& catalog = writable_target(target, owner, opened, options);
    out.diagnostics.insert(out.diagnostics.end(),catalog.open_report().warnings.begin(),catalog.open_report().warnings.end());
    if(library_id!=catalog.library().config().library_id && !options.allow_other_library) {
      refuse(out,error(Errc::invalid_argument,"am.backup.foreign_library"),true);return out;
    }
    library::UserdataMergeOptions merge;merge.tables=options.tables;merge.on_conflict=options.on_conflict;
    merge.other_library = library_id != catalog.library().config().library_id;
    merge.yes=options.yes;merge.dry_run=options.dry_run;merge.stop=options.stop;merge.after_row=options.after_row;
    auto merged=library::merge_userdata(catalog.library().database(library::DatabaseKind::userdata),checked.database,merge);
    if(!merged){refuse(out,merged.error(),merged.error().code==Errc::invalid_argument);return out;}
    mark(options,"userdata.merged");
    merge_result(out,*merged);mark(options,"userdata.plan_stored");out.value["dry_run"]=options.dry_run;
    if(!options.dry_run && !merged->unresolved && !merged->confirmation_required)log_merge(catalog,out,root,*merged);
    if(options.dry_run && out.status==Status::partial){out.value["would_be_partial"]=true;out.status=Status::success;}
    return out;
  });
}
} // namespace
Result<Outcome> restore_userdata(const detail::Path& root, const detail::Path& target, const RestoreUserdataOptions& options) {
  return restore_userdata_impl(root, target, nullptr, options);
}
Result<Outcome> restore_userdata(const detail::Path& root, catalog::Catalog& owner, const RestoreUserdataOptions& options) {
  return restore_userdata_impl(root, owner.library().root(), &owner, options);
}
} // namespace am::backup
