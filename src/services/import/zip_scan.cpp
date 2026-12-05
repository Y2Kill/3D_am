#include "am/services/import/zip_support.hpp"
#include "am/storage/archive/input_archive.hpp"
#include "am/services/import/exclusion_rules.hpp"
#include "am/foundation/signature.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "detail.hpp"
#include <algorithm>
#include <iomanip>
#include <set>
#include <sstream>

namespace am::import {
using J=PlanJson;
PlanLimits snapshot_import_limits(const ImportProfile& profile) {
  // Missing optional profile settings inherit the existing default.toml hypotheses.
  PlanLimits out{100000,214748364800ULL,3600,107374182400ULL,200,3};
  const auto& p=profile.settings;
  if(p.contains("nested")) out.max_depth=p.at("nested").value("max_depth",out.max_depth);
  if(!p.contains("limits")) return out;
  const auto& l=p.at("limits");
  out.max_entries=l.value("max_entries",out.max_entries);
  out.max_unpacked_bytes=l.value("max_unpacked_bytes",out.max_unpacked_bytes);
  out.max_seconds_per_container=l.value("max_seconds_per_container",out.max_seconds_per_container);
  out.max_temp_bytes=l.value("max_temp_bytes",out.max_temp_bytes);
  out.max_ratio=l.value("max_ratio",out.max_ratio);
  return out;
}
archive::ZipInputLimits archive_limits(const PlanLimits& p) {
  archive::ZipInputLimits out;
  out.zip.max_entries=p.max_entries;
  out.max_unpacked_bytes=p.max_unpacked_bytes;
  out.max_ratio=p.max_ratio;
  out.max_seconds_per_container=std::chrono::duration<long double>(static_cast<long double>(p.max_seconds_per_container));
  out.max_temp_bytes=p.max_temp_bytes;
  // Plans before v3 never expand nested archives; their records keep depth 1.
  out.max_depth=p.max_depth?p.max_depth:1;
  return out;
}
std::shared_ptr<archive::ZipInputJob> scan_archive_job(const ScanRequest& r) {
  archive::ZipInputHooks hooks;
  hooks.clock=r.hooks.archive_clock; hooks.cancelled=r.cancelled;hooks.on_hash=r.hooks.on_archive_hash;
  hooks.on_temporary_bytes=r.hooks.on_archive_temporary;
  hooks.on_open=[&r](const auto& path) {
    if(r.hooks.before_io) detail::take(r.hooks.before_io(path,ScanIo::zip_probe));
    if(r.hooks.on_open) r.hooks.on_open(path,false);
  };
  hooks.before_read=[&r](const auto& path,auto index)->Result<void> {
    if(r.hooks.on_archive_read) r.hooks.on_archive_read(path,index);
    if(r.hooks.before_io) return r.hooks.before_io(path,ScanIo::header);
    return {};
  };
  return std::make_shared<archive::ZipInputJob>(archive_limits(snapshot_import_limits(r.profile)),std::move(hooks));
}
J effective_archive_limits(const PlanLimits& p,const archive::ZipInputJob& job) {
  const auto& l=job.limits();
  auto item=[](J value,std::string source) { return J{{"value",std::move(value)},{"source",std::move(source)}}; };
  return {{"max_entries",item(std::to_string(l.zip.max_entries),p.max_entries>l.zip.max_entries?"unconditional":"plan")},
    {"max_unpacked_bytes",item(std::to_string(l.max_unpacked_bytes),p.max_unpacked_bytes>l.max_unpacked_bytes?"unconditional":"plan")},
    {"max_ratio",item(l.max_ratio,"plan")},
    {"max_seconds_per_container",item(std::to_string(p.max_seconds_per_container),"plan")},
    {"max_temp_bytes",item(std::to_string(l.max_temp_bytes),"plan")},
    {"max_depth",item(std::to_string(l.max_depth),p.max_depth>l.max_depth?"unconditional":"plan")},
    {"max_directory_bytes",item(std::to_string(l.zip.max_directory_bytes),"unconditional")},
    {"max_name_bytes",item(std::to_string(l.zip.max_name_bytes),"unconditional")},
    {"max_entry_bytes",item(std::to_string(l.zip.max_entry_bytes),"unconditional")},
    {"manifest_bytes",item(std::to_string(manifest::CodecLimits{}.max_bytes),"unconditional")}};
}
J archive_limit_problem(const PlanLimits& p,const archive::ZipInputJob& job) {
  const auto name=job.exceeded_limit();
  const auto limits=effective_archive_limits(p,job);
  J result{{"code","limit_exceeded"},{"message_id","am.import.archive.limit_exceeded"},{"limit",name}};
  if(limits.contains(name)) { result["effective_value"]=limits.at(name).at("value"); result["source"]=limits.at(name).at("source"); }
  return result;
}
TempArea::TempArea(const std::filesystem::path& library)
  : path(library/".am"/".am-tmp"/"import"/Uuid::v4().to_string()) {}
TempArea::~TempArea() {
  std::error_code ignored;
  // The shared parent stays: a concurrent scan or attempt may be creating its own area in it.
  std::filesystem::remove_all(path,ignored);
}
bool specialized_zip_hint(std::string_view path,std::string_view detected) {
  if(detected!="archive.zip") return false;
  const auto folded=unicode::path_collision_key(path);
  // T-028 currently recognizes only 3MF among specialized ZIP containers.
  return folded.ends_with(".3mf");
}
namespace {
bool input_container(std::string_view kind) {return kind=="archive.zip" || kind=="archive.rar4" || kind=="archive.rar5" || kind=="archive.7z";}
std::string number(std::size_t n) { std::ostringstream s; s<<'a'<<std::setw(8)<<std::setfill('0')<<n; return s.str(); }
std::string crc(std::uint32_t n) { std::ostringstream s; s<<std::hex<<std::setw(8)<<std::setfill('0')<<n; return s.str(); }
void reason(J& candidate,const std::string& value) {
  auto& reasons=candidate["reasons"];
  if(std::find(reasons.begin(),reasons.end(),J(value))==reasons.end()) reasons.push_back(value);
}
J issue(std::string code) { return {{"code",code},{"message_id",std::string("am.")+"import.archive."+code}}; }
}
namespace {
// Shared state of one scan's archive inventory, including nested archives (plan v3).
struct Inventory {
  ImportPlan& plan;
  const ScanRequest& request;
  std::shared_ptr<archive::ZipInputJob> job;
  PlanLimits limits;
  ExclusionEngine engine;
  std::vector<std::string> enabled;
  std::string action;           // [nested] action: expand, preserve, exclude; empty means ask
  std::uint64_t max_depth=1;    // effective, already lowered to the unconditional ceiling
  std::filesystem::path temp_dir;
  std::map<std::string,std::vector<J>> decisions;     // by top-level node id
  std::map<std::string,std::set<std::string>> reasons; // by top-level node id
  std::map<std::string,bool> guessed;                  // heuristic names anywhere under a top-level node
  Inventory(ImportPlan& p,const ScanRequest& r,std::shared_ptr<archive::ZipInputJob> j,PlanLimits l)
    :plan(p),request(r),job(std::move(j)),limits(l) {}

  void hit(const std::string& name) {
    plan.value["scan"]["completeness"]="incomplete";
    auto& list=plan.value["scan"]["limits_hit"];
    if(!name.empty() && std::find(list.begin(),list.end(),J(name))==list.end()) list.push_back(name);
  }
  J nested_summary(const std::string& entry,std::uint64_t depth) {
    return {{"entry",entry},{"depth",depth},{"container","zip"},{"status","unreadable"},{"entry_count",0},{"name_encodings",J::array()},
      {"zip64",false},{"comment_length",0},{"encrypted_entries",0},{"unsupported_entries",0}};
  }
  // Records the outcome of a failed listing in the archive summary at `at`.
  void failed(std::size_t at,const Error& error) {
    auto& summary=plan.value["archives"][at];
    auto code=std::string("archive_")+std::string(archive::zip_input_failure_kind(error));
    if(error.message_id=="am.archive.encrypted")code="encrypted_headers";
    if(error.message_id=="am.archive.volume_missing")code="volume_missing";
    if(error.message_id=="am.archive.volume_order")code="volume_order";
    if(error.message_id=="am.archive.encrypted_headers")code="encrypted_headers";
    if(error.message_id=="am.archive.host_unavailable" || error.message_id=="am.archive.engine_mismatch" || error.message_id=="am.archive.engine_unavailable")code="archive_host_unavailable";
    summary["problem"]={{"code",code},{"message_id",error.message_id}};
    if(!job->exceeded_limit().empty()) { summary["status"]="limit_exceeded"; summary["problem"]=archive_limit_problem(limits,*job); }
  }
  void list(archive::InputArchive& zip,std::size_t at,const std::string& key,const std::string& top,
            std::vector<archive::InputArchive> ancestors,std::uint64_t depth);
};
void Inventory::list(archive::InputArchive& zip,std::size_t at,const std::string& key,const std::string& top,
                     std::vector<archive::InputArchive> ancestors,std::uint64_t depth) {
  {
    auto& summary=plan.value["archives"][at];
    summary["status"]="listed"; summary["entry_count"]=zip.entries().size();
    summary["container"]=zip.container();
    if(!zip.host()) {summary["zip64"]=zip.summary().zip64; summary["comment_length"]=zip.summary().comment_length;}
    else {
      summary.erase("zip64");summary.erase("comment_length");summary["solid"]=zip.host_summary()->solid;
      if(zip.container()=="7z")summary["tail_bytes"]=std::to_string(zip.host_summary()->tail_bytes);
    }
  }
  auto sampled=zip.prepare_samples();
  bool samples_limited=false;
  if(!sampled) {
    if(job->exceeded_limit().empty()) throw sampled.error();
    samples_limited=true;hit(job->exceeded_limit());reasons[top].insert("archive_limit_exceeded");
  }
  for(const auto& e:zip.entries()) {
    const auto& info=e.info;
    const auto id=number(plan.value["archive_entries"].size()+1);
    const auto kind=info.kind==asset_zip::EntryKind::regular?"file":info.kind==asset_zip::EntryKind::directory?"directory":info.kind==asset_zip::EntryKind::symlink?"symlink":"other";
    J entry{{"id",id},{"archive",key},{"index",info.index},{"path",e.path},{"path_raw",detail::hex(std::as_bytes(std::span(info.raw_name.data(),info.raw_name.size())))},
      {"name_encoding",e.name_encoding},{"encoding_exact",e.encoding_exact},{"kind",kind},{"size",std::to_string(info.uncompressed_size)},
      {"compressed_size",std::to_string(info.compressed_size)},{"crc32",crc(info.crc32)},{"method",info.method},{"encrypted",info.encrypted},
      {"detected","unknown"},{"status","available"}};
    if(zip.host()) {
      entry.erase("method");entry["method_name"]=e.method_name;entry.erase("detected");
      if(e.name_encoding!="rar4(engine-default)")entry.erase("path_raw");
      if(!e.compressed_size_known)entry.erase("compressed_size");
      if(!e.crc32_known)entry.erase("crc32");
    }
    if(e.encoding_confidence) entry["encoding_confidence"]=*e.encoding_confidence;
    if(!e.problem_code.empty()) entry["problem"]=issue(e.problem_code);
    {
      auto& summary=plan.value["archives"][at];
      auto& encodings=summary["name_encodings"];
      if(std::find(encodings.begin(),encodings.end(),J(e.name_encoding))==encodings.end()) encodings.push_back(e.name_encoding);
      if(e.name_encoding.ends_with("(heuristic)")) guessed[top]=true;
      if(info.encrypted) summary["encrypted_entries"]=summary["encrypted_entries"].get<std::uint64_t>()+1;
      if(!zip.host() && info.method!=0 && info.method!=8) summary["unsupported_entries"]=summary["unsupported_entries"].get<std::uint64_t>()+1;
    }
    std::optional<FileKind> detected;
    if(info.kind==asset_zip::EntryKind::regular) {
      if(info.encrypted) { entry["status"]="unavailable"; entry["problem"]=issue("encrypted_unsupported"); }
      else if(!zip.host() && info.method!=0 && info.method!=8) { entry["status"]="unavailable"; entry["problem"]=issue("method_unsupported"); }
      else if(job->exceeded_limit().empty()) {
        auto sample=zip.sample(info.index,kSignatureProbeBytes);
        if(sample && (!zip.host() || !sample->empty())) {
          detected=detect_kind(std::span(reinterpret_cast<const std::uint8_t*>(sample->data()),sample->size()),info.uncompressed_size);
          entry["detected"]=std::string(to_string(*detected));
        } else if(!sample) {
          if(sample.error().code==Errc::cancelled) throw sample.error();
          entry["status"]="unavailable";
          entry["problem"]={{"code",sample.error().code==Errc::corrupt_data?"entry_corrupt":"read_failed"},{"message_id",sample.error().message_id}};
        }
      }
    }
    if(!job->exceeded_limit().empty() && !samples_limited) {
      auto& summary=plan.value["archives"][at];
      summary["status"]="limit_exceeded"; summary["problem"]=archive_limit_problem(limits,*job);
      entry["status"]="unavailable"; entry["problem"]=summary["problem"];
    }
    J decision{{"archive_entry",id},{"decision","include"}};
    // The parent's decision keeps its place ahead of the records of a nested archive listed below.
    const auto slot=decisions[top].size(); decisions[top].emplace_back();
    std::optional<std::size_t> nested_at;
    bool entry_written=false;
    if(info.kind==asset_zip::EntryKind::symlink || info.kind==asset_zip::EntryKind::special) {
      decision["decision"]="skip"; decision["explanation_id"]=info.kind==asset_zip::EntryKind::symlink?"link_not_followed":"special_not_materialized";
    } else {
      // Exclusion rules run before any nested container is considered (ADR-0011).
      const auto rule=engine.evaluate({e.path,info.uncompressed_size,detected},enabled);
      if(rule.confidence!=Confidence::none) {
        decision["rule_id"]=rule.rule_id; decision["confidence"]=rule.confidence==Confidence::certain?"certain":"probable";
        decision["decision"]=rule.confidence==Confidence::certain?"exclude":"ask"; decision["explanation_id"]=rule.explanation_id;
      }
      if(decision["decision"]!="exclude" && detected && is_archive(*detected)) {
        const bool specialized=specialized_zip_hint(e.path,entry.value("detected",std::string{}));
        // T-032 p. 8: a 3MF is verified by its central directory only, with the nested-archive access and limits.
        std::optional<archive::InputArchive> unverified;  // opened 3MF without a model part, listed below
        bool verified=false;
        if(specialized && !decision.contains("rule_id") && decision["decision"]=="include" && entry["status"]=="available" &&
           e.path_problem.empty() && depth<max_depth && ((!zip.host() && info.method==0) || !temp_dir.empty())) {
          auto opened=zip.open_nested(info.index,temp_dir,{},std::string(to_string(*detected)).substr(8));
          if(opened) {
            const auto model=unicode::path_collision_key("3D/3dmodel.model");
            const auto& records=opened->entries();
            verified=std::any_of(records.begin(),records.end(),[&](const auto& r) {
              return r.info.kind==asset_zip::EntryKind::regular && unicode::path_collision_key(r.path)==model;
            });
            if(!verified) unverified=std::move(*opened);
          } else if(opened.error().code==Errc::cancelled) throw opened.error();
          else if(!job->exceeded_limit().empty()) {
            // The sticky limit ends this archive even when the 3MF is its last record.
            hit(job->exceeded_limit());
            auto& summary=plan.value["archives"][at];
            summary["status"]="limit_exceeded"; summary["problem"]=archive_limit_problem(limits,*job);
          }
        }
        if(verified) {
          decision["confidence"]="certain"; decision["explanation_id"]="specialized_container_verified";
        } else if(specialized && !unverified) {
          // Unreadable here (no temporary area, depth, limit, damage): the T-031 outcome stays.
          decision["confidence"]="probable"; decision["explanation_id"]="specialized_container_unverified";
        } else if(decision.contains("rule_id")) {
          // A probable exclusion rule asks first; its explanation stays visible.
        } else if(!specialized && action=="preserve") {
          decision["explanation_id"]="nested_archive_profile_preserve";
        } else if(!specialized && action=="exclude") {
          decision["decision"]="exclude"; decision["explanation_id"]="nested_archive_profile_exclude";
        } else if(decision["decision"]=="include" && entry["status"]=="available" && e.path_problem.empty()) {
          decision["decision"]="ask";
          if(depth>=max_depth) { decision["explanation_id"]="nested_archive_depth_limit"; hit("max_depth"); reasons[top].insert("nested_archive_depth_limit"); }
          else if((zip.host() || info.method!=0 || *detected!=FileKind::zip) && temp_dir.empty()) {
            decision["explanation_id"]="nested_archive_temp_unavailable"; hit({}); reasons[top].insert("nested_archive_temp_unavailable");
          } else {
            std::optional<archive::InputArchive> nested;
            std::optional<Error> problem;
            std::optional<std::string> digest;
            if(unverified) {
              if(auto hashed=unverified->sha256()) { digest=*hashed; nested=std::move(*unverified); }
              else problem=hashed.error();
            } else if(auto opened=zip.open_nested(info.index,temp_dir,{},std::string(to_string(*detected)).substr(8))) {
              if(auto hashed=opened->sha256()) { digest=*hashed; nested=std::move(*opened); }
              else problem=hashed.error();
            } else problem=opened.error();
            if(problem && problem->code==Errc::cancelled) throw *problem;
            auto lineage=ancestors;lineage.push_back(zip);
            bool cycle=false;
            if(nested && digest)for(const auto& ancestor:lineage)
              if(!ancestor.multiple() && ancestor.size()==nested->size() && detail::take(ancestor.sha256())==*digest) {cycle=true;break;}
            if(cycle) {
              // A cycle is never expanded, so its content stays unlisted: the scan is incomplete (T-032).
              decision["explanation_id"]="nested_archive_cycle"; reasons[top].insert("nested_archive_cycle"); hit({});
            } else {
              auto child_summary=nested_summary(id,depth+1);
              const auto child_container=std::string(to_string(*detected)).substr(8);
              child_summary["container"]=child_container;
              if(child_container!="zip") {child_summary.erase("zip64");child_summary.erase("comment_length");child_summary["solid"]=false;if(child_container=="7z")child_summary["tail_bytes"]="0";}
              plan.value["archives"].push_back(std::move(child_summary));
              nested_at=plan.value["archives"].size()-1;
              if(nested) {
                auto& summary=plan.value["archives"][*nested_at];
                summary["sha256"]=*digest; summary["access"]=nested->temporary()?"temp":"range";
              } else {
                failed(*nested_at,*problem);
                if(problem->message_id=="am.archive.volume_missing")decision["explanation_id"]="nested_volume_set_unsupported";
                hit(job->exceeded_limit());
              }
              // A 3MF without a model part asks: keep it as a file or expand it.
              if(!problem || problem->message_id!="am.archive.volume_missing")decision["explanation_id"]=specialized?"specialized_container_unverified":"nested_archive_expandable";
              if(nested) {
                plan.value["archive_entries"].push_back(entry); entry_written=true;
                list(*nested,*nested_at,id,top,std::move(lineage),depth+1);
                if(!specialized && action=="expand" &&plan.value["archives"][*nested_at]["status"]=="listed") {
                  decision["decision"]="expand"; decision["explanation_id"]="nested_archive_profile_expand";
                }
              }
            }
          }
        } else if(decision["decision"]!="exclude") {
          decision["decision"]="ask"; decision["explanation_id"]="nested_archive_expandable";
        }
      }
      if(!e.path_problem.empty()) { decision["decision"]="ask"; decision["explanation_id"]=e.path_problem; }
      if(entry["status"]=="unavailable" && decision["decision"]!="exclude") decision["decision"]="ask";
    }
    if(nested_at && plan.value["archives"][*nested_at]["status"]!="listed") hit(job->exceeded_limit());
    decisions[top][slot]=std::move(decision);
    // A listed nested archive already wrote its parent record before its own records.
    if(!entry_written) plan.value["archive_entries"].push_back(std::move(entry));
  }
}
} // namespace
Result<void> inventory_zip_entries(ImportPlan& plan,const ScanRequest& request,std::shared_ptr<archive::ZipInputJob> job) {
  try {
    const auto& nodes=plan.value.at("nodes");
    if(std::none_of(nodes.begin(),nodes.end(),[](const auto& n){return input_container(n.value("detected",std::string{}));}) &&
       std::none_of(plan.value["candidates"].begin(),plan.value["candidates"].end(),[](const auto& c){return !c["volume_sets"].empty();})) return {};
    auto view=detail::take(parse_plan_view(serialize_plan(plan)));
    std::map<std::string,archive::InputArchive> opened_prefixes;
    std::map<std::string,Error> opening_errors;
    auto open=[&](const std::vector<std::filesystem::path>& paths,bool engine=true) {
      if(engine && request.hooks.on_archive_open) request.hooks.on_archive_open(paths);
      return archive::InputArchive::open(paths,job,request.hooks.archive_host);
    };
    // Commit a partition only after the whole hypothesis has been considered.
    // Each successful opening is reused below; no prefix is opened twice.
    for(std::size_t ci=0;ci<view.candidates().size();++ci) {
      const auto& candidate=view.candidates()[ci];
      if(candidate.kind==CandidateKind::ready_asset)continue;
      auto& changed=plan.value["candidates"][ci];
      J inputs=J::array(),sets=J::array();
      for(const auto& input:changed["inputs"]) {
        const auto set_id=input["objects"].size()==1?input["objects"][0].value("volume_set",std::string{}):std::string{};
        const auto set=std::find_if(candidate.volume_sets.begin(),candidate.volume_sets.end(),[&](const auto& s){return s.id==set_id;});
        if(set==candidate.volume_sets.end()) {inputs.push_back(input);continue;}
        const auto original=*std::find_if(changed["volume_sets"].begin(),changed["volume_sets"].end(),[&](const auto& s){return s["id"]==set_id;});
        const auto& head=view.nodes()[set->members.front()];
        if(set->scheme!="copy_suffix" || !input_container(head.detected) ||
           std::any_of(set->members.begin(),set->members.end(),[&](auto n){return !view.nodes()[n].available;})) {
          inputs.push_back(input);sets.push_back(original);continue;
        }
        J parts=J::array(),subsets=J::array();
        std::map<std::string,archive::InputArchive> readers;
        std::map<std::string,Error> errors;
        bool unavailable=false,single=false;
        for(std::size_t i=0;i<set->members.size();) {
          const auto& first=view.nodes()[set->members[i]];
          const bool engine=first.detected=="archive.rar4" || first.detected=="archive.rar5" || first.detected=="archive.7z";
          std::size_t used=1;
          bool failed=false;
          if(engine) {
            std::vector<std::filesystem::path> sources;
            for(std::size_t j=i;j<set->members.size();++j) {
              const auto& member=view.nodes()[set->members[j]];
              // A recognized foreign signature ends this possible prefix.
              // Signature-less continuations of a split 7z must remain available.
              if(j!=i && !member.detected.empty() && member.detected!="unknown" &&
                 member.detected!="archive.rar4" && member.detected!="archive.rar5" && member.detected!="archive.7z")break;
              sources.push_back(detail::take(source_path(view,member)));
            }
            auto result=open(sources);
            if(!result) {
              if(result.error().code==Errc::cancelled)return result.error();
              if(result.error().message_id=="am.archive.host_unavailable") {
                opening_errors.insert_or_assign(head.id,result.error());unavailable=true;break;
              }
              errors.insert_or_assign(first.id,result.error());failed=true;used=set->members.size()-i;
            } else {
              used=result->host_summary()->used_volumes;
              detail::take(result->narrow_to_used(used));
              readers.emplace(first.id,std::move(*result));
            }
          }
          auto part=input;
          part["id"]=input["id"].get<std::string>()+".split."+std::to_string(i);
          if(used==1 && !failed) {
            single=true;
            part["kind"]=input_container(first.detected)?"archive":"file";
            part["objects"]=J::array({{{"node",first.id}}});
          } else {
            auto subset=original;
            const auto id=set_id+".split."+std::to_string(i);
            subset["id"]=id;subset["members"]=J::array();subset["confirmed"]=false;
            for(std::size_t j=i;j<i+used;++j)subset["members"].push_back(view.nodes()[set->members[j]].id);
            subsets.push_back(std::move(subset));
            part["objects"]=J::array({{{"volume_set",id}}});
          }
          parts.push_back(std::move(part));i+=used;
        }
        if(unavailable) {inputs.push_back(input);sets.push_back(original);continue;}
        for(auto& part:parts)inputs.push_back(std::move(part));
        for(auto& subset:subsets)sets.push_back(std::move(subset));
        opened_prefixes.merge(readers);opening_errors.merge(errors);
        if(single)reason(changed,"volume_hint_rejected");
      }
      changed["inputs"]=std::move(inputs);changed["volume_sets"]=std::move(sets);
    }
    view=detail::take(parse_plan_view(serialize_plan(plan)));
    std::set<std::size_t> ready,volumes;
    for(const auto& c:view.candidates()) {
      if(c.kind==CandidateKind::ready_asset) for(const auto& in:c.inputs) for(const auto& o:in.objects) if(o.node) ready.insert(*o.node);
      for(const auto& v:c.volume_sets) volumes.insert(v.members.begin(),v.members.end());
    }
    Inventory inv{plan,request,job,*view.limits()};
    inv.enabled=request.profile.settings.value("exclusions",J::object()).value("rules",inv.engine.rule_ids());
    const auto nested=request.profile.settings.value("nested",J::object());
    inv.action=nested.value("action",std::string{});
    if(inv.action=="extract") inv.action="expand";
    inv.max_depth=job->limits().max_depth;
    // Compressed nested records are unpacked only into the library's managed temporary area.
    std::optional<TempArea> area;
    if(request.library) { area.emplace(*request.library); inv.temp_dir=area->path; }
    std::map<std::string,std::size_t> summaries;
    for(std::size_t ni=0;ni<view.nodes().size();++ni) {
      const auto& node=view.nodes()[ni];
      if(node.kind!=NodeKind::file || !input_container(node.detected) || ready.contains(ni) || volumes.contains(ni)) continue;
      J summary{{"node",node.id},{"depth",1},{"container","zip"},{"status","unreadable"},{"entry_count",0},{"name_encodings",J::array()},
        {"zip64",false},{"comment_length",0},{"encrypted_entries",0},{"unsupported_entries",0}};
      std::optional<archive::InputArchive> zip;
      auto opened=opened_prefixes.contains(node.id)?Result<archive::InputArchive>(opened_prefixes.at(node.id)):
        node.available ? (opening_errors.contains(node.id)?Result<archive::InputArchive>(opening_errors.at(node.id)):
          open({detail::take(source_path(view,node))},node.detected!="archive.zip")) :
          Result<archive::InputArchive>(detail::error("am.import.node_unavailable",{},Errc::io_error));
      if(opened) zip=std::move(*opened);
      else if(opened.error().code==Errc::cancelled) return opened.error();
      if(zip) {
        // Specialized top-level ZIPs keep the T-028 marker and remain whole files.
        const auto specialized=!zip->host() && std::any_of(zip->entries().begin(),zip->entries().end(),[](const auto& e){return e.info.raw_name=="3D/3dmodel.model";});
        if(specialized && !zip->host()) {
          plan.value["nodes"][ni]["detected"]="project.3mf";
          for(auto& c:plan.value["candidates"]) for(auto& in:c["inputs"])
            if(in["kind"]=="archive" && in["objects"].size()==1 && in["objects"][0].value("node",std::string{})==node.id) in["kind"]="file";
          continue;
        }
      }
      if(node.detected!="archive.zip") {
        summary["container"]=node.detected.substr(8);summary.erase("zip64");summary.erase("comment_length");summary["solid"]=false;
        if(node.detected=="archive.7z")summary["tail_bytes"]="0";
      }
      plan.value["archives"].push_back(std::move(summary));
      const auto at=plan.value["archives"].size()-1;
      summaries[node.id]=at;
      if(!zip) inv.failed(at,opened.error());
      else inv.list(*zip,at,node.id,node.id,{},1);
      const auto& recorded=plan.value["archives"][at];
      if(recorded["status"]!="listed") plan.value["scan"]["completeness"]="incomplete";
      if(recorded["status"]=="limit_exceeded") inv.hit(job->exceeded_limit());
    }
    // A naming hint becomes a volume set only after the host validates its headers.
    for(std::size_t ci=0;ci<view.candidates().size();++ci) {
      const auto& candidate=view.candidates()[ci];auto& changed=plan.value["candidates"][ci];
      if(candidate.kind==CandidateKind::ready_asset)continue;
      for(std::size_t vi=0;vi<candidate.volume_sets.size();++vi) {
        const auto& set=candidate.volume_sets[vi];const auto& first=view.nodes()[set.members.front()];
        if(!input_container(first.detected))continue; // A naming hint without a supported signature stays unconfirmed (V-6).
        J summary{{"volume_set",set.id},{"depth",1},{"status","unreadable"},{"entry_count",0},{"name_encodings",J::array()},
          {"encrypted_entries",0},{"unsupported_entries",0},{"volumes",J::array()}};
        const bool supported=set.scheme!="zip_split" && (set.scheme!="split_numeric" || first.detected=="archive.7z") && first.detected!="archive.zip";
        summary["container"]=first.detected.substr(8);
        if(first.detected=="archive.zip") {summary["zip64"]=false;summary["comment_length"]=0;}
        else {summary["solid"]=false;if(first.detected=="archive.7z")summary["tail_bytes"]="0";}
        std::vector<std::filesystem::path> sources;
        const PlanNode* unavailable=nullptr;
        for(std::size_t i=0;i<set.members.size();++i) {
          const auto& n=view.nodes()[set.members[i]];
          if(!n.available && !unavailable)unavailable=&n;
          summary["volumes"].push_back({{"index",i},{"node",n.id},{"size",std::to_string(n.size.value_or(0))},{"used",false}});
          sources.push_back(detail::take(source_path(view,n)));
        }
        plan.value["archives"].push_back(std::move(summary));const auto at=plan.value["archives"].size()-1;summaries[first.id]=at;
        if(!supported)plan.value["archives"][at]["problem"]=issue("volume_set_unsupported");
        else if(unavailable)plan.value["archives"][at]["problem"]={{"code","source_unavailable"},
          {"message_id",unavailable->problem?unavailable->problem->message_id:"am.import.node_unavailable"}};
        else if(!set.missing_indices.empty())plan.value["archives"][at]["problem"]=issue("volume_missing");
        else {
          auto input=opened_prefixes.contains(first.id)?Result<archive::InputArchive>(opened_prefixes.at(first.id)):
            opening_errors.contains(first.id)?Result<archive::InputArchive>(opening_errors.at(first.id)):open(sources);
          if(!input) {if(input.error().code==Errc::cancelled)return input.error();inv.failed(at,input.error());}
          else {
            auto& recorded=plan.value["archives"][at];
            for(const auto& volume:input->host_summary()->volumes) {
              auto& v=recorded["volumes"][volume.index];v["used"]=volume.used;
              if(volume.first)v["first"]=*volume.first;
              if(volume.last)v["last"]=*volume.last;
            }
            changed["volume_sets"][vi]["confirmed"]=true;
            if(input->host_summary()->unused_volumes) {
              reason(changed,"volume_unused");
              if(std::find(changed["warnings"].begin(),changed["warnings"].end(),J("volume_unused"))==changed["warnings"].end())changed["warnings"].push_back("volume_unused");
            }
            inv.list(*input,at,set.id,first.id,{},1);
          }
        }
        if(plan.value["archives"][at]["status"]!="listed") {
          plan.value["scan"]["completeness"]="incomplete";
          const auto code=plan.value["archives"][at]["problem"].value("code",std::string{});
          reason(changed,code=="volume_missing"?"volume_set_incomplete":code=="volume_order"?"volume_set_order":code=="volume_set_unsupported"?code:"archive_unreadable");
        }
      }
      auto& reasons=changed["reasons"];
      if(!candidate.volume_sets.empty() || std::find(reasons.begin(),reasons.end(),J("volume_set_unconfirmed"))!=reasons.end()) {
        if(std::all_of(changed["volume_sets"].begin(),changed["volume_sets"].end(),[](const auto& v){return v["confirmed"]==true;}))
          reasons.erase(std::remove(reasons.begin(),reasons.end(),J("volume_set_unconfirmed")),reasons.end());
        // The old detector's sole ask was the unconfirmed naming hint.
        const bool other_ask=std::any_of(changed["entries"].begin(),changed["entries"].end(),[](const auto& e){return e["decision"]=="ask";}) ||
          std::find(changed["warnings"].begin(),changed["warnings"].end(),J("case_collision"))!=changed["warnings"].end();
        if(std::any_of(changed["volume_sets"].begin(),changed["volume_sets"].end(),[](const auto& v){return v["confirmed"]==false;}))changed["action"]="ask";
        else if(!other_ask && candidate.action!=CandidateAction::skip)changed["action"]="import";
      }
    }
    for(auto& c:plan.value["candidates"]) {
      if(c["kind"]=="ready_asset") continue;
      std::vector<J> additions;
      for(const auto& outer:c["entries"]) if(outer.contains("node")) {
        const auto id=outer["node"].get<std::string>();
        if(!summaries.contains(id)) continue;
        const auto& a=plan.value["archives"][summaries.at(id)];
        if(a["status"]!="listed" && outer["decision"]!="exclude") { c["action"]="ask"; reason(c,a["status"]=="limit_exceeded"?"archive_limit_exceeded":"archive_unreadable"); }
        for(const auto& entry:inv.decisions[id]) {
          additions.push_back(entry);
          if(entry["decision"]=="ask" && outer["decision"]!="exclude") c["action"]="ask";
        }
        // Encoding guesses are visible independently of include/exclude decisions.
        if(inv.guessed[id] && !inv.decisions[id].empty()) reason(c,"name_encoding_guessed");
        if(outer["decision"]!="exclude") for(const auto& r:inv.reasons[id]) reason(c,r);
      }
      for(auto& e:additions) c["entries"].push_back(std::move(e));
      if(c["inputs"].size()==1 && c["inputs"][0]["kind"]=="archive" && c["inputs"][0]["objects"].size()==1) {
        const auto id=c["inputs"][0]["objects"][0].value("node",std::string{});
        for(const auto& n:plan.value["nodes"]) if(n["id"]==id) {
          auto name=n["name"].get<std::string>(); const auto dot=name.rfind('.');
          if(dot!=std::string::npos) name.resize(dot);
          c["title_hint"]=name;
        }
      }
      if(c["inputs"].size()==1 && c["inputs"][0]["kind"]=="multivolume_archive" && c["volume_sets"].size()==1)
        c["title_hint"]=c["volume_sets"][0]["base"];
    }
    return {};
  } catch(const Error& e) { return e; }
  catch(const std::exception& e) { return detail::error("am.import.archive.scan_failed",e.what(),Errc::io_error); }
}
} // namespace am::import
