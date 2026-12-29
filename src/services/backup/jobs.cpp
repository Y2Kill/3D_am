#include "detail.hpp"
#include "am/jobs/executor.hpp"
#include "am/storage/db/operation_log.hpp"
#include <array>
#include <algorithm>

namespace am::backup {
namespace {
using namespace detail;
void diagnostics(Json& result,const Outcome& outcome) {
  result["exit_code"]=outcome.status==Status::success?0:3;
  if(!outcome.diagnostics.empty()) {
    result["diagnostics"]=Json::array();
    for(const auto& d:outcome.diagnostics)result["diagnostics"].push_back({{"code",std::string(errc_name(d.code))},{"message_id",d.message_id}});
  }
}
class BackupJob final : public jobs::JobHandler {
  catalog::Catalog& catalog_;
  jobs::ResourceManager& resources_;
  BackupOptions common_;
  std::optional<Json> published(const Json& parameters,jobs::JobContext& context) {
    if(!context.record().result_json)return {};
    const auto saved=Json::parse(*context.record().result_json);
    if(!saved.contains("checkpoint"))return {};
    const auto& cp=saved.at("checkpoint");
    const auto name=cp.at("target_name").get<std::string>();const auto component=from_u8(name);
    const auto prefix="am-backup-"+catalog_.library().config().library_id+"-";
    if(cp.at("kind")!="backup.publish"||!cp.at("result").is_object()||!name.starts_with(prefix)||
        name.find_first_of("/\\:")!=std::string::npos||component.filename()!=component||name=="."||name=="..")
      throw error(Errc::corrupt_data,"am.backup.checkpoint_invalid");
    const auto target=from_u8(parameters.at("to").get<std::string>())/component;
    const auto node=paths::node_info(target);
    if(!node){if(node.error().code==Errc::not_found)return {};throw node.error();}
    if(node->kind!=paths::NodeKind::directory||node->cloud_placeholder)
      throw error(Errc::conflict,"am.backup.checkpoint_invalid");
    CommonOptions checking=common_;checking.stop=context.stop();
    const auto digest=hash_file(target/"backup-manifest.json",checking);
    if(cp.at("manifest_sha256")!=digest.sha256||cp.at("manifest_size")!=digest.size)
      throw error(Errc::conflict,"am.backup.checkpoint_invalid");
    VerifyOptions options;static_cast<CommonOptions&>(options)=checking;
    const auto verified=take(verify(target,options));
    if(verified.status==Status::check_failed)throw error(Errc::corrupt_data,"am.backup.check_failed");
    const auto& manifest=verified.value;
    if(manifest.at("library_id")!=catalog_.library().config().library_id)
      throw error(Errc::conflict,"am.backup.checkpoint_invalid");
    auto result=cp.at("result");result["path"]=u8(target);diagnostics(result,verified);
    if(result.contains("epoch") && !result["epoch"].value("pause_complete",true)) {
      // The previous owner released its lock, but its final timing was lost.
      result["epoch"]["pause_complete"]=true;
      result["epoch"]["pause_ns"]=nullptr;
    }
    if(cp.contains("diagnostics"))for(const auto& original:cp.at("diagnostics")) {
      if(!result.contains("diagnostics"))result["diagnostics"]=Json::array();
      if(std::none_of(result["diagnostics"].begin(),result["diagnostics"].end(),[&](const auto& d){return d==original;}))result["diagnostics"].push_back(original);
    }
    db::LogQuery query;query.job_id=context.record().job_id;
    const auto rows=take(catalog_.operation_log().query(query));
    if(std::none_of(rows.begin(),rows.end(),[](const auto& row){return row.code=="backup";})) {
      db::LogEntry row;row.code="backup";row.level="info";row.job_id=context.record().job_id;
      row.message=Json{{"library_id",manifest["library_id"]},{"assets",manifest["assets"]},
        {"completeness",manifest["completeness"]},{"scheduled",parameters.at("scheduled")},{"resumed_after_publish",true}}.dump();
      row.detail_json=Json{{"target_path",u8(target)},{"epoch",result.value("epoch",Json::object())}}.dump();
      take(catalog_.operation_log().append(row));
    }
    return std::optional<Json>{std::in_place, std::move(result)};
  }
 public:
  BackupJob(catalog::Catalog& catalog,jobs::ResourceManager& resources,BackupOptions options)
      :catalog_(catalog),resources_(resources),common_(std::move(options)){}
  jobs::JobOutcome run(jobs::JobContext& context) override {
    try {
      const auto parameters=Json::parse(context.record().params_json);
      const auto destination=from_u8(parameters.at("to").get<std::string>());
      validate_destination(catalog_.library().root(),destination,true);
      if(auto previous=published(parameters,context))return jobs::JobOutcome::success(previous->dump());
      const auto media=repository::detect_media(destination);
      const auto kind=media.kind==repository::MediaKind::hdd?jobs::MediaKind::hdd:
        media.kind==repository::MediaKind::ssd?jobs::MediaKind::ssd:
        media.kind==repository::MediaKind::removable?jobs::MediaKind::removable:jobs::MediaKind::unknown;
      resources_.set_media(media.device_id,kind);
      const std::array request{jobs::ResourceRequest{jobs::ResourceKind::write,media.device_id}};
      auto lease=take(context.acquire(request));
      auto options=common_;options.stop=context.stop();options.job_id=context.record().job_id;
      options.include_trash=parameters.at("include_trash").get<bool>();options.verify_source=parameters.at("verify_source").get<bool>();
      options.scheduled=parameters.at("scheduled").get<bool>();options.enqueue_only=false;
      options.checkpoint=[&](const Json& value){return context.checkpoint(value.dump());};
      const auto original=options.hooks.progress;
      std::uint64_t asset=0,assets=0;
      options.hooks.progress=[&](std::string_view stage,std::uint64_t done,std::uint64_t total) {
        if(stage=="copy"){asset=done+1;assets=total;}
        contracts::JobProgress progress;progress.stage=stage;progress.done=done;progress.total=total;
        progress.unit=stage=="copy"?"assets":"bytes";
        if(stage=="copy_bytes")progress.stage="copy (assets "+std::to_string(asset)+"/"+std::to_string(assets)+")";
        context.report(progress);
        if(original)original(stage,done,total);
      };
      auto result=create(catalog_,destination,options);
      if(!result) {
        if(context.stop_reason()!=jobs::StopReason::none)return jobs::JobOutcome::interrupted();
        return jobs::JobOutcome::failure(result.error());
      }
      diagnostics(result->value,*result);
      return jobs::JobOutcome::success(result->value.dump());
    } catch(const Error& e) {
      if(context.stop_reason()!=jobs::StopReason::none)return jobs::JobOutcome::interrupted();
      return jobs::JobOutcome::failure(e);
    } catch(const std::bad_alloc&) {return jobs::JobOutcome::failure(error(Errc::resource_exhausted,"am.backup.out_of_memory"));}
    catch(const std::exception& e) {return jobs::JobOutcome::failure(error(Errc::invalid_argument,"am.backup.checkpoint_invalid",e.what()));}
    catch(...) {return jobs::JobOutcome::failure(error(Errc::internal,"am.backup.internal"));}
  }
};
}
Result<void> register_backup_jobs(jobs::HandlerRegistry& registry,catalog::Catalog& catalog,jobs::ResourceManager& resources,const BackupOptions& options) {
  return registry.add("library.backup",[&catalog,&resources,options](const auto&){return std::make_unique<BackupJob>(catalog,resources,options);});
}
} // namespace am::backup
