#include "am/application/import_service.hpp"
#include "am/services/import/run.hpp"
#include "am/services/analyze/analyze.hpp"

#include <fstream>
#include <array>
#include <cstdint>
#include <limits>
#include <streambuf>
#include <toml++/toml.hpp>

#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/domain/manifest/codec.hpp"
#include "am/storage/fs/publish.hpp"
#include "profile_default.hpp"
#include "profile_folders.hpp"
#include "profile_telegram.hpp"
#ifdef AM_IMPORT_STAGE_PROBES
#include "../../services/import/stage_probe.hpp"
#endif
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace am::application {
namespace {
namespace fs = std::filesystem;
using J = import::PlanJson;
Error plan_too_large() {
  return Error::make(Errc::invalid_argument, "Import plan exceeds the parser byte budget").id("am.import.plan_invalid");
}

// No put area: count both bulk writes and single characters, including the final newline.
class PlanSize final : public std::streambuf {
 public:
  std::uint64_t bytes() const noexcept { return bytes_; }
 protected:
  std::streamsize xsputn(const char*, std::streamsize size) override {
    if (size > 0) add(static_cast<std::uint64_t>(size));
    return size;
  }
  int_type overflow(int_type value) override {
    if (!traits_type::eq_int_type(value, traits_type::eof())) add(1);
    return traits_type::not_eof(value);
  }
 private:
  void add(std::uint64_t count) {
    if (count > (std::numeric_limits<std::uint64_t>::max)() - bytes_) throw plan_too_large();
    bytes_ += count;
  }
  std::uint64_t bytes_ = 0;
};

// Bound the serializer's temporary storage; the existing plan tree remains in memory.
class PlanBuffer final : public std::streambuf {
 public:
  explicit PlanBuffer(asset_zip::RandomAccessSink& sink) : sink_(sink) {
    setp(buffer_.data(), buffer_.data() + buffer_.size());
  }
  Result<void> finish() {
    const auto size = static_cast<std::size_t>(pptr() - pbase());
    if (offset_ > manifest::CodecLimits{}.max_bytes || size > manifest::CodecLimits{}.max_bytes - offset_)
      return plan_too_large();
    auto result = sink_.write_at(offset_, std::as_bytes(std::span(buffer_.data(), size)));
    if (!result) return result.error();
    offset_ += size;
    setp(buffer_.data(), buffer_.data() + buffer_.size());
    return {};
  }
 protected:
  int_type overflow(int_type value) override {
    auto result = finish();
    if (!result) throw result.error();
    if (!traits_type::eq_int_type(value, traits_type::eof())) {
      *pptr() = traits_type::to_char_type(value);
      pbump(1);
    }
    return traits_type::not_eof(value);
  }
 private:
  asset_zip::RandomAccessSink& sink_;
  std::array<char, 8192> buffer_{};
  std::uint64_t offset_ = 0;
};
Error error(std::string id, std::string at = {}, Errc code = Errc::invalid_argument) {
  return Error::make(code, "Import request failed", std::move(at)).id(std::move(id));
}
template <class T>
T take(Result<T> value) {
  if (!value) throw value.error();
  return std::move(*value);
}
void take(Result<void> value) {
  if (!value) throw value.error();
}
J value(const toml::node& node, const std::string& path) {
  if (const auto* table = node.as_table()) {
    J out = J::object();
    for (const auto& [key, item] : *table)
      out[std::string(key.str())] = value(item, path + "/" + std::string(key.str()));
    return out;
  }
  if (const auto* array = node.as_array()) {
    J out = J::array();
    for (const auto& item : *array) out.push_back(value(item, path + "/" + std::to_string(out.size())));
    return out;
  }
  if (auto text = node.value<std::string>()) return *text;
  if (node.is_integer()) return *node.value<std::int64_t>();
  if (node.is_floating_point()) return *node.value<double>();
  if (node.is_boolean()) return *node.value<bool>();
  throw error("am.import.profile_invalid", path);
}
std::string digest(std::string_view text) {
  auto state = take(asset_zip::Sha256::create());
  take(state.update(std::as_bytes(std::span(text.data(), text.size()))));
  auto bytes = take(state.finish());
  constexpr char digits[] = "0123456789abcdef";
  std::string out;
  for (auto byte : bytes) {
    const auto b = std::to_integer<unsigned>(byte);
    out += digits[b >> 4];
    out += digits[b & 15];
  }
  return out;
}
std::string embedded(std::string_view id) {
  if (id == "default") return {reinterpret_cast<const char*>(profile_default), sizeof(profile_default)};
  if (id == "folders") return {reinterpret_cast<const char*>(profile_folders), sizeof(profile_folders)};
  return {reinterpret_cast<const char*>(profile_telegram), sizeof(profile_telegram)};
}
}  // namespace
Result<import::ImportProfile> load_import_profile(std::string_view selected) {
  try {
    std::string source;
    if (selected == "default" || selected == "telegram" || selected == "folders")
      source = embedded(selected);
    else {
      std::ifstream input(paths::native(fs::path(std::u8string(selected.begin(), selected.end()))), std::ios::binary);
      if (!input) return error("am.import.profile_invalid", "");
      source.assign(std::istreambuf_iterator<char>(input), {});
      if (input.bad()) return error("am.import.profile_invalid", "");
    }
    import::ImportProfile profile{value(toml::parse(source), ""), digest(source)};
    take(import::validate_profile(profile));
    auto defaults = value(toml::parse(embedded("default")), "");
    // Missing optional settings inherit the documented built-in hypotheses.
    defaults.merge_patch(profile.settings);
    profile.settings = std::move(defaults);
    take(import::validate_profile(profile));
    return profile;
  } catch (const Error& e) {
    return e;
  } catch (const std::exception&) {
    return error("am.import.profile_invalid");
  } catch (...) {
    return error("am.import.profile_invalid");
  }
}
Result<AssetOutcome> analyze_sources(const AnalyzeOptions& options, std::stop_token stop) {
  try {
    auto profile = load_import_profile(options.profile);
    if (!profile) return profile.error();
    analyze::Request request;
    request.scan.profile = std::move(*profile);
    request.scan.roots = options.roots;
    request.scan.cancelled = [stop] { return stop.stop_requested(); };
    request.scan.stop = stop;
    request.level = options.level;
    request.output = options.output;
    request.redact = options.redact;
    request.reuse = options.reuse;
    auto result = analyze::run(request);
    if (!result) return result.error();
    AssetOutcome out;
    out.diagnostics = analyze::take_warnings(*result);
    out.value = Json::parse(result->dump());
    return out;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return error("am.app.internal", {}, Errc::internal);
  }
}

Result<AssetOutcome> scan_import(import::ScanRequest request, const fs::path& output, ScanConfidence* confidence) {
  fs::path temporary;
  bool own = false;
  auto cleanup = [&] {
    if (own) {
      std::error_code ignored;
      fs::remove(paths::native(temporary), ignored);
    }
  };
  try {
    if (output.empty()) return error("am.import.arguments_invalid");
    take(import::validate_scan_paths(request, output));
    if (fs::exists(paths::native(output))) return error("am.import.output_exists", {}, Errc::conflict);
#ifdef AM_IMPORT_STAGE_PROBES
    import::probe::mark("scan.start");
#endif
    ScanConfidence counts;
    if (confidence && request.profile.uses_payload_dir()) counts.outside_files = 0;
    auto plan = take(import::scan(request, counts.outside_files ? &*counts.outside_files : nullptr));
#ifdef AM_IMPORT_STAGE_PROBES
    import::probe::mark("scan.plan");
    // Preserve counts even if the plan exceeds the publication budget.
    std::uint64_t source_bytes = 0;
    for (const auto& node : plan.value.at("nodes"))
      if (node.at("kind") == "file" && node.contains("size"))
        source_bytes += std::stoull(node.at("size").get_ref<const std::string&>());
    const auto& facts = plan.value.at("scan");
    const J totals{{"counts", facts.at("counts")}, {"bytes", source_bytes},
                   {"entries", plan.value.at("archive_entries").size()},
                   {"archives", plan.value.at("archives").size()},
                   {"complete", facts.at("completeness") == "complete"}, {"limits", facts.at("limits_hit")}};
    std::fprintf(stderr, "%s\n", totals.dump().c_str());
#endif
    {
      PlanSize counter;
      std::ostream stream(&counter);
      stream.exceptions(std::ios::badbit | std::ios::failbit);
      take(import::write_plan(plan, stream));
#ifdef AM_IMPORT_STAGE_PROBES
      import::probe::mark("scan.size");
      std::fprintf(stderr, "{\"serialized_bytes\":%llu}\n", static_cast<unsigned long long>(counter.bytes()));
#endif
      if (counter.bytes() > manifest::CodecLimits{}.max_bytes) throw plan_too_large();
    }
    take(import::validate_plan(plan));
#ifdef AM_IMPORT_STAGE_PROBES
    import::probe::mark("scan.validate");
#endif
    if (request.cancelled && request.cancelled()) return error("am.import.cancelled", {}, Errc::cancelled);
    temporary = fs::absolute(output).parent_path() / (".am-import-plan-" + Uuid::v4().to_string() + ".tmp");
    {
      auto sink = take(asset_zip::file_sink(temporary));
      own = true;
      PlanBuffer buffer(*sink);
      std::ostream stream(&buffer);
      stream.exceptions(std::ios::badbit | std::ios::failbit);
      take(import::write_plan(plan, stream));
      take(buffer.finish());
      take(sink->flush());
      take(sink->close());
    }
    if (request.cancelled && request.cancelled()) {
      cleanup();
      return error("am.import.cancelled", {}, Errc::cancelled);
    }
    // Shared publication without replacement (T-054); the message id is unchanged.
    const auto published = storage::fs::publish_no_replace(temporary, output);
    if (!published) throw error("am.import.output_unavailable", {}, Errc::io_error).caused_by(published.error());
    own = false;
#ifdef AM_IMPORT_STAGE_PROBES
    import::probe::mark("scan.publish");
#endif
    AssetOutcome out;
    if (!published->durable) out.diagnostics.push_back(storage::fs::publish_not_durable_warning(output));
    J summary = {{"nodes", plan.value["nodes"].size()},
                 {"candidates", plan.value["candidates"].size()},
                 {"kinds", J::object()},
                 {"actions", J::object()},
                 {"excluded", 0},
                 {"ask", 0},
                 {"matches", 0},
                 {"matched_candidates", 0},
                 {"completeness", plan.value["scan"]["completeness"]}};
    summary["archives"]=plan.value["archives"].size();
    summary["archive_entries"]=plan.value["archive_entries"].size();
    summary["matching"] = plan.value["scan"]["matching"];
    for (const auto& c : plan.value["candidates"]) {
      counts.high += c.at("confidence") == "high";
      counts.medium += c.at("confidence") == "medium";
      counts.low += c.at("confidence") == "low";
      const auto kind = c["kind"].get<std::string>(), action = c["action"].get<std::string>();
      summary["kinds"][kind] = summary["kinds"].value(kind, std::uint64_t{}) + 1;
      summary["actions"][action] = summary["actions"].value(action, std::uint64_t{}) + 1;
      for (const auto& match : c["matches"])
        summary["matches"] = summary["matches"].get<std::uint64_t>() + match["evidence"].size();
      if (!c["matches"].empty())
        summary["matched_candidates"] = summary["matched_candidates"].get<std::uint64_t>() + 1;
      for (const auto& e : c["entries"]) {
        if (e["decision"] == "exclude") summary["excluded"] = summary["excluded"].get<std::uint64_t>() + 1;
        if (e["decision"] == "ask") summary["ask"] = summary["ask"].get<std::uint64_t>() + 1;
      }
    }
    out.value = Json::parse(summary.dump());
    if (confidence) *confidence = counts;
    return out;
  } catch (const Error& e) {
#ifdef AM_IMPORT_STAGE_PROBES
    import::probe::mark("scan.failed");
#endif
    cleanup();
    return e;
  } catch (const std::exception& e) {
    cleanup();
    return error("am.import.output_unavailable", e.what(), Errc::io_error);
  } catch (...) {
    cleanup();
    return error("am.import.output_unavailable", {}, Errc::io_error);
  }
}
// A run owns a frozen selection. Archive summaries are parent-first. Keep
// only listings referenced by those candidates, including their nested records.
// The inventory and ordinal node IDs still describe the original scan.
Result<import::QueuedRun> queue_import(catalog::Catalog& catalog, import::ImportPlan plan,
                                       const std::set<std::string>& selection) {
  fs::path temporary;
  bool own = false;
  auto cleanup = [&] {
    std::error_code ignored;
    if (own) fs::remove(temporary, ignored);
  };
  try {
    auto& v = plan.value;
    auto& candidates = v.at("candidates");
    std::set<std::string> keys, records;
    auto remove = [](J& rows, const auto& predicate) {
      rows.erase(std::remove_if(rows.begin(), rows.end(), predicate), rows.end());
    };
    remove(candidates, [&](const J& c) { return !selection.contains(c.at("id").get<std::string>()); });
    if (candidates.empty() || candidates.size() != selection.size()) return error("am.import.draft.candidate");
    for (const auto& c : candidates) {
      if (c.at("action") != "import") return error("am.import.run.unresolved");
      for (const auto& set : c.at("volume_sets")) keys.emplace(set.at("id"));
      for (const auto& entry : c.at("entries")) {
        if (entry.contains("node")) keys.emplace(entry.at("node"));
        else records.emplace(entry.at("archive_entry"));
      }
    }
    remove(v.at("archives"), [&](const J& a) {
      if (a.contains("entry")) return !records.contains(a.at("entry").get<std::string>());
      return !keys.contains(a.at(a.contains("node") ? "node" : "volume_set").get<std::string>());
    });
    remove(v.at("archive_entries"), [&](const J& e) { return !records.contains(e.at("id").get<std::string>()); });
    take(import::validate_plan(plan));
    const auto dir = catalog.library().root() / ".am";
    const auto stem = "import-" + Uuid::v4().to_string();
    temporary = dir / (stem + ".tmp");
    const auto output = dir / (stem + ".json");
    {
      auto sink = take(asset_zip::file_sink(temporary));
      own = true;
      PlanBuffer buffer(*sink);
      std::ostream stream(&buffer);
      stream.exceptions(std::ios::badbit | std::ios::failbit);
      take(import::write_plan(plan, stream));
      take(buffer.finish());
      take(sink->flush());
      take(sink->close());
    }
    take(storage::fs::publish_no_replace(temporary, output));
    own = false;
    // A failed admission may already have published a parent record.
    // Never unlink its plan. Only an earlier identical job can make it redundant.
    auto queued = import::enqueue_run(catalog, output);
    if (queued && queued->reused) {
      std::error_code ignored;
      fs::remove(output, ignored);
    }
    return queued;
  } catch (const Error& e) {
    cleanup();
    return e;
  } catch (...) {
    cleanup();
    return error("am.import.output_unavailable", {}, Errc::io_error);
  }
}

Result<AssetOutcome> run_import(const fs::path& plan,const fs::path& library,bool enqueue_only,
                                const JobServiceOptions& options,std::stop_token stop) {
  try {
    const auto checked=take(import::validate_run_plan(plan,library));
    auto service=take(JobService::open(library,options));
    const auto queued=take(import::enqueue_run(service.catalog(),checked));
    if(!enqueue_only && !queued.reused) take(service.run(stop));
    auto summary=take(import::run_summary(service.catalog(),queued));
    AssetOutcome out; out.value=Json::parse(summary.dump()); out.diagnostics=service.diagnostics();
    for(const auto& row:summary.at("candidates")) {
      const auto status=row.at("status").get<std::string>();
      if(status=="failed") out.status=ExitCode::operation_failed;
      else if(out.status!=ExitCode::operation_failed && (status=="deferred" || status=="cancelled" || (!enqueue_only && status=="already_queued"))) out.status=ExitCode::partial;
    }
    if(stop.stop_requested() && out.status==ExitCode::success) out.status=ExitCode::partial;
    return out;
  } catch(const Error& e) { return e; }
  catch(const std::exception& e) { return error("am.import.run.failed",e.what(),Errc::io_error); }
}
}  // namespace am::application
