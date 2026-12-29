#include <algorithm>
#include <iomanip>
#include <set>
#include <sstream>

#include "am/foundation/signature.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/import/exclusion_rules.hpp"
#include "am/services/import/project_3mf.hpp"
#include "am/services/import/research.hpp"
#include "am/services/import/zip_support.hpp"
#include "am/storage/archive/input_archive.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "detail.hpp"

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
namespace {
// The synchronous walker has one extracting context at a time. Settle it before
// switching contexts, rather than rescanning every earlier container per file.
void settle_research(ResearchScan& r) {
  if(!r.active)return;
  auto& b=r.budgets.at(r.active.get());
  const auto bytes=b.bytes-b.job->remaining()-b.padded_bytes;
  const auto temp=b.temp-b.job->temporary_remaining()-b.padded_temp;
  r.consumed_bytes=r.consumed_bytes-b.observed_bytes+bytes;
  r.temporary_bytes=r.temporary_bytes-b.observed_temp+temp;
  b.observed_bytes=bytes;b.observed_temp=temp;
}
}
std::shared_ptr<archive::ZipInputJob> scan_archive_job(const ScanRequest& r) {
  archive::ZipInputHooks hooks;
  hooks.clock=r.hooks.archive_clock; hooks.cancelled=[&r]{return r.stop.stop_requested() || (r.cancelled && r.cancelled());};hooks.on_hash=r.hooks.on_archive_hash;
  hooks.on_temporary_bytes=[&r](std::uint64_t n) {
    if(r.research && !r.research->bookkeeping) {
      settle_research(*r.research);
      r.research->peak_temp_bytes=std::max(r.research->peak_temp_bytes,r.research->temporary_bytes);
      if(r.hooks.on_archive_temporary)r.hooks.on_archive_temporary(r.research->temporary_bytes);
    } else if(!r.research && r.hooks.on_archive_temporary) {
      r.hooks.on_archive_temporary(n);
    }
  };
  hooks.on_open=[&r](const auto& path) {
    if(r.hooks.before_io) detail::take(r.hooks.before_io(path,ScanIo::zip_probe));
    if(r.hooks.on_open) r.hooks.on_open(path,false);
  };
  hooks.before_read=[&r](const auto& path,auto index)->Result<void> {
    if(r.research && r.research->bookkeeping) return {};
    if(r.hooks.on_archive_read) r.hooks.on_archive_read(path,index);
    if(r.hooks.before_io) return r.hooks.before_io(path,ScanIo::header);
    return {};
  };
  auto limits=archive_limits(snapshot_import_limits(r.profile));limits.archive_name_encoding=true;
  auto job=std::make_shared<archive::ZipInputJob>(limits,std::move(hooks));
  if(r.research) {
    if(r.research->budgets.empty())r.research->max_bytes=job->remaining();
    r.research->budgets.emplace(job.get(),ResearchScan::Budget{job,job->remaining(),job->temporary_remaining(),0,0,0,0});
  }
  return job;
}
Result<void> prepare_research_job(const ScanRequest& r,const std::shared_ptr<archive::ZipInputJob>& job) {
  if(!r.research)return {};
  auto& research=*r.research;
  auto at=research.budgets.find(job.get());
  if(at==research.budgets.end())return detail::error("am.internal",{},Errc::internal);
  settle_research(research);research.active=job;settle_research(research);
  auto& context=at->second;
  const auto other_bytes=research.consumed_bytes-context.observed_bytes;
  const auto other_temp=research.temporary_bytes-context.observed_temp;
  struct Reset {bool& flag;~Reset(){flag=false;}} reset{research.bookkeeping};
  research.bookkeeping=true;
  if(other_bytes>context.padded_bytes) {
    const auto n=other_bytes-context.padded_bytes;
    const auto before=job->remaining();
    auto charged=job->charge_archive({},0,n);
    context.padded_bytes+=before-job->remaining();
    if(!charged)return charged;
  }
  job->release_temporary(context.padded_temp);context.padded_temp=0;
  auto reserved=job->reserve_temporary(other_temp);
  if(reserved)context.padded_temp=other_temp;
  return reserved;
}
bool research_budget_exhausted(const ScanRequest& r) {
  if(!r.research || r.research->budgets.empty())return false;
  settle_research(*r.research);
  return r.research->consumed_bytes>=r.research->max_bytes;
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
  : path(library/".am"/".am-tmp"/"import"/Uuid::v4().to_string()) {
  std::filesystem::create_directories(paths::native(path.parent_path()));
  if (!std::filesystem::create_directory(paths::native(path)))
    throw detail::error("am.import.run.failed",{},Errc::io_error);
  auto marker=asset_zip::file_sink(path/".lease");
  if (!marker) {
    std::error_code ignored;
    std::filesystem::remove(paths::native(path),ignored);
    throw marker.error();
  }
  lease_=std::move(*marker);
}
TempArea::~TempArea() {
  lease_.reset();
  std::error_code ignored;
  // The shared parent stays: a concurrent scan or attempt may be creating its own area in it.
  std::filesystem::remove_all(paths::native(path),ignored);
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
J lookup_manifest(archive::InputArchive& input, std::stop_token stop) {
  const auto found = std::find_if(input.entries().begin(), input.entries().end(),
                                  [](const auto& e) { return e.path == "manifest.json"; });
  if (found == input.entries().end() || found->info.uncompressed_size > manifest::CodecLimits{}.max_bytes)
    throw detail::error("am.lookup.manifest_invalid", {}, Errc::corrupt_data);
  std::string text;
  auto report = detail::take(input.read_entries(
      {static_cast<std::uint32_t>(found->info.index)},
      [&](auto, std::span<const std::byte> bytes) -> Result<void> {
        if (bytes.size() > manifest::CodecLimits{}.max_bytes - text.size())
          return detail::error("am.lookup.manifest_invalid", {}, Errc::corrupt_data);
        text.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return {};
      },
      stop));
  for (const auto& entry : report.entries)
    if (entry.problem) throw *entry.problem;
  auto document = detail::take(manifest::parse_manifest(text));
  static auto validator = [] {
    std::string schema;
    for (auto part : manifest::published_schema_parts()) schema += part;
    return manifest::SchemaValidator::create(schema);
  }();
  if (!validator) throw validator.error();
  detail::take(validator->validate(document));
  auto hash = detail::take(asset_zip::Sha256::create());
  detail::take(hash.update(std::as_bytes(std::span(text))));
  const auto& value = document.known();
  J files = J::array();
  for (const auto& f : value.at("files"))
    if (f.at("size_bytes") != "0" && (f.at("origin_kind") == "imported" || f.at("origin_kind") == "user_added"))
      files.push_back({{"path", f.at("storage_path")}, {"size", f.at("size_bytes")}, {"sha256", f.at("sha256")}});
  return {{"asset", value.at("asset").at("id")},
          {"rev", value.at("asset").at("revision")},
          {"manifest_sha256", detail::hex(detail::take(hash.finish()))},
          {"files", std::move(files)}};
}
}
namespace {
// Shared state of one scan's archive inventory, including nested archives (plan v3).
struct Inventory {
  SourceInventory& plan;
  const ScanRequest& request;
  std::shared_ptr<archive::ZipInputJob> job;
  PlanLimits limits;
  ExclusionEngine engine;
  std::vector<std::string> enabled;
  std::string action;           // [nested] action: expand, preserve, exclude; empty means ask
  std::uint64_t max_depth=1;    // effective, already lowered to the unconditional ceiling
  std::filesystem::path temp_dir;
  std::optional<TempArea> area;
  bool can_unpack() const { return request.research ? !temp_dir.empty() : request.library.has_value(); }
  std::map<std::string,std::vector<J>> decisions;     // by top-level node id
  std::map<std::string,std::set<std::string>> reasons; // by top-level node id
  std::map<std::string,bool> guessed;                  // heuristic names anywhere under a top-level node
  std::set<std::string> useful_paths;
  bool ready_lookup = false;
  Inventory(SourceInventory& p,const ScanRequest& r,std::shared_ptr<archive::ZipInputJob> j,PlanLimits l)
    :plan(p),request(r),job(std::move(j)),limits(l) {
    enabled=request.profile.settings.value("exclusions",J::object()).value("rules",engine.rule_ids());
    action=request.profile.settings.value("nested",J::object()).value("action",std::string{});
    if (request.research) {
      action=request.research->lookup && request.research->level!=ResearchLevel::deep?"preserve":"expand";
      temp_dir=request.research->temporary;
    }
    if(action=="extract") action="expand";
    max_depth=job->limits().max_depth;
  }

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
    if(request.research)summary["status"]="unreadable";
    auto code=std::string("archive_")+std::string(archive::zip_input_failure_kind(error));
    if(error.message_id=="am.archive.encrypted")code="encrypted_headers";
    if(error.message_id=="am.archive.volume_missing")code="volume_missing";
    if(error.message_id=="am.archive.volume_order")code="volume_order";
    if(error.message_id=="am.archive.volume_name_invalid_utf8")code="volume_name_invalid_utf8";
    if(error.message_id=="am.import.source_changed")code="source_changed";
    if(error.message_id=="am.archive.encrypted_headers")code="encrypted_headers";
    if(error.message_id=="am.archive.host_unavailable" || error.message_id=="am.archive.engine_mismatch" || error.message_id=="am.archive.engine_unavailable")code="archive_host_unavailable";
    summary["problem"]={{"code",code},{"message_id",error.message_id}};
    if(!job->exceeded_limit().empty()) { summary["status"]="limit_exceeded"; summary["problem"]=archive_limit_problem(limits,*job); }
    else if(request.research && error.code==Errc::insufficient_space) {
      summary["status"]="limit_exceeded";summary["problem"]={{"code","limit_exceeded"},{"limit","insufficient_space"},{"message_id",error.message_id}};hit("insufficient_space");
    }
  }
  Result<archive::InputArchive> open_nested_checked(archive::InputArchive& zip,std::size_t index,std::string_view container) {
    if (!request.research && request.library && !area &&
        (zip.host() || zip.entries()[index].info.method!=0 || container!="zip")) {
      area.emplace(*request.library);
      temp_dir=area->path;
    }
    if (request.research && request.research->lookup && !temp_dir.empty())
      std::filesystem::create_directories(paths::native(temp_dir));
    if(request.research && !temp_dir.empty() && (zip.host() || zip.entries()[index].info.method!=0 || container!="zip")) {
      std::error_code ec;
      auto available=request.research->free_space?request.research->free_space(temp_dir):
        Result<std::uint64_t>(std::filesystem::space(paths::native(temp_dir.parent_path()),ec).available);
      if(ec)return detail::error("am.analyze.output_unavailable",{},Errc::io_error);
      if(!available)return available.error();
      if(zip.entries()[index].info.uncompressed_size>*available)return detail::error("am.import.archive.insufficient_space",{},Errc::insufficient_space);
    }
    return zip.open_nested(index,temp_dir,request.stop,container);
  }
  void list(archive::InputArchive& zip,std::size_t at,const std::string& key,const std::string& top,
            std::vector<archive::InputArchive> ancestors,std::uint64_t depth);
};
void Inventory::list(archive::InputArchive& zip,std::size_t at,const std::string& key,const std::string& top,
                     std::vector<archive::InputArchive> ancestors,std::uint64_t depth) {
  if(request.research) {
    auto prepared=prepare_research_job(request,job);
    if(!prepared) {failed(at,prepared.error());hit(job->exceeded_limit());return;}
  }
  {
    auto& summary=plan.value["archives"][at];
    summary["status"]="listed"; summary["entry_count"]=zip.entries().size();
    summary["container"]=zip.container();
    if(!zip.host() && !zip.entries().empty()) {
      const auto& guess=zip.entries().front().archive_encoding;
      if(guess && guess->legacy_count) {
        J encoding{{"basis",guess->exact?"valid_utf8":"heuristic"},{"exact",guess->exact},
          {"decision",guess->ask?"ask":"auto"},{"legacy_count",guess->legacy_count},{"alternatives",J::array()}};
        if(guess->chosen)encoding["chosen"]=text::codepage_name(*guess->chosen);
        if(!guess->exact)encoding["margin"]=guess->margin;
        for(const auto& alternative:guess->alternatives)
          encoding["alternatives"].push_back({{"encoding",text::codepage_name(alternative.codepage)},{"sample",alternative.sample}});
        summary["name_encoding"]=std::move(encoding);
        if(guess->ask)reasons[top].insert("name_encoding_ambiguous");
      }
    }
    if(!zip.host()) {summary["zip64"]=zip.summary().zip64; summary["comment_length"]=zip.summary().comment_length;}
    else {
      summary.erase("zip64");summary.erase("comment_length");summary["solid"]=zip.host_summary()->solid;
      if(zip.container()=="7z")summary["tail_bytes"]=std::to_string(zip.host_summary()->tail_bytes);
    }
  }
  auto sampled=zip.prepare_samples(request.stop);
  bool samples_limited=false;
  if(!sampled) {
    if(request.research && sampled.error().code!=Errc::cancelled && job->exceeded_limit().empty()) {
      failed(at,sampled.error());hit({});return;
    }
    if(job->exceeded_limit().empty()) throw sampled.error();
    samples_limited=true;hit(job->exceeded_limit());reasons[top].insert("archive_limit_exceeded");
    if(request.research)failed(at,sampled.error());
  }
  // One extraction call for a solid host archive; accepted hashes are published
  // only after the host's final size/CRC verdict for their entry.
  std::map<std::uint32_t, std::string> streamed;
  std::map<std::uint32_t, Error> stream_errors;
  std::map<std::uint32_t, J> streamed_images;
  const bool lookup = request.research && request.research->lookup;
  if (lookup && request.research->level == ResearchLevel::deep && zip.host() && job->exceeded_limit().empty()) {
    std::vector<std::uint32_t> selected;
    for (const auto& e : zip.entries()) {
      if (e.info.kind != asset_zip::EntryKind::regular || e.info.encrypted || !e.path_problem.empty() ||
          !e.info.uncompressed_size ||
          (ready_lookup && !useful_paths.contains(e.path) && !request.research->image_stream))
        continue;
      auto bytes = zip.sample(e.info.index, kSignatureProbeBytes);
      std::optional<FileKind> detected;
      if (bytes && !bytes->empty())
        detected = detect_kind(std::span(reinterpret_cast<const std::uint8_t*>(bytes->data()), bytes->size()),
                               e.info.uncompressed_size);
      if (engine.evaluate({e.path, e.info.uncompressed_size, detected}, enabled).confidence != Confidence::certain)
        selected.push_back(static_cast<std::uint32_t>(e.info.index));
    }
    std::map<std::uint32_t, asset_zip::Sha256> hashes;
    std::map<std::uint32_t, ResearchScan::ImageStream> image_streams;
    std::map<std::uint32_t, std::uint64_t> received, sizes;
    for (const auto& e : zip.entries()) sizes[static_cast<std::uint32_t>(e.info.index)] = e.info.uncompressed_size;
    auto extracted = zip.read_entries(
        selected,
        [&](auto index, std::span<const std::byte> bytes) -> Result<void> {
          auto it = hashes.find(index);
          if (it == hashes.end()) {
            auto created = asset_zip::Sha256::create();
            if (!created) return created.error();
            it = hashes.emplace(index, std::move(*created)).first;
          }
          auto updated = it->second.update(bytes);
          if (!updated) return updated;
          if (request.research->image_stream) {
            auto image = image_streams.find(index);
            if (image == image_streams.end())
              image = image_streams.emplace(index, request.research->image_stream()).first;
            auto consumed = image->second.write(bytes);
            if (!consumed) return consumed;
            received[index] += bytes.size();
            if (received[index] == sizes[index]) {
              auto result = image->second.finish();
              if (!result) return result.error();
              streamed_images[index] = std::move(*result);
              image_streams.erase(image);
            }
          }
          return {};
        },
        request.stop);
    if (!extracted) {
      if (extracted.error().code == Errc::cancelled) throw extracted.error();
      for (auto index : selected) stream_errors.emplace(index, extracted.error());
    } else
      for (const auto& result : extracted->entries) {
        if (result.problem)
          stream_errors.emplace(result.index, *result.problem);
        else if (auto it = hashes.find(result.index); it != hashes.end())
          streamed[result.index] = detail::hex(detail::take(it->second.finish()));
      }
  }
  for(const auto& e:zip.entries()) {
    const auto& info=e.info;
    const auto id=number(plan.value["archive_entries"].size()+1);
    const auto kind=info.kind==asset_zip::EntryKind::regular?"file":info.kind==asset_zip::EntryKind::directory?"directory":info.kind==asset_zip::EntryKind::symlink?"symlink":"other";
    J entry{{"id",id},{"archive",key},{"index",info.index},{"path",e.path},{"path_raw",detail::hex(std::as_bytes(std::span(info.raw_name.data(),info.raw_name.size())))},
      {"name_encoding",e.name_encoding},{"encoding_exact",e.encoding_exact},{"kind",kind},{"size",std::to_string(info.uncompressed_size)},
      {"compressed_size",std::to_string(info.compressed_size)},{"crc32",crc(info.crc32)},{"method",info.method},{"encrypted",info.encrypted},
      {"detected","unknown"},{"status","available"}};
    if (lookup) {
      entry["_legacy_ambiguous"] = e.legacy_name && e.archive_encoding && e.archive_encoding->ask;
      if (ready_lookup && !useful_paths.contains(e.path)) entry["_lookup_ignored"] = true;
    }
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
      if(e.name_encoding.ends_with("(heuristic)") && (!e.archive_encoding || !e.archive_encoding->ask)) guessed[top]=true;
      if(info.encrypted) summary["encrypted_entries"]=summary["encrypted_entries"].get<std::uint64_t>()+1;
      if(!zip.host() && info.method!=0 && info.method!=8) summary["unsupported_entries"]=summary["unsupported_entries"].get<std::uint64_t>()+1;
    }
    std::optional<FileKind> detected;
    if(info.kind==asset_zip::EntryKind::regular && (!request.research || e.path_problem.empty())) {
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
      if (lookup && rule.confidence == Confidence::probable) entry["_probable_exclusion"] = true;
      if (lookup && rule.confidence == Confidence::certain) entry["_lookup_excluded"] = true;
      if(rule.confidence!=Confidence::none) {
        decision["rule_id"]=rule.rule_id; decision["confidence"]=rule.confidence==Confidence::certain?"certain":"probable";
        if(request.research)decision["_rule_basis"]=rule.signature_confirmed?"signature":"name";
        decision["decision"]=rule.confidence==Confidence::certain?"exclude":"ask"; decision["explanation_id"]=rule.explanation_id;
        // A probable match is a report observation, not an exclusion or a user decision in analysis.
        if(request.research && rule.confidence==Confidence::probable)decision["decision"]="include";
      }
      if (request.research && request.research->level == ResearchLevel::deep && decision["decision"] != "exclude" &&
          (!entry.value("_lookup_ignored", false) || request.research->image_stream) &&
          info.kind == asset_zip::EntryKind::regular && e.path_problem.empty() && entry["status"] == "available" &&
          !info.encrypted) {
        auto deep=[&]()->Result<std::string> {
          if(zip.host()) {
            if (lookup) {
              const auto index = static_cast<std::uint32_t>(info.index);
              if (auto problem = stream_errors.find(index); problem != stream_errors.end()) return problem->second;
              if (auto digest = streamed.find(index); digest != streamed.end()) {
                if (auto image = streamed_images.find(index); image != streamed_images.end() && !image->second.empty())
                  entry["_image"] = image->second;
                return digest->second;
              }
              if (!info.uncompressed_size) {
                auto hash = asset_zip::Sha256::create();
                if (!hash) return hash.error();
                return detail::hex(detail::take(hash->finish()));
              }
              return detail::error("am.archive.entry_corrupt", {}, Errc::corrupt_data);
            }
            auto files=zip.materialize({static_cast<std::uint32_t>(info.index)},temp_dir,request.research->free_space,request.stop);
            if(!files)return files.error();
            for(const auto& result:files->report.entries)if(result.problem)return *result.problem;
            const auto file=files->files.find(static_cast<std::uint32_t>(info.index));
            if(file==files->files.end())return detail::error("am.archive.entry_corrupt",{},Errc::corrupt_data);
            return file->second->sha256();
          }
          auto opened=zip.open_entry(info.index,true);if(!opened)return opened.error();
          std::optional<ResearchScan::ImageStream> image;
          if (lookup && request.research->image_stream) image = request.research->image_stream();
          std::array<std::byte,65536> bytes{};
          for (;;) {
            auto read = opened->read(bytes);
            if (!read) return read.error();
            if (!*read) break;
            if (image) {
              auto consumed = image->write(std::span(bytes).first(*read));
              if (!consumed) return consumed.error();
            }
          }
          const auto verified=opened->verification();
          if(!verified || !verified->sha256)return detail::error("am.archive.entry_corrupt",{},Errc::corrupt_data);
          if (image) {
            auto result = image->finish();
            if (!result) return result.error();
            if (!result->empty()) entry["_image"] = std::move(*result);
          }
          return detail::hex(*verified->sha256);
        };
        auto digest=deep();
        if(digest)entry["sha256"]=*digest;
        else {
          if(digest.error().code==Errc::cancelled)throw digest.error();
          entry["status"]="unavailable";
          const auto code=digest.error().code==Errc::insufficient_space?"insufficient_space":
            digest.error().code==Errc::corrupt_data?"entry_corrupt":
            digest.error().code==Errc::unsupported?"method_unsupported":"read_failed";
          entry["problem"]={{"code",code},{"message_id",digest.error().message_id}};
          if(!job->exceeded_limit().empty()) {failed(at,digest.error());hit(job->exceeded_limit());}
          else if(digest.error().code==Errc::insufficient_space) {
            plan.value["archives"][at]["status"]="limit_exceeded";
            plan.value["archives"][at]["problem"]={{"code","limit_exceeded"},{"limit","insufficient_space"},{"message_id",digest.error().message_id}};
            hit("insufficient_space");
          } else {
            auto& summary=plan.value["archives"][at];summary["_partial"]=true;
            if(!summary.contains("_partial_reason") || std::string_view(code)=="entry_corrupt")summary["_partial_reason"]=code;
            hit({});
          }
        }
      }
      if (decision["decision"] != "exclude" && detected && input_container(to_string(*detected)) &&
          !entry.value("_lookup_ignored", false) &&
          (!lookup || (!ready_lookup && request.research->level == ResearchLevel::deep))) {
        const bool specialized=specialized_zip_hint(e.path,entry.value("detected",std::string{}));
        // T-032 p. 8: a 3MF is verified by its central directory only, with the nested-archive access and limits.
        std::optional<archive::InputArchive> unverified;  // opened 3MF without a model part, listed below
        bool verified=false;
        if(specialized && (!decision.contains("rule_id") || request.research) && decision["decision"]=="include" && entry["status"]=="available" &&
           e.path_problem.empty() && depth<max_depth && ((!zip.host() && info.method==0) || can_unpack())) {
          auto opened=open_nested_checked(zip,info.index,std::string(to_string(*detected)).substr(8));
          if(opened) {
            // T-054: the shared OPC rule, with the model part name as a fallback.
            const auto recognized=detect_project_3mf(*opened);
            verified=project_3mf(recognized);
            if(recognized && recognized->basis==Project3mfBasis::name)reasons[top].insert("project_3mf_by_name");
            if(request.research && verified) entry["detected"]="project.3mf";
            if (lookup && verified) entry["_lookup_atomic"] = true;
            if (!verified || (request.research && !lookup)) unverified = std::move(*opened);
          } else if(request.research && opened.error().code==Errc::insufficient_space) failed(at,opened.error());
          else if(opened.error().code==Errc::cancelled) throw opened.error();
          else if(!job->exceeded_limit().empty()) {
            // The sticky limit ends this archive even when the 3MF is its last record.
            hit(job->exceeded_limit());
            auto& summary=plan.value["archives"][at];
            summary["status"]="limit_exceeded"; summary["problem"]=archive_limit_problem(limits,*job);
          }
        }
        if(verified && !request.research) {
          decision["confidence"]="certain"; decision["explanation_id"]="specialized_container_verified";
        } else if (lookup && verified) {
          // Lookup compares a verified 3MF as one useful file, like import.
        } else if (specialized && !unverified) {
          // Unreadable here (no temporary area, depth, limit, damage): the T-031 outcome stays.
          decision["confidence"]="probable"; decision["explanation_id"]="specialized_container_unverified";
        } else if (decision.contains("rule_id") && !request.research) {
          // A probable exclusion rule asks first; its explanation stays visible.
        } else if (!specialized && action == "preserve") {
          decision["explanation_id"]="nested_archive_profile_preserve";
        } else if (!specialized && action == "exclude") {
          decision["decision"]="exclude"; decision["explanation_id"]="nested_archive_profile_exclude";
        } else if (decision["decision"] == "include" && entry["status"] == "available" && e.path_problem.empty()) {
          decision["decision"]="ask";
          if(depth>=max_depth) { decision["explanation_id"]="nested_archive_depth_limit"; hit("max_depth"); reasons[top].insert("nested_archive_depth_limit"); }
          else if((zip.host() || info.method!=0 || *detected!=FileKind::zip) && !can_unpack()) {
            decision["explanation_id"]="nested_archive_temp_unavailable"; hit({}); reasons[top].insert("nested_archive_temp_unavailable");
          } else {
            std::optional<archive::InputArchive> nested;
            std::optional<Error> problem;
            std::optional<std::string> digest;
            if(unverified) {
              if(auto hashed=unverified->sha256()) { digest=*hashed; nested=std::move(*unverified); }
              else problem=hashed.error();
            } else if(auto opened=open_nested_checked(zip,info.index,std::string(to_string(*detected)).substr(8))) {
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
                if (lookup) entry["_lookup_expanded"] = true;
                auto& summary=plan.value["archives"][*nested_at];
                summary["sha256"]=*digest; summary["access"]=nested->temporary()?"temp":"range";
              } else {
                failed(*nested_at,*problem);
                if(problem->message_id=="am.archive.volume_missing")decision["explanation_id"]="nested_volume_set_unsupported";
                hit(job->exceeded_limit());
              }
              // A 3MF without a model part asks: keep it as a file or expand it.
              if(!problem || problem->message_id!="am.archive.volume_missing")decision["explanation_id"]=specialized?(verified?"specialized_container_verified":"specialized_container_unverified"):"nested_archive_expandable";
              if(nested) {
                plan.value["archive_entries"].push_back(entry); entry_written=true;
                list(*nested,*nested_at,id,top,std::move(lineage),depth+1);
                if(!specialized && action=="expand" &&plan.value["archives"][*nested_at]["status"]=="listed") {
                  decision["decision"]="expand"; decision["explanation_id"]="nested_archive_profile_expand";
                }
              }
            }
          }
        } else if (decision["decision"] != "exclude") {
          decision["decision"]="ask"; decision["explanation_id"]="nested_archive_expandable";
        }
      }
      if(!e.path_problem.empty()) { decision["decision"]="ask"; decision["explanation_id"]=e.path_problem; }
      if (request.research && (!lookup || (!ready_lookup && request.research->level == ResearchLevel::deep)) &&
          !entry.value("_lookup_atomic", false) && detected && input_container(to_string(*detected)) &&
          decision["decision"] != "exclude" && depth >= max_depth && e.path_problem.empty()) {
        decision["explanation_id"]="nested_archive_depth_limit";hit("max_depth");
        plan.value["archives"][at]["status"]="limit_exceeded";
        plan.value["archives"][at]["problem"]={{"code","limit_exceeded"},{"limit","max_depth"},{"message_id","am.import.archive.limit_exceeded"}};
      }
      if(entry["status"]=="unavailable" && decision["decision"]!="exclude") decision["decision"]="ask";
    }
    if(nested_at && plan.value["archives"][*nested_at]["status"]!="listed") hit(job->exceeded_limit());
    decisions[top][slot]=std::move(decision);
    // A listed nested archive already wrote its parent record before its own records.
    if(!entry_written) plan.value["archive_entries"].push_back(std::move(entry));
  }
}
// A copy-suffix hypothesis can still roll back. Stage only inventory facts, never
// a live reader. Local ids are rebased when the normal traversal reaches this input.
struct ListedPrefix {
  SourceInventory facts;
  std::vector<J> decisions;
  std::set<std::string> reasons;
  bool guessed=false;
  std::vector<archive::HostVolume> volumes;
  ListedPrefix(archive::InputArchive& input, const ScanRequest& request,
               const std::shared_ptr<archive::ZipInputJob>& job, const PlanLimits& limits,
               const std::string& key, const std::string& top) {
    facts.value["archives"]=J::array({{{"depth",1},{"name_encodings",J::array()},
        {"encrypted_entries",0},{"unsupported_entries",0},{"entry_count",0},{"status","unreadable"}}});
    facts.value["archive_entries"]=J::array();
    facts.value["scan"]={{"completeness","complete"},{"limits_hit",J::array()}};
    Inventory inv{facts,request,job,limits};
    inv.list(input,0,key,top,{},1);
    decisions=std::move(inv.decisions[top]);
    reasons=std::move(inv.reasons[top]);
    guessed=inv.guessed[top];
    volumes=input.host_summary()->volumes;
  }
  void append(Inventory& inv, const std::string& top, std::size_t at) {
    auto& archives=inv.plan.value["archives"];
    auto& entries=inv.plan.value["archive_entries"];
    auto& scan=facts.value["scan"];
    if(scan["completeness"]=="incomplete") inv.hit({});
    for(const auto& limit:scan["limits_hit"]) inv.hit(limit.get<std::string>());
    auto& summaries=facts.value["archives"];
    archives[at].update(summaries[0]);
    std::map<std::string,std::string> ids;
    for(auto& entry:facts.value["archive_entries"]) {
      auto& parent=entry["archive"];
      if(auto it=ids.find(parent.get<std::string>());it!=ids.end()) parent=it->second;
      auto id=number(entries.size()+1);
      ids.emplace(entry["id"].get<std::string>(),id);
      entry["id"]=std::move(id);
      entries.push_back(std::move(entry));
    }
    for(std::size_t i=1;i<summaries.size();++i) {
      auto& parent=summaries[i]["entry"];
      parent=ids.at(parent.get<std::string>());
      archives.push_back(std::move(summaries[i]));
    }
    for(auto& d:decisions) d["archive_entry"]=ids.at(d.at("archive_entry").get<std::string>());
    inv.decisions[top]=std::move(decisions);
    inv.reasons[top]=std::move(reasons);
    inv.guessed[top]=guessed;
  }
};
} // namespace
Result<void> inventory_zip_entries(SourceInventory& plan,const ScanRequest& request,std::shared_ptr<archive::ZipInputJob> job) {
  try {
    const auto& nodes=plan.value.at("nodes");
    if(std::none_of(nodes.begin(),nodes.end(),[&](const auto& n){return input_container(n.value("detected",std::string{})) || (request.research && n.value("detected",std::string{})=="project.3mf");}) &&
       std::none_of(plan.value["candidates"].begin(),plan.value["candidates"].end(),[](const auto& c){return !c["volume_sets"].empty();})) return {};
    auto view=detail::take(source_view(plan));
    std::map<std::string,ListedPrefix> prefixes;
    std::map<std::string,Error> opening_errors;
    std::map<std::filesystem::path,std::shared_ptr<archive::ZipInputJob>> opened_jobs;
    auto skip=[&](std::size_t ni) {
      if(!request.research)return false;
      const auto& n=nodes.at(ni);
      return n.value("_cached",false) || n.value("_budget_exhausted",false) || n.contains("_limit") ||
        (n.contains("_exclusion") && n["_exclusion"].value("confidence",std::string{})=="certain");
    };
    auto open=[&](const std::vector<std::filesystem::path>& paths,bool engine=true) {
      if (request.on_progress) {
        const auto& counts = plan.value.at("scan").at("counts");
        request.on_progress({counts.at("nodes"), counts.at("files"), ScanStage::archives, paths.front()});
        if (request.stop.stop_requested() || (request.cancelled && request.cancelled()))
          throw detail::error("am.import.cancelled", {}, Errc::cancelled);
      }
      if(request.research) {
        job=scan_archive_job(request);opened_jobs.insert_or_assign(paths.front(),job);
        auto prepared=prepare_research_job(request,job);
        if(!prepared)return Result<archive::InputArchive>(prepared.error());
      }
      if(engine && request.hooks.on_archive_open) request.hooks.on_archive_open(paths);
      return archive::InputArchive::open(paths,job,request.hooks.archive_host,request.stop);
    };
    // Commit a partition only after the whole hypothesis has been considered.
    // Each successful opening is reused below; no prefix is opened twice.
    for(std::size_t ci=0;ci<view.candidates().size();++ci) {
      const auto& candidate=view.candidates()[ci];
      if(candidate.kind==CandidateKind::ready_asset && !request.research)continue;
      auto& changed=plan.value["candidates"][ci];
      J inputs=J::array(),sets=J::array();
      for(const auto& input:changed["inputs"]) {
        const auto set_id=input["objects"].size()==1?input["objects"][0].value("volume_set",std::string{}):std::string{};
        const auto set=std::find_if(candidate.volume_sets.begin(),candidate.volume_sets.end(),[&](const auto& s){return s.id==set_id;});
        if(set==candidate.volume_sets.end()) {inputs.push_back(input);continue;}
        const auto original=*std::find_if(changed["volume_sets"].begin(),changed["volume_sets"].end(),[&](const auto& s){return s["id"]==set_id;});
        const auto& head=view.nodes()[set->members.front()];
        if(skip(set->members.front()) || set->scheme!="copy_suffix" || !input_container(head.detected) ||
           std::any_of(set->members.begin(),set->members.end(),[&](auto n){return !view.nodes()[n].available;})) {
          inputs.push_back(input);sets.push_back(original);continue;
        }
        J parts=J::array(),subsets=J::array();
        std::map<std::string,ListedPrefix> staged;
        std::map<std::string,Error> errors;
        bool unavailable=false;
        std::vector<std::size_t> singles;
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
              const auto key=used==1?first.id:set_id+".split."+std::to_string(i);
              staged.try_emplace(first.id,*result,request,job,*view.limits(),key,first.id);
            }
          }
          auto part=input;
          part["id"]=input["id"].get<std::string>()+".split."+std::to_string(i);
          if(used==1 && !failed) {
            singles.push_back(set->members[i]);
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
        if(request.research) for(const auto ni:singles) plan.value["nodes"][ni]["_volume_hint_rejected"]=true;
        for(auto& part:parts)inputs.push_back(std::move(part));
        for(auto& subset:subsets)sets.push_back(std::move(subset));
        prefixes.merge(staged);opening_errors.merge(errors);
        if(!singles.empty())reason(changed,"volume_hint_rejected");
      }
      changed["inputs"]=std::move(inputs);changed["volume_sets"]=std::move(sets);
    }
    view=detail::take(source_view(plan));
    std::set<std::size_t> ready,volumes;
    for(const auto& c:view.candidates()) {
      if(c.kind==CandidateKind::ready_asset) for(const auto& in:c.inputs) for(const auto& o:in.objects) if(o.node) ready.insert(*o.node);
      for(const auto& v:c.volume_sets) volumes.insert(v.members.begin(),v.members.end());
    }
    Inventory inv{plan,request,job,*view.limits()};
    std::map<std::string,std::size_t> summaries;
    for(std::size_t ni=0;ni<view.nodes().size();++ni) {
      const auto& node=view.nodes()[ni];
      if (request.research && request.research->lookup && node.detected == "project.3mf") continue;
      if(request.research && !prefixes.contains(node.id) && research_budget_exhausted(request) && node.kind==NodeKind::file &&
         (input_container(node.detected) || node.detected=="project.3mf") && !skip(ni)) {
        plan.value["nodes"][ni]["_budget_exhausted"]=true;continue;
      }
      if(node.kind!=NodeKind::file || (!input_container(node.detected) && !(request.research && node.detected=="project.3mf")) ||
         (!request.research && ready.contains(ni)) || volumes.contains(ni) || skip(ni)) continue;
      J summary{{"node",node.id},{"depth",1},{"container","zip"},{"status","unreadable"},{"entry_count",0},{"name_encodings",J::array()},
        {"zip64",false},{"comment_length",0},{"encrypted_entries",0},{"unsupported_entries",0}};
      std::optional<archive::InputArchive> zip;
      if(auto prefix=prefixes.extract(node.id); !prefix.empty()) {
        const auto at=plan.value["archives"].size();
        summaries[node.id]=at;
        plan.value["archives"].push_back({{"node",node.id}});
        prefix.mapped().append(inv,node.id,at);
        if(plan.value["archives"][at]["status"]!="listed") inv.hit({});
        continue;
      }
      auto opened=node.available ? (opening_errors.contains(node.id)?Result<archive::InputArchive>(opening_errors.at(node.id)):
          open({detail::take(source_path(view,node))},node.detected!="archive.zip")) :
          Result<archive::InputArchive>(detail::error("am.import.node_unavailable",{},Errc::io_error));
      if(opened) zip=std::move(*opened);
      else if(opened.error().code==Errc::cancelled) return opened.error();
      if(zip) {
        // Specialized top-level ZIPs keep the T-028 marker and remain whole files.
        const auto recognized=!zip->host()?detect_project_3mf(*zip):Result<Project3mf>(Project3mf{});
        const auto specialized=project_3mf(recognized);
        if (specialized && request.research && request.research->lookup) {
          plan.value["nodes"][ni]["detected"] = "project.3mf";
          continue;
        }
        if(specialized && !zip->host() && !request.research) {
          plan.value["nodes"][ni]["detected"]="project.3mf";
          for(auto& c:plan.value["candidates"]) for(auto& in:c["inputs"])
            if(in["kind"]=="archive" && in["objects"].size()==1 && in["objects"][0].value("node",std::string{})==node.id) {
              in["kind"]="file";
              if(recognized->basis==Project3mfBasis::name)reason(c,"project_3mf_by_name");
            }
          continue;
        }
      }
      if(node.detected!="archive.zip" && node.detected!="project.3mf") {
        summary["container"]=node.detected.substr(8);summary.erase("zip64");summary.erase("comment_length");summary["solid"]=false;
        if(node.detected=="archive.7z")summary["tail_bytes"]="0";
      }
      plan.value["archives"].push_back(std::move(summary));
      const auto at=plan.value["archives"].size()-1;
      summaries[node.id]=at;
      if(request.research) {
        const auto physical=detail::take(source_path(view,node));
        inv.job=opened_jobs.contains(physical)?opened_jobs.at(physical):scan_archive_job(request);
      }
      if(!zip) inv.failed(at,opened.error());
      else {
        inv.ready_lookup = false;
        inv.useful_paths.clear();
        if (request.research && request.research->lookup && nodes.at(ni).value("_ready", false)) {
          inv.ready_lookup = true;
          try {
            auto metadata = lookup_manifest(*zip, request.stop);
            for (const auto& f : metadata["files"]) inv.useful_paths.insert(f["path"].get<std::string>());
            plan.value["nodes"][ni]["_lookup_asset"] = std::move(metadata);
          } catch (const Error& e) {
            if (e.code == Errc::cancelled) throw;
            inv.failed(at, e);
            inv.hit({});
            continue;
          }
        }
        inv.list(*zip, at, node.id, node.id, {}, 1);
      }
      const auto& recorded=plan.value["archives"][at];
      if(recorded["status"]!="listed") plan.value["scan"]["completeness"]="incomplete";
      if(recorded["status"]=="limit_exceeded") inv.hit(inv.job->exceeded_limit());
    }
    // A naming hint becomes a volume set only after the host validates its headers.
    for(std::size_t ci=0;ci<view.candidates().size();++ci) {
      const auto& candidate=view.candidates()[ci];auto& changed=plan.value["candidates"][ci];
      if(candidate.kind==CandidateKind::ready_asset && !request.research)continue;
      for(std::size_t vi=0;vi<candidate.volume_sets.size();++vi) {
        inv.ready_lookup = false;
        inv.useful_paths.clear();
        const auto& set=candidate.volume_sets[vi];const auto& first=view.nodes()[set.members.front()];
        if(request.research && !prefixes.contains(first.id) && research_budget_exhausted(request)) {
          for(const auto ni:set.members)plan.value["nodes"][ni]["_budget_exhausted"]=true;
          continue;
        }
        if(skip(set.members.front()))continue;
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
        else if(auto prefix=prefixes.extract(first.id); !prefix.empty()) {
          for(const auto& volume:prefix.mapped().volumes) {
            auto& v=plan.value["archives"][at]["volumes"].at(volume.index);
            v["used"]=volume.used;
            if(volume.first)v["first"]=*volume.first;
            if(volume.last)v["last"]=*volume.last;
          }
          changed["volume_sets"][vi]["confirmed"]=true;
          prefix.mapped().append(inv,first.id,at);
        } else {
          auto input=opening_errors.contains(first.id)?Result<archive::InputArchive>(opening_errors.at(first.id)):open(sources);
          if(request.research)inv.job=opened_jobs.contains(sources.front())?opened_jobs.at(sources.front()):scan_archive_job(request);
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
      if(c["kind"]=="ready_asset" && !request.research) continue;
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
        if(inv.reasons[id].contains("name_encoding_ambiguous") && outer["decision"]!="exclude") {
          reason(c,"name_encoding_ambiguous");c["action"]="ask";
        }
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
