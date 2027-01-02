#include "am/services/import/run.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <fstream>
#include <future>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>

#include "am/domain/manifest/codec.hpp"
#include "am/foundation/log.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/import/exclusion_rules.hpp"
#include "am/services/import/zip_execution.hpp"
#include "am/storage/asset_zip/source.hpp"
#include "am/storage/db/job_store.hpp"
#include "am/storage/db/operation_log.hpp"
#include "detail.hpp"
#include "placement.hpp"
#include "active_archives.hpp"

namespace am::import {
Result<std::string> detail::read_plan_bytes(std::istream& input, std::size_t limit) {
  std::array<char, 65536> buffer;
  std::string out;
  for (;;) {
    // Probe one byte beyond the budget, including when the last block was full.
    const auto remaining = limit - out.size();
    const auto request = remaining < buffer.size() ? remaining + 1 : buffer.size();
    input.read(buffer.data(), static_cast<std::streamsize>(request));
    const auto count = static_cast<std::size_t>(input.gcount());
    if (count > remaining) {
      return error("am.import.plan_invalid").caused_by(
          Error::make(Errc::resource_exhausted, "Import plan exceeds the parser byte budget")
              .in("services.import").op("import.read_plan").id("am.json.limit_exceeded"));
    }
    if (input.bad() || (input.fail() && !input.eof())) return error("am.import.plan_invalid");
    out.append(buffer.data(), count);
    if (input.eof()) return out;
  }
}

namespace {
using namespace detail;
namespace fs = std::filesystem;
namespace jc = contracts;
using J = PlanJson;
using repo = repository::AssetRepository;
template <class T, class F>
Result<T> guard(F&& f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error("am.import.out_of_memory", {}, Errc::resource_exhausted);
  } catch (const std::exception& e) {
    return error("am.import.run.failed", e.what(), Errc::io_error);
  } catch (...) {
    return error("am.import.run.failed", {}, Errc::internal);
  }
}
std::string utf8(const fs::path& p) {
  const auto s = p.generic_u8string();
  return {s.begin(), s.end()};
}
fs::path path(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string bytes(const fs::path& p) {
  std::ifstream f(paths::native(p), std::ios::binary);
  if (!f) throw error("am.import.plan_invalid");
  return take(read_plan_bytes(f, manifest::CodecLimits{}.max_bytes));
}
std::string uuid() { return Uuid::v4().to_string(); }
std::string now() {
  const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  std::ostringstream out;
  out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
  return out.str();
}
const PlanCandidate& candidate(const PlanView& plan, const std::string& id) {
  const auto at =
      std::find_if(plan.candidates().begin(), plan.candidates().end(), [&](const auto& c) { return c.id == id; });
  if (at == plan.candidates().end()) throw error("am.import.run.plan_changed", {}, Errc::conflict);
  return *at;
}
// parse(content, sha) runs only when the file still has the queued digest.
template <class Parse>
auto load(const J& params, Parse parse) {
  try {
    const auto content = bytes(path(params.at("plan_path").get<std::string>()));
    const auto sha = params.at("plan_sha256").get<std::string>();
    if (hash(content) != sha) throw error("am.import.run.plan_changed", {}, Errc::conflict);
    return parse(content, sha);
  } catch (const Error& e) {
    throw error("am.import.run.plan_changed", {}, Errc::conflict).caused_by(e);
  }
}
PlanView load(const J& params) {
  return load(params, [](const std::string& content, const std::string&) { return take(parse_plan_view(content)); });
}
J problem(const PlanProblem& p) {
  J out{{"code", p.code}, {"message_id", p.message_id}};
  if(p.limit) out["limit"]=*p.limit;
  if(p.effective_value) out["effective_value"]=*p.effective_value;
  if(p.source) out["source"]=*p.source;
  return out;
}
J failure(const Error& e) { return {{"code", errc_name(e.code)}, {"message_id", e.message_id}}; }
J base_row(const PlanView& p, const PlanCandidate& c) {
  J row{{"candidate_id", c.id}};
  for(const auto& set:c.volume_sets)if(const auto ai=p.archive_for_volume_set(set.id);ai && p.archives().at(*ai).status==PlanArchiveStatus::listed)
    for(const auto& volume:p.archives().at(*ai).volumes)if(!volume.used) {
      if(!row.contains("warnings"))row["warnings"]=J::array();
      row["warnings"].push_back({{"code","volume_unused"},{"message_id","am.import.archive.volume_unused"},
        {"volume_set",set.id},{"index",volume.index},{"node",p.nodes().at(volume.node).id}});
    }
  row["suggested_links"] = J::array();
  for (const auto& l : c.suggested_links)
    row["suggested_links"].push_back(
        {{"url", l.url}, {"node", p.nodes().at(l.node).id}, {"ad", l.ad}, {"confirmed", false}});
  return row;
}
bool needs_host(const PlanView& p,const PlanCandidate& c) {
  if(p.version()<4 || c.kind==CandidateKind::ready_asset || c.action==CandidateAction::skip)return false;
  for(const auto ai:active_archives(p,c)) {
    const auto& a=p.archives()[ai];
    if(!a.container.empty() && a.container!="zip")return true;
  }
  return false;
}
std::optional<J> deferred(const PlanView& p, const PlanCandidate& c,bool host_available=true) {
  auto row = base_row(p, c);
  if(c.action==CandidateAction::skip && c.manual_skip_allowed) {row["status"]="skipped";return std::optional<J>{std::move(row)};}
  const auto active=active_archives(p,c);
  auto relevant=[&](const auto& e) {
    return !e.archive_entry || active.contains(p.archive_entries().at(*e.archive_entry).archive);
  };
  const auto unresolved = std::any_of(active.begin(),active.end(),[&](auto ai){return p.archives()[ai].encoding_unresolved;}) ||
      c.action == CandidateAction::ask ||
      std::any_of(c.entries.begin(), c.entries.end(), [&](const auto& e) {
        return relevant(e) && (e.archive_entry?archive_entry_decision(p,c,*e.archive_entry):e).decision == EntryDecision::ask;
      });
  if (!unresolved && c.action == CandidateAction::skip) {
    row["status"] = "skipped";
    return std::make_optional(std::move(row));
  }
  std::string archive_reason;
  if(c.kind==CandidateKind::new_asset) for(const auto& i:c.inputs) {
    if(i.kind==InputKind::multivolume_archive) {
      if(p.version()<4)archive_reason="am.import.run.volume_set_unsupported";
      else for(const auto& object:i.objects)
        if(!object.volume_set || !p.archive_for_volume_set(c.volume_sets.at(*object.volume_set).id))archive_reason="am.import.run.volume_set_unsupported";
    }
    else if(i.kind==InputKind::archive && archive_reason.empty()) {
      if(p.version()==1) archive_reason="am.import.run.archive_plan_rescan_required";
      else for(const auto& o:i.objects)
        if(!o.node || !p.archive_for_node(*o.node)) archive_reason="am.import.run.archive_input_unsupported";
    }
  }
  if(!host_available && needs_host(p,c))archive_reason="am.import.run.archive_host_unavailable";
  const auto archive=!archive_reason.empty();
  if (!unresolved && !archive) return {};
  row["status"] = "deferred";
  row["message_id"] = !host_available && needs_host(p,c) ? "am.import.run.archive_host_unavailable" :
    unresolved ? "am.import.run.unresolved" : archive_reason;
  if (unresolved) {
    for (const auto& e : c.entries) {
      if(e.archive_entry && relevant(e) && archive_entry_decision(p,c,*e.archive_entry).decision==EntryDecision::ask && !p.archive_entries().at(*e.archive_entry).available) {
        row["has_unavailable"]=true;
        if(p.archive_entries().at(*e.archive_entry).problem) row["unavailable_problem"]=problem(*p.archive_entries().at(*e.archive_entry).problem);
      } else if (!e.archive_entry && e.decision == EntryDecision::ask && !p.nodes().at(e.node).available) {
        row["has_unavailable"] = true;
        if (p.nodes().at(e.node).problem) row["unavailable_problem"] = problem(*p.nodes().at(e.node).problem);
      }
    }
  }
  return std::make_optional(std::move(row));
}
std::vector<std::size_t> members(const PlanCandidate& c) {
  std::set<std::size_t> nodes(c.directories.begin(), c.directories.end());
  for (const auto& e : c.entries) if(!e.archive_entry) nodes.insert(e.node);
  for (const auto& i : c.inputs)
    for (const auto& r : i.objects)
      if (r.node) nodes.insert(*r.node);
      else if(r.volume_set)for(const auto n:c.volume_sets.at(*r.volume_set).members)nodes.insert(n);
  return {nodes.begin(), nodes.end()};
}
// Seed the Input from this candidate's inventory. Actual failed/unavailable results
// can still downgrade either complete or unknown while building its entries.
const char* input_completeness(const PlanView& p, const PlanCandidate& c, const std::vector<std::size_t>& nodes) {
  bool has_directory = false;
  for (const auto index : nodes) {
    const auto& node = p.nodes().at(index);
    if (node.archive_inventory_incomplete || (node.problem && node.problem->code == "limit_exceeded"))
      return "incomplete";
    if (node.kind == NodeKind::directory) has_directory = true;
  }
  // A sample budget can expire on a listed archive. Depth, temporary storage
  // and cycle checks can stop expansion before a child summary even exists.
  const auto incomplete = [](std::string_view reason) {
    return reason == "archive_limit_exceeded" || reason == "nested_archive_depth_limit" ||
           reason == "nested_archive_temp_unavailable" || reason == "nested_archive_cycle";
  };
  if (std::any_of(c.reasons.begin(), c.reasons.end(), incomplete)) return "incomplete";
  for (const auto& entry : c.entries)
    if (incomplete(entry.explanation_id)) return "incomplete";
  return has_directory && p.filesystem_may_be_truncated() ? "unknown" : "complete";
}
std::vector<PlanEntry> execution_entries(const PlanView& p, const PlanCandidate& c) {
  std::vector<PlanEntry> entries;
  for(const auto& e:c.entries) if(!e.archive_entry) entries.push_back(e);
  for (const auto node : members(c)) {
    if (p.nodes().at(node).kind != NodeKind::file) continue;
    if (std::none_of(entries.begin(), entries.end(), [&](const auto& e) { return e.node == node; }))
      entries.push_back({node, EntryDecision::include, {}, {}, {}});
  }
  return entries;
}
// Objects are real roots. A profile boundary inside a selected tree is itself a real directory.
std::vector<std::size_t> object_roots(const PlanView& p, const PlanCandidate& c) {
  std::set<std::size_t> roots;
  for (const auto n : members(c)) roots.insert(p.nodes().at(n).root);
  std::vector<std::size_t> out;
  for (const auto root : roots) {
    const auto base = roots.size() == 1 && root == c.root ? c.base_path : std::string{};
    auto at = std::find_if(p.nodes().begin(), p.nodes().end(),
                           [&](const auto& n) { return n.root == root && n.path == base; });
    if (at == p.nodes().end()) throw error("am.import.plan_invalid");
    out.push_back(static_cast<std::size_t>(at - p.nodes().begin()));
  }
  return out;
}
J allocate(const PlanView& p, const PlanCandidate& c, const J& parent) {
  J params = parent;
  params["candidate_id"] = c.id;
  params["asset_id"] = c.kind == CandidateKind::ready_asset && c.asset_id ? *c.asset_id : uuid();
  params["input_id"] = uuid();
  params["operation_id"] = uuid();
  params["nodes"] = J::object();
  for (const auto n : members(c)) params["nodes"][p.nodes().at(n).id] = {{"entry_id", uuid()}, {"file_id", uuid()}};
  params["objects"] = J::object();
  for (const auto n : object_roots(p, c)) params["objects"][p.nodes().at(n).id] = uuid();
  params["archives"]=J::object();
  for(const auto n:members(c)) if(const auto ai=p.archive_for_node(n);ai && p.archives().at(*ai).node==n) params["archives"][p.nodes().at(n).id]=uuid();
  params["sources"] = J::array();
  for (const auto& source : c.sources) {
    (void)source;
    params["sources"].push_back({{"id", uuid()}, {"claim_id", uuid()}});
  }
  return params;
}
template <class Enqueue>
void ensure_children(const PlanView& p, const J& params, const std::vector<jc::JobRecord>& existing, Enqueue enqueue,bool host_available=true,bool prepare_host=true) {
  std::set<std::string> present;
  for (const auto& r : existing)
    if (r.type == "import.asset") present.insert(J::parse(r.params_json).at("candidate_id").get<std::string>());
  for (const auto& c : p.candidates())
    if ((prepare_host || !needs_host(p,c)) && !deferred(p, c,host_available) && !present.contains(c.id)) {
      jc::JobSpec spec;
      spec.type = "import.asset";
      spec.params_json = allocate(p, c, params).dump();
      take(enqueue(std::move(spec)));
    }
}
J summary(const PlanView& p, const std::vector<jc::JobRecord>& children, bool reused,bool host_available=true) {
  J out{{"candidates", J::array()}};
  if(!p.archives().empty()) {
    out["archives"]=p.archives().size(); out["archive_entries"]=p.archive_entries().size();
  }
  for (const auto& c : p.candidates()) {
    if (auto row = deferred(p, c,host_available)) {
      out["candidates"].push_back(*row);
      continue;
    }
    const jc::JobRecord* record = nullptr;
    for (const auto& r : children)
      if (r.type == "import.asset" && J::parse(r.params_json).at("candidate_id") == c.id) {
        record = &r;
        break;
      }
    auto row = base_row(p, c);
    row["status"] = "already_queued";
    if (record) {
      row["job_id"] = record->job_id;
      if (record->result_json) {
        const auto saved = J::parse(*record->result_json);
        if (!saved.contains("checkpoint")) row.update(saved);
      }
      if (record->state == jc::JobState::succeeded) {
        if (reused &&
            (row.value("status", std::string{}) == "created" || row.value("status", std::string{}) == "imported"))
          row["status"] = "already_imported";
      } else if (record->state == jc::JobState::needs_decision) {
        row["status"] = "deferred";
      } else if (record->state == jc::JobState::failed || record->state == jc::JobState::resource_error ||
                 record->state == jc::JobState::cannot_continue_safely) {
        row["status"] = "failed";
        row["retry_hint"] = "am jobs retry";
        if (record->error_json) row["error"] = J::parse(*record->error_json);
      } else if (record->state == jc::JobState::cancelled)
        row["status"] = "cancelled";
    }
    out["candidates"].push_back(std::move(row));
  }
  if(!p.archives().empty()) out["deferred"]=std::count_if(out["candidates"].begin(),out["candidates"].end(),[](const auto& row){return row.at("status")=="deferred";});
  return out;
}
std::string base64(std::string_view bytes) {
  constexpr char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const auto a = static_cast<unsigned char>(bytes[i]);
    const auto b = i + 1 < bytes.size() ? static_cast<unsigned char>(bytes[i + 1]) : 0;
    const auto c = i + 2 < bytes.size() ? static_cast<unsigned char>(bytes[i + 2]) : 0;
    out += chars[a >> 2];
    out += chars[((a & 3) << 4) | (b >> 4)];
    out += i + 1 < bytes.size() ? chars[((b & 15) << 2) | (c >> 6)] : '=';
    out += i + 2 < bytes.size() ? chars[c & 63] : '=';
  }
  return out;
}
void raw(J& j, const char* key, const std::string& display, const std::optional<RawBytes>& value) {
  if (!value || value->bytes == display) return;
  j[key] = {{"base64", base64(value->bytes)}};
  if (!value->encoding.empty()) j[key]["encoding_guess"] = value->encoding;
}
std::optional<RawBytes> relative_raw(const PlanView& p, const PlanNode& n, const PlanNode& root) {
  if (!n.path_raw && !n.name_raw) return {};
  auto source = take(source_path(p, n));
  auto relative = n.kind != NodeKind::directory && n.id == root.id
                      ? source.filename()
                      : source.lexically_relative(take(source_path(p, root)));
#ifdef _WIN32
  std::string bytes;
  for (const auto c : relative.generic_wstring()) {
    bytes += static_cast<char>(c & 255);
    bytes += static_cast<char>((c >> 8) & 255);
  }
  return RawBytes{bytes, "utf-16le"};
#else
  return RawBytes{relative.native(), "posix"};
#endif
}
struct Shared {
  catalog::Catalog& catalog;
  std::string device;
  RunHooks hooks;
  // Serialize snapshot decisions, operation log updates, trash and ready imports.
  std::mutex catalog_mutex;
  std::mutex roots_mutex;
  std::map<fs::path, std::set<std::string>> by_root;
  // Every candidate job reads the same plan. Checking a large one takes seconds,
  // so the last plan is kept by digest; the file itself is hashed each time.
  std::mutex plan_mutex;
  std::string plan_sha;
  std::shared_ptr<const PlanView> plan;
  Shared(catalog::Catalog& c, std::string d, RunHooks h) : catalog(c), device(std::move(d)), hooks(std::move(h)) {}
};
std::shared_ptr<const PlanView> load(Shared& s, const J& params) {
  return load(params, [&s](const std::string& content, const std::string& sha) {
    const std::lock_guard lock(s.plan_mutex);
    if (!s.plan || s.plan_sha != sha) {
      s.plan.reset();
      auto parsed = std::make_shared<const PlanView>(take(parse_plan_view(content)));
      if (s.hooks.on_plan_parsed) s.hooks.on_plan_parsed();
      s.plan = std::move(parsed);
      s.plan_sha = sha;
    }
    return s.plan;
  });
}
paths::NodeInfo info(Shared& s, const fs::path& p) {
  if (s.hooks.node_data) return paths::classify_windows_node(take(s.hooks.node_data(p)));
  return take(paths::node_info(p));
}
fs::path root_path(const PlanView& plan, std::size_t index) {
  PlanNode root;
  root.root = index;
  return take(source_path(plan, root));
}

// A disconnected network share can leave a native stat blocked indefinitely.
// The probe owns only its path and result, never a catalog, worker or job.
struct RootProbe {
  fs::path root;
  std::function<bool(const fs::path&)> check;
  std::future<bool> pending;
  bool available(std::chrono::milliseconds wait = {}) {
    if (!pending.valid()) {
      // Queueing a thread on a busy machine says nothing about the source.
      // Only the initial caller waits for dispatch. Executor polls never do.
      std::promise<void> dispatch;
      auto started = dispatch.get_future();
      std::packaged_task<bool()> task([file = root, hook = check, signal = std::move(dispatch)]() mutable {
        signal.set_value();
        if (hook) return hook(file);
        const auto data = paths::node_info(file);
        return data && !data->cloud_placeholder &&
               (data->kind == paths::NodeKind::directory || data->kind == paths::NodeKind::file);
      });
      pending = task.get_future();
      std::thread(std::move(task)).detach();
      if (wait.count() > 0) started.wait();
    }
    if (pending.wait_for(wait) != std::future_status::ready) return false;
    try { return pending.get(); } catch (...) { return false; }
  }
};
struct MissingRoot {
  std::shared_ptr<RootProbe> probe;
  std::string display;
};
void check_source(Shared& s, const PlanView& plan, std::size_t root) {
  auto probe = std::make_shared<RootProbe>(RootProbe{root_path(plan, root), s.hooks.root_available, {}});
  // Hypothesis: local metadata is normally ready within this grace period.
  constexpr std::chrono::milliseconds local_probe{250};
  if (!probe->available(local_probe)) throw MissingRoot{std::move(probe), plan.roots().at(root).path};
}
void check_read_error(Shared& s, const PlanView& p, const PlanNode& n, const Error& failure) {
  const auto code = failure.root_cause().code;
  if (code == Errc::io_error || code == Errc::not_found || code == Errc::permission_denied)
    check_source(s, p, n.root);
}
void fresh(Shared& s, const PlanView& p, const PlanNode& n) try {
  const auto file = take(source_path(p, n));
  if (s.hooks.before_source_read) take(s.hooks.before_source_read(file));
  if (!n.path.empty()) {
    auto parent = file.parent_path();
    PlanNode root;
    root.root = n.root;
    const auto selected = take(source_path(p,root)).lexically_normal();
    bool reached = false;
    while (!parent.empty()) {
      const auto node = info(s, parent);
      if (node.kind != paths::NodeKind::directory || node.cloud_placeholder)
        throw error("am.import.run.source_unavailable", n.id, Errc::io_error);
      if (parent.lexically_normal() == selected) { reached = true; break; }
      const auto next = parent.parent_path();
      if (next == parent) break;
      parent = next;
    }
    if (!reached) throw error("am.import.plan_invalid");
  }
  auto data = info(s, file);
  if (data.cloud_placeholder || data.kind != paths::NodeKind::file)
    throw error("am.import.run.source_unavailable", n.id, Errc::io_error);
  if (data.size != n.size || data.mtime_ns != n.mtime_ns) throw error("am.import.source_changed", n.id, Errc::conflict);
} catch (const Error& e) {
  check_read_error(s, p, n, e);
  throw;
}
std::string source_hash(Shared& s, const PlanView& p, const PlanNode& n, std::stop_token stop) {
  const auto file = take(source_path(p, n));
  if (s.hooks.on_open) s.hooks.on_open(file);
  auto input = take(asset_zip::import_source(file));
  auto state = take(asset_zip::Sha256::create());
  std::array<std::byte, 65536> block{};
  for (std::uint64_t offset = 0; offset < input->size();) {
    if (stop.stop_requested()) throw error("am.commit.cancelled", {}, Errc::cancelled);
    const auto nread = take(input->read_at(offset, block));
    if (!nread) throw error("am.import.source_changed", n.id, Errc::conflict);
    take(state.update(std::span(block).first(nread)));
    offset += nread;
  }
  return hex(take(state.finish()));
}
void operation(Shared& s, const jc::JobRecord& job, const J& params, const J& row) {
  db::LogQuery q;
  q.job_id = job.job_id;
  q.limit = static_cast<std::size_t>((std::numeric_limits<std::int64_t>::max)());
  for (const auto& entry : take(s.catalog.operation_log().query(q)))
    if (entry.code == "import.asset.finished") return;
  db::LogEntry entry;
  entry.code = "import.asset.finished";
  entry.level = "info";
  entry.job_id = job.job_id;
  entry.asset_id = row.at("asset_id").get<std::string>();
  entry.detail_json = J{
      {"plan_sha256", params.at("plan_sha256")},
      {"candidate_id", params.at("candidate_id")},
      {"asset_id", row.at("asset_id")},
      {"result",
       row.at("status")}}.dump();
  take(s.catalog.operation_log().append(entry));
}
repository::CreateRequest build(Shared& s, const PlanView& p, const PlanCandidate& c, const J& params,
                                const std::map<std::size_t, PlanProblem>& failed,
                                const std::map<std::size_t, std::string>& hashes, std::stop_token stop, ZipExecution& archives) {
  repository::CreateRequest request;
  request.asset_id = params.at("asset_id").get<std::string>();
  request.op_id = params.at("operation_id").get<std::string>();
  request.creation_kind = "import";
  request.stop = stop;
  request.metadata = repository::Json{{"title", c.title_hint}};
  const auto input_id = params.at("input_id").get<std::string>();
  const auto nodes = members(c);
  J input{{"id", input_id},
          {"imported_at", now()},
          {"mode", p.mode() == ImportMode::strict ? "strict" : "partial"},
          {"completeness", input_completeness(p, c, nodes)},
          {"objects", J::array()},
          {"entries", J::array()}};
  const auto roots = object_roots(p, c);
  auto root_mapper = take(paths::ZipPathMapper::create("content/" + input_id));
  auto mapper = take(paths::ZipPathMapper::create("content/" + input_id));
  std::map<std::size_t, paths::MappedPath> names;
  std::map<std::size_t, Placement> placements;
  for (const auto ri : roots) {
    const auto& n = p.nodes().at(ri);
    if(p.archive_for_node(ri)) continue;
    J object{{"id", params.at("objects").at(n.id)},
             {"kind", n.kind == NodeKind::directory ? "directory" : "file"},
             {"name", n.name}};
    raw(object, "name_raw", n.name, n.name_raw);
    if (!c.base_path.empty() && n.root == c.root && n.path.starts_with(c.base_path + "/"))
      object["relative_path"] = n.path.substr(c.base_path.size() + 1);
    if (n.kind == NodeKind::file) {
      if (n.size) object["size_bytes"] = std::to_string(*n.size);
      if (n.sha256)
        object["sha256"] = *n.sha256;
      else if (hashes.contains(ri))
        object["sha256"] = hashes.at(ri);
    }
    input["objects"].push_back(std::move(object));
    auto mapped = root_mapper.map(storage_name(n.name));
    mapped.zip_path = mapped.zip_path.substr(root_mapper.root().size());
    placements.try_emplace(ri,mapper,roots.size()>1 && n.kind==NodeKind::directory?mapped.zip_path+"/":"");
    names.emplace(ri, std::move(mapped));
  }
  repository::AddFiles add;
  for (const auto ni : nodes) {
    const auto& n = p.nodes().at(ni);
    if(p.archive_for_node(ni)) continue;
    const auto root =
        std::find_if(roots.begin(), roots.end(), [&](auto ri) { return p.nodes().at(ri).root == n.root; });
    if (root == roots.end()) throw error("am.import.plan_invalid");
    const auto& object = p.nodes().at(*root);
    auto relative = n.id == object.id ? (n.kind == NodeKind::directory ? std::string{} : n.name)
                                      : n.path.substr(object.path.empty() ? 0 : object.path.size() + 1);
    J entry{{"id", params.at("nodes").at(n.id).at("entry_id")},
            {"object_id", params.at("objects").at(object.id)},
            {"entry_kind", n.kind == NodeKind::directory ? "directory" : "file"},
            {"path", relative},
            {"result", "included"}};
    raw(entry, "path_raw", relative, relative_raw(p, n, object));
    if (n.size) entry["size_bytes"] = std::to_string(*n.size);
    const auto decision = std::find_if(c.entries.begin(), c.entries.end(), [&](const auto& e) { return e.node == ni; });
    const auto d = decision == c.entries.end() ? EntryDecision::include : decision->decision;
    if (d == EntryDecision::exclude) {
      entry["result"] = "excluded";
      entry["exclusion"] = {{"rule", decision->rule_id.empty() ? "user" : decision->rule_id},
                            {"rules_version", kExclusionRulesVersion},
                            {"by", decision->confidence == "certain" && !decision->rule_id.empty() ? "auto" : "user"}};
    } else if (d == EntryDecision::skip) {
      entry["result"] = "not_processed";
      entry["problem"] = n.kind == NodeKind::symlink ? J{{"code", "link_not_followed"}, {"message_id", "am.import.link_not_followed"}} :
                         n.kind == NodeKind::other ? J{{"code", "special_not_materialized"}, {"message_id", "am.import.special_not_materialized"}} :
                         J{{"code", "user_skipped"}, {"message_id", "am.import.user_skipped"}};
    } else if (failed.contains(ni)) {
      entry["result"] = "failed";
      entry["problem"] = problem(failed.at(ni));
      input["completeness"] = "incomplete";
    } else if (!n.available) {
      entry["result"] = "unavailable";
      entry["problem"] = problem(*n.problem);
      input["completeness"] = "incomplete";
    } else if (n.kind == NodeKind::file) {
      const bool root_file=roots.size()>1 && n.id==object.id;
      auto mapped = placements.at(*root).file(root_file?names.at(*root).zip_path:relative);
      auto reason = mapped.reason;
      if (root_file && names.at(*root).reason != paths::RenameReason::none) reason = names.at(*root).reason;
      if ((n.path_raw || n.name_raw) && reason == paths::RenameReason::none) reason = paths::RenameReason::encoding;
      if (reason != paths::RenameReason::none) {
        entry["result"] = "included_renamed";
        entry["rename_reason"] = paths::to_string(reason);
      }
      const auto file_id = params.at("nodes").at(n.id).at("file_id").get<std::string>();
      entry["file_id"] = file_id;
      repository::FileInput file;
      file.path = mapped.zip_path;
      file.source = take(source_path(p, n));
      file.recognize(n.name, n.detected == "project.3mf" ? repository::TypeProbe::project_3mf
                                                        : repository::TypeProbe::signature);
      file.file_id = file_id;
      file.origin_kind = "imported";
      file.expected_sha256 = n.sha256;
      if (!file.expected_sha256 && hashes.contains(ni)) file.expected_sha256 = hashes.at(ni);
      add.files.push_back(std::move(file));
    } else if(n.kind==NodeKind::directory) {
      const auto reason=relative.empty() ? (roots.size()>1?names.at(*root).reason:paths::RenameReason::none)
                                         : placements.at(*root).directory(relative).reason;
      if(reason!=paths::RenameReason::none) {
        entry["result"]="included_renamed";
        entry["rename_reason"]=paths::to_string(reason);
      }
    }
    input["entries"].push_back(std::move(entry));
  }
  std::map<std::size_t,std::string> prefixes;
  // Nested archives are placed by append_zip_execution under their parent's prefix.
  const auto top_level=std::count_if(archives.archives.begin(),archives.archives.end(),[&](auto ai){return !p.archives().at(ai).parent_entry;});
  const bool only_archive=top_level==1 && std::all_of(roots.begin(),roots.end(),[&](auto ri){return p.archive_for_node(ri).has_value();});
  if(!only_archive) for(const auto ai:archives.archives) {
    if(p.archives().at(ai).parent_entry) continue;
    const auto ni=p.archives().at(ai).node; const auto& n=p.nodes().at(ni);
    const auto root=std::find_if(roots.begin(),roots.end(),[&](auto ri){return p.nodes().at(ri).root==n.root;});
    if(root==roots.end()) throw error("am.import.plan_invalid");
    const auto& object=p.nodes().at(*root);
    auto relative=n.id==object.id?n.name:n.path.substr(object.path.empty()?0:object.path.size()+1);
    if(!p.archive_for_node(*root)) relative=placements.at(*root).destination(relative);
    auto relative_path=path(relative);
    if(const auto& archive=p.archives().at(ai);archive.volume_set) {
      const auto set=std::find_if(c.volume_sets.begin(),c.volume_sets.end(),[&](const auto& v){return v.id==*archive.volume_set;});
      if(set==c.volume_sets.end())throw error("am.import.plan_invalid");
      relative_path.replace_filename(path(set->base));
      const auto extension=relative_path.extension();
      if(extension==".7z" || extension==".rar" || extension==".zip")relative_path.replace_extension();
    } else relative_path.replace_extension();
    prefixes[ni]=utf8(relative_path);
  }
  append_zip_execution(archives,p,c,params,input,add,mapper,prefixes);
  if (!c.sources.empty()) {
    J origin{{"sources", J::array()}};
    input["source_refs"] = J::array();
    for (std::size_t i = 0; i < c.sources.size(); ++i) {
      const auto& ids = params.at("sources").at(i);
      const auto& source = c.sources[i];
      origin["sources"].push_back({{"id", ids.at("id")},
                                   {"kind", source.kind},
                                   {"name", source.name},
                                   {"claims", J::array({J{{"id", ids.at("claim_id")},
                                                          {"target", {{"kind", "self"}}},
                                                          {"relation", "supports_selected"},
                                                          {"method", "directory_inference"},
                                                          {"created_at", input.at("imported_at")}}})}});
      input["source_refs"].push_back(ids.at("id"));
    }
    request.origin = repository::Json::parse(origin.dump());
  }
  add.input = repository::Json::parse(input.dump());
  request.files.push_back(std::move(add));
  (void)s;
  return request;
}
class ImportMeter {
  using Clock = std::chrono::steady_clock;
  std::function<void(jobs::ImportProgress)> publish_;
  jobs::ImportProgress live_;
  Clock::time_point started_ = Clock::now(), last_{};
  std::uint64_t bytes_ = 0, files_ = 0, total_ = 0, baseline_ = 0;

  void add(std::uint64_t size) {
    if (size > static_cast<std::uint64_t>(INT64_MAX) - total_) throw error("am.import.plan_invalid");
    total_ += size;
    ++live_.files_total;
  }
  void advance(std::string_view stage, std::string_view name, std::uint64_t delta, bool complete, bool final = false) {
    if (!name.empty() && name != live_.source) live_.source = name;
    bytes_ += std::min(delta, total_ - bytes_);
    if (complete) ++files_;
    auto& progress = live_.progress;
    const auto now = Clock::now();
    if (!final && stage == progress.stage && now - last_ < std::chrono::milliseconds(500)) return;
    last_ = now;
    progress.stage = stage;
    progress.done = std::max(*progress.done, bytes_);
    live_.files_done = std::max(live_.files_done, files_);
    const auto seconds = std::chrono::duration<double>(now - started_).count();
    if (seconds > 0) live_.bytes_per_second = static_cast<double>(*progress.done - baseline_) / seconds;
    publish_(live_);
  }

 public:
  ImportMeter(jobs::JobContext& ctx, const PlanView& p, const PlanCandidate& c, const ZipExecution& archives)
      : publish_(ctx.import_reporter()) {
    for (const auto& candidate : p.candidates()) {
      if (deferred(p, candidate)) continue;
      ++live_.assets;
      if (candidate.id == c.id) live_.asset = live_.assets;
    }
    if (c.kind == CandidateKind::ready_asset) {
      const auto& n = p.nodes().at(*c.inputs.at(0).objects.at(0).node);
      live_.source = n.name;
      add(n.size.value_or(0));
    } else {
      for (const auto& e : execution_entries(p, c)) {
        const auto& n = p.nodes().at(e.node);
        if (e.decision != EntryDecision::include || n.kind != NodeKind::file) continue;
        if (live_.source.empty()) live_.source = n.name;
        if (!p.archive_for_node(e.node)) add(n.size.value_or(0));
      }
      for (const auto ai : archives.archives)
        for (const auto ei : p.archives().at(ai).entries) {
          const auto& e = p.archive_entries().at(ei);
          if (e.kind == NodeKind::file && archive_entry_decision(p, c, ei).decision == EntryDecision::include)
            add(e.size);
        }
    }
    baseline_ = std::min(ctx.record().progress.done.value_or(0), total_);
    live_.progress = {baseline_, total_, "bytes", ""};
    advance("reading", {}, 0, false);
  }
  commit::ImportProgress attempt() {
    // Each retry replays its prefix. Publish only the high-water mark.
    bytes_ = files_ = 0;
    advance("reading", {}, 0, false);
    return [this](auto stage, auto name, auto delta, bool complete) {
      advance(stage, name, delta, complete);
    };
  }
  void finish() {
    // A successful partial import also resolves the failed plan entries.
    bytes_ = total_;
    files_ = live_.files_total;
    advance("committing", {}, 0, false, true);
  }
};

class ImportAsset final : public jobs::JobHandler {
 public:
  explicit ImportAsset(std::shared_ptr<Shared> state) : s_(std::move(state)) {}
  jobs::JobOutcome run(jobs::JobContext& ctx) override {
    J row;
    ZipExecution archives;
    std::optional<PlanLimits> limits;
    try {
      const auto params = J::parse(ctx.record().params_json);
      row = {{"candidate_id", params.at("candidate_id")}};
      const auto shared_plan = load(*s_, params);
      const auto& plan = *shared_plan;
      const auto candidate_id = params.at("candidate_id").get<std::string>();
      const auto& c = candidate(plan, candidate_id);
      row = base_row(plan, c);
      archives=zip_execution(plan,c,s_->hooks,ctx.stop(),s_->catalog.library().root());
      limits=plan.limits();
      if(archives.job) {
        row["archives"]=archives.archives.size(); row["archive_entries"]=archives.ids.size();
        row["effective_limits"]=effective_archive_limits(*limits,*archives.job);
        for(const auto ai:archives.archives) {
          const auto& a=plan.archives().at(ai);
          if(a.problem) row["archive_problems"].push_back(problem(*a.problem));
          if(a.status==PlanArchiveStatus::limit_exceeded && a.problem && archive_node_decision(c,a.node).decision==EntryDecision::include)
            row["problem"]=problem(*a.problem);
        }
      }
      const std::array resources{jobs::ResourceRequest{jobs::ResourceKind::write, s_->device},
                                 jobs::ResourceRequest{jobs::ResourceKind::cpu, {}, true}};
      auto lease = take(ctx.acquire(resources));
      if (ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
      ImportMeter meter(ctx, plan, c, archives);
      if (c.kind == CandidateKind::ready_asset) return ready(ctx, plan, c, params, std::move(row), meter);
      if (ctx.answer() == "skip") {
        row["status"] = "skipped";
        row["asset_id"] = params.at("asset_id");
        return jobs::JobOutcome::success(row.dump());
      }
      const repository::AssetRef ref{s_->catalog.library().config().library_id,
                                     params.at("asset_id").get<std::string>()};
      {
        std::unique_lock lock(s_->catalog_mutex);
        auto old = s_->catalog.library().assets().snapshot(ref, true);
        if (old) {
          const auto& manifest = old->manifest().known();
          bool own = false;
          if (manifest.contains("inputs"))
            for (const auto& input : manifest.at("inputs"))
              if (input.at("id") == params.at("input_id")) own = true;
          if (!own || manifest.at("asset").at("id") != ref.asset_id)
            throw error("am.import.run.asset_id_conflict", c.id, Errc::conflict);
          if (old->in_trash()) {
            row["status"] = "deferred";
            row["asset_id"] = ref.asset_id;
            row["in_trash"] = true;
            row["message_id"] = "am.import.run.asset_in_trash";
            row["reason"] = "source_changed_during_import";
            row["warning_message_id"] = "am.import.run.restored_source_may_differ";
            auto out = jobs::JobOutcome::ask({"am.import.run.asset_in_trash", {"retry", "skip"}, row.dump()});
            out.result_json = row.dump();
            return out;
          }
          row["status"] = "created";
          row["asset_id"] = ref.asset_id;
          operation(*s_, ctx.record(), params, row);
          lock.unlock();
          if (ctx.record().result_json) {
            const auto saved = J::parse(*ctx.record().result_json);
            if (saved.contains("checkpoint") && saved.at("checkpoint").contains("verify_sources"))
              verify_after_publish(ctx, plan, ref, row,
                  saved.at("checkpoint").at("verify_sources").get<std::vector<std::size_t>>());
          }
          meter.finish();
          return jobs::JobOutcome::success(row.dump());
        }
        if (old.error().message_id == "am.repo.asset_id_exists")
          throw error("am.import.run.asset_id_conflict", c.id, Errc::conflict).caused_by(old.error());
        if (old.error().code != Errc::not_found) throw old.error();
      }
      std::map<std::size_t, PlanProblem> failed;
      std::map<std::size_t, std::string> hashes;
      const auto selected = execution_entries(plan, c);
      std::size_t included = 0;
      for (const auto ni : members(c))
        if (plan.nodes().at(ni).kind == NodeKind::directory && !plan.nodes().at(ni).available &&
            plan.mode() == ImportMode::strict)
          throw error("am.import.run.source_unavailable", plan.nodes().at(ni).id, Errc::io_error);
      for (const auto& e : selected)
        if (e.decision == EntryDecision::include) {
          const auto& n = plan.nodes().at(e.node);
          if (!n.available) {
            if (plan.mode() == ImportMode::strict)
              throw error("am.import.run.source_unavailable", n.id, Errc::io_error);
            continue;
          }
          if (n.kind == NodeKind::file) ++included;
        }
      for(const auto& e:c.entries) if(e.archive_entry && archive_entry_decision(plan,c,*e.archive_entry).decision==EntryDecision::include) ++included;
      for (std::size_t attempt = 0; attempt <= included; ++attempt) {
        for (const auto& e : selected)
          if (e.decision == EntryDecision::include && !failed.contains(e.node)) {
            const auto& n = plan.nodes().at(e.node);
            if (!n.available || n.kind != NodeKind::file) continue;
            // Stat checks remain mandatory on every retry. Hashing is outside the Catalog lock.
            row["node_id"] = n.id;
            fresh(*s_, plan, n);
            if (!plan.archive_for_node(e.node) && !n.sha256 && !hashes.contains(e.node)) {
              try {
                hashes.emplace(e.node, source_hash(*s_, plan, n, ctx.stop()));
              } catch (const Error& err) {
                check_read_error(*s_, plan, n, err);
                if (plan.mode() == ImportMode::partial && (err.code == Errc::io_error || err.code == Errc::not_found))
                  failed.emplace(e.node, PlanProblem{"read_failed", err.message_id});
                else
                  throw;
              }
            }
          }
        row.erase("node_id");
        auto prepared = prepare_zip_execution(archives,plan,c,ctx.stop());
        if (!prepared) {
          for (const auto ai : archives.archives)
            check_read_error(*s_, plan, plan.nodes().at(plan.archives().at(ai).node), prepared.error());
          throw prepared.error();
        }
        auto request = build(*s_, plan, c, params, failed, hashes, ctx.stop(),archives);
        std::optional<repository::SourceFailure> source_failure;
        request.source_failure = &source_failure;
        request.cpu_slots = lease.cpu_slots();
        request.progress = meter.attempt();
        if (s_->hooks.before_attempt) s_->hooks.before_attempt(request);
        if (ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
        auto created = s_->catalog.create(request);
        if (!created) {
          if (s_->hooks.on_create_error) s_->hooks.on_create_error(created.error());
          if (created.error().code == Errc::cancelled) return jobs::JobOutcome::interrupted();
          if (created.error().message_id == "am.repo.asset_id_exists")
            throw error("am.import.run.asset_id_conflict", c.id, Errc::conflict).caused_by(created.error());
          if (source_failure) {
            const auto archive_entry=std::find_if(archives.ids.begin(),archives.ids.end(),[&](const auto& item){return item.second.at("file_id")==source_failure->file_id;});
            if(archive_entry!=archives.ids.end()) {
              const auto archive = plan.archive_entries().at(archive_entry->first).archive;
              if (source_failure->read_failure)
                check_source(*s_, plan, plan.nodes().at(plan.archives().at(archive).node).root);
              if(plan.mode()==ImportMode::partial && source_failure->read_failure && !archives.failed.contains(archive_entry->first)) {
                archives.failed.emplace(archive_entry->first,PlanProblem{"read_failed",source_failure->error.message_id});
                continue;
              }
              row["archive_entry_id"]=plan.archive_entries().at(archive_entry->first).id;
              row["node_id"]=plan.nodes().at(plan.archives().at(plan.archive_entries().at(archive_entry->first).archive).node).id;
            }
            auto at = std::find_if(selected.begin(), selected.end(), [&](const auto& e) {
              return params.at("nodes").at(plan.nodes().at(e.node).id).at("file_id") == source_failure->file_id;
            });
            if (at != selected.end()) {
              if (source_failure->read_failure) check_source(*s_, plan, plan.nodes().at(at->node).root);
              if (plan.mode() == ImportMode::partial && source_failure->read_failure && !failed.contains(at->node)) {
                failed.emplace(at->node, PlanProblem{"read_failed", source_failure->error.message_id});
                continue;
              }
              row["node_id"] = plan.nodes().at(at->node).id;
            }
          }
          if (created.error().message_id == "am.repo.source_changed")
            throw error("am.import.source_changed", row.value("node_id", c.id), Errc::conflict)
                .caused_by(created.error());
          throw created.error();
        }
        row["asset_id"] = ref.asset_id;
        row["status"] = "created";
        for (const auto& mismatch : created->change.type_mismatches)
          row["warnings"].push_back({{"code", "file_type_mismatch"}, {"message_id", "am.import.run.file_type_mismatch"},
                                     {"file_id", mismatch.file_id}, {"extension_id", mismatch.extension_id},
                                     {"signature_id", mismatch.signature_id}});
        {
          const std::lock_guard lock(s_->catalog_mutex);
          operation(*s_, ctx.record(), params, row);
        }
        if (s_->hooks.after_created) take(s_->hooks.after_created(ref.asset_id));
        std::vector<std::size_t> verify;
        for (const auto& e : selected) {
          const auto& n = plan.nodes().at(e.node);
          if (e.decision != EntryDecision::include || !n.available || (n.sha256 && !plan.archive_for_node(e.node)) || failed.contains(e.node) ||
              n.kind != NodeKind::file)
            continue;
          if(const auto ai=plan.archive_for_node(e.node);ai && plan.archives().at(*ai).volume_set) {
            const auto& volumes=plan.archives().at(*ai).volumes;
            if(std::any_of(volumes.begin(),volumes.end(),[&](const auto& v){return v.node==e.node && !v.used;}))continue;
          }
          verify.push_back(e.node);
        }
        verify_after_publish(ctx, plan, ref, row, verify);
        meter.finish();
        return jobs::JobOutcome::success(row.dump());
      }
      throw error("am.import.run.failed", c.id, Errc::io_error);
    } catch (const MissingRoot& missing) {
      if (ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
      auto out = jobs::JobOutcome::failure(error("am.import.source_unavailable", missing.display, Errc::io_error));
      out.kind = jobs::OutcomeKind::waiting_resources;
      auto& watch = out.watch.emplace();
      watch.interval = s_->hooks.source_interval;
      watch.maximum = s_->hooks.source_maximum;
      watch.ready = [probe = missing.probe] { return probe->available(); };
      const std::lock_guard lock(s_->roots_mutex);
      watch.related = s_->by_root[missing.probe->root];
      return out;
    } catch (const Error& e) {
      if (e.code == Errc::cancelled) return jobs::JobOutcome::interrupted();
      const auto& cause = e.root_cause();
      if (cause.message_id == "am.commit.journal_locked" && cause.ctx.operation == "journal.before_publish") {
        auto waiting = jobs::JobOutcome::failure(cause);
        waiting.kind = jobs::OutcomeKind::waiting_resources;
        return waiting;
      }
      row["status"] = "failed";
      row["error"] = failure(e);
      if(archives.job && !archives.job->exceeded_limit().empty()) row["problem"]=archive_limit_problem(*limits,*archives.job);
      const auto diagnostic = error(e.message_id, {}, e.code);
      AM_LOG(
          warning, "services.import", "import.run.candidate_failed", "Import candidate failed",
          {{"plan_path", J::parse(ctx.record().params_json).value("plan_path", std::string{}), log::FieldKind::path}},
          &diagnostic);
      auto out = jobs::JobOutcome::failure(e);
      out.result_json = row.dump();
      return out;
    } catch (const std::bad_alloc&) {
      return jobs::JobOutcome::failure(error("am.import.out_of_memory",{},Errc::resource_exhausted));
    } catch (const std::exception& e) {
      return jobs::JobOutcome::failure(error("am.import.run.failed", e.what(), Errc::internal));
    }
  }

 private:
  std::shared_ptr<Shared> s_;
  void verify_after_publish(jobs::JobContext& ctx, const PlanView& plan, const repository::AssetRef& ref,
                            J& row, const std::vector<std::size_t>& verify) {
    for (const auto index : verify) {
      const auto& n = plan.nodes().at(index);
      try {
        fresh(*s_, plan, n);
      } catch (const MissingRoot&) {
        // An owned snapshot alone does not prove the final stat completed.
        take(ctx.checkpoint(J{{"checkpoint", {{"verify_sources", verify}}}}.dump()));
        throw;
      } catch (const Error&) {
        const repository::ImportSerialization lock(s_->catalog_mutex);
        take(s_->catalog.trash(ref));
        row["in_trash"] = true;
        row["node_id"] = n.id;
        throw error("am.import.source_changed_during_import", n.id, Errc::conflict);
      }
    }
  }
  jobs::JobOutcome ready(jobs::JobContext& ctx, const PlanView& plan, const PlanCandidate& c, const J& params, J row, ImportMeter& meter) {
    if (ctx.answer() == "skip") {
      row["status"] = "skipped";
      return jobs::JobOutcome::success(row.dump());
    }
    const auto ni = *c.inputs.at(0).objects.at(0).node;
    const auto& n = plan.nodes().at(ni);
    if (!n.available) throw error("am.import.run.source_unavailable", n.id, Errc::io_error);
    fresh(*s_, plan, n);
    try {
      if (n.sha256 && source_hash(*s_, plan, n, ctx.stop()) != *n.sha256)
        throw error("am.import.source_changed", n.id, Errc::conflict);
    } catch (const Error& e) {
      check_read_error(*s_, plan, n, e);
      throw;
    }
    repository::ImportReadyResult detail;
    Result<repository::ImportReadyResult> imported = error("am.import.run.failed");
    {
      const repository::ImportSerialization lock(s_->catalog_mutex);
      imported = s_->catalog.import_ready({take(source_path(plan, n)), {}, ctx.stop(), meter.attempt(),
                                           params.at("operation_id").get<std::string>()}, &detail);
    }
    if (!imported) check_read_error(*s_, plan, n, imported.error());
    {
      const std::lock_guard lock(s_->catalog_mutex);
      if (imported) detail = *imported;
      row["classification"] = detail.classification;
      if (!detail.ref.asset_id.empty()) row["asset_id"] = detail.ref.asset_id;
      if (!imported) {
        if (imported.error().code == Errc::cancelled) return jobs::JobOutcome::interrupted();
        throw imported.error();
      }
      if (detail.classification == "new") {
        row["status"] = "imported";
        operation(*s_, ctx.record(), params, row);
        meter.finish();
        return jobs::JobOutcome::success(row.dump());
      }
    }
    row["status"] = "deferred";
    row["message_id"] = "am.import.run.ready_conflict";
    auto out = jobs::JobOutcome::ask({"am.import.run.ready_conflict", {"skip"}, row.dump()});
    out.result_json = row.dump();
    return out;
  }
};
class ImportRun final : public jobs::JobHandler {
 public:
  explicit ImportRun(std::shared_ptr<Shared> s) : s_(std::move(s)) {}
  jobs::JobOutcome run(jobs::JobContext& ctx) override {
    try {
      AM_LOG(info, "services.import", "import.run.started", "Import run started", {});
      auto params = J::parse(ctx.record().params_json);
      auto children = ctx.children();
      if (children.error) return jobs::JobOutcome::failure(*children.error);
      using SharedPlan = std::shared_ptr<const PlanView>;
      auto loaded = guard<SharedPlan>([&]() -> Result<SharedPlan> { return load(*s_, params); });
      if (!loaded) {
        if (!children.settled()) return jobs::JobOutcome::await_children();
        auto out = jobs::JobOutcome::failure(loaded.error());
        J result{{"candidates", J::array()}};
        for (const auto& child : children.records) {
          if (child.result_json)
            result["candidates"].push_back(J::parse(*child.result_json));
          else
            result["candidates"].push_back({{"candidate_id", J::parse(child.params_json).at("candidate_id")},
                                            {"status", "failed"},
                                            {"error", failure(loaded.error())}});
        }
        out.result_json = result.dump();
        return out;
      }
      const auto& p = **loaded;
      bool host_available=true;
      if(std::any_of(p.candidates().begin(),p.candidates().end(),[&](const auto& c){return needs_host(p,c);})) {
        auto engine=archive::ArchiveHostClient::engine(s_->hooks.archive_host,ctx.stop());
        if(!engine) {
          if(engine.error().code==Errc::cancelled)return jobs::JobOutcome::interrupted();
          if(engine.error().code==Errc::resource_exhausted)return jobs::JobOutcome::failure(engine.error());
          host_available=false;
        }
      }
      ensure_children(p, params, children.records, [&](auto spec) { return ctx.enqueue_child(std::move(spec)); },host_available);
      children = ctx.children();
      if (children.error) return jobs::JobOutcome::failure(*children.error);
      if (!children.settled()) {
        // Include older queued plans whose payload predates source monitoring.
        std::map<std::string, std::string> ids;
        for (const auto& child : children.records)
          ids.emplace(J::parse(child.params_json).at("candidate_id").get<std::string>(), child.job_id);
        const std::lock_guard lock(s_->roots_mutex);
        for (const auto& item : p.candidates()) {
          const auto id = ids.find(item.id);
          if (id == ids.end()) continue;
          for (const auto index : object_roots(p, item))
            s_->by_root[root_path(p, p.nodes().at(index).root)].insert(id->second);
        }
        return jobs::JobOutcome::await_children();
      }
      auto result = summary(p, children.records, false,host_available);
      auto out = jobs::JobOutcome::success(result.dump());
      for (const auto& child : children.records) {
        if (child.state == jc::JobState::failed || child.state == jc::JobState::resource_error ||
            child.state == jc::JobState::cannot_continue_safely) {
          out = jobs::JobOutcome::failure(error("am.import.run.candidate_failed", {}, Errc::io_error));
          break;
        }
        if (child.state == jc::JobState::needs_decision)
          out = jobs::JobOutcome::ask({"am.import.run.child_decision", {"retry"}, result.dump()});
      }
      out.result_json = result.dump();
      AM_LOG(info, "services.import", "import.run.finished", "Import run finished", {});
      return out;
    } catch (const Error& e) {
      return jobs::JobOutcome::failure(e);
    } catch (...) {
      return jobs::JobOutcome::failure(error("am.import.run.failed", {}, Errc::internal));
    }
  }

 private:
  std::shared_ptr<Shared> s_;
};
}  // namespace
static void check_roots(const PlanView& p, const fs::path& library) {
  ScanRequest request;
  request.library = library;
  for (std::size_t i = 0; i < p.roots().size(); ++i) {
    PlanNode selected;
    selected.root = i;
    request.roots.push_back(take(source_path(p, selected)));
  }
  take(validate_scan_paths(request));
}
Result<CheckedRun> validate_run_plan(const fs::path& file, const fs::path& library) {
  return guard<CheckedRun>([&]() -> Result<CheckedRun> {
    auto absolute=fs::absolute(file).lexically_normal();
    const auto content=bytes(absolute);
    auto view=take(parse_plan_view(content));
    check_roots(view,library);
    auto sha = hash(content);
    return CheckedRun(std::move(view),std::move(absolute),std::move(sha));
  });
}
Result<std::map<std::string, std::string>> job_source_names(const fs::path& file, std::string_view sha) {
  using Names = std::map<std::string, std::string>;
  return guard<Names>([&]() -> Result<Names> {
    if (!file.is_absolute() || sha.size() != 64) return Names{};
    const auto data = take(paths::node_info(file));
    if (data.cloud_placeholder || data.kind != paths::NodeKind::file) return Names{};
    // The digest proves these are the bytes validated when the run was queued.
    // Repeating the schema checks on a large plan takes many seconds.
    const auto content = bytes(file);
    if (hash(content) != sha) throw error("am.import.run.plan_changed", {}, Errc::conflict);
    return job_source_names(ImportPlan{J::parse(content)});
  });
}
Result<std::map<std::string, std::string>> job_source_names(const ImportPlan& source) {
  using Names = std::map<std::string, std::string>;
  return guard<Names>([&]() -> Result<Names> {
    const auto& plan = source.value;
    std::map<std::string_view, const std::string*> nodes;
    for (const auto& node : plan.at("nodes"))
      nodes.emplace(node.at("id").get_ref<const std::string&>(), &node.at("name").get_ref<const std::string&>());
    Names names;
    for (const auto& candidate : plan.at("candidates")) {
      // A directory with a single file (even an archive) keeps its editable title.
      const bool folder = candidate.contains("directories") && !candidate.at("directories").empty();
      std::string name;
      std::size_t objects = 0;
      for (const auto& input : candidate.at("inputs"))
        for (const auto& object : input.at("objects"))
          if (++objects == 1 && object.contains("node"))
            name = *nodes.at(object.at("node").get_ref<const std::string&>());
      names.emplace(candidate.at("id").get<std::string>(),
                    folder || name.empty() || objects > 1 ? candidate.at("title_hint").get<std::string>() : name);
    }
    return names;
  });
}
Result<QueuedRun> enqueue_run(catalog::Catalog& catalog, const fs::path& file) {
  auto checked = validate_run_plan(file,catalog.library().root());
  if (!checked) return checked.error();
  return enqueue_run(catalog,*checked);
}
Result<QueuedRun> enqueue_run(catalog::Catalog& catalog, const CheckedRun& checked) {
  return guard<QueuedRun>([&]() -> Result<QueuedRun> {
    const auto& p = checked.plan_;
    const auto& sha = checked.sha_;
    check_roots(p,catalog.library().root());
    jc::JobFilter roots;
    roots.top_level_only = true;
    for (const auto& r : take(catalog.job_store().list(roots)))
      if (r.type == "import.run") {
        const auto params = J::parse(r.params_json);
        if (params.at("plan_sha256") == sha) return QueuedRun{r.job_id, sha, true};
      }
    J params{{"plan_path", utf8(checked.file_)}, {"plan_sha256", sha}};
    jc::JobSpec parent;
    parent.type = "import.run";
    parent.params_json = params.dump();
    const auto record = take(catalog.job_store().enqueue(parent));
    ensure_children(p, params, {}, [&](auto spec) {
      spec.parent_id = record.job_id;
      return catalog.job_store().enqueue(spec);
    },true,false);
    return QueuedRun{record.job_id, sha, false};
  });
}
Result<PlanJson> run_summary(catalog::Catalog& catalog, const QueuedRun& run) {
  return guard<J>([&]() -> Result<J> {
    const auto parent = take(catalog.job_store().get(run.job_id));
    if (!parent) return error("am.jobs.not_found");
    auto loaded = guard<PlanView>([&]() -> Result<PlanView> { return load(J::parse(parent->params_json)); });
    if (!loaded) {
      if (parent->result_json) {
        auto result = J::parse(*parent->result_json);
        result["job_id"] = run.job_id;
        result["plan_sha256"] = run.plan_sha256;
        return result;
      }
      return loaded.error();
    }
    const auto& p = *loaded;
    jc::JobFilter filter;
    filter.parent_id = run.job_id;
    auto result = summary(p, take(catalog.job_store().list(filter)), run.reused);
    if(parent->result_json) {
      const auto previous=J::parse(*parent->result_json);
      if(previous.contains("candidates"))for(auto& row:result["candidates"])for(const auto& old:previous["candidates"])
        if(old.value("candidate_id",std::string{})==row.value("candidate_id",std::string{}) && old.value("message_id",std::string{})=="am.import.run.archive_host_unavailable")row=old;
    }
    result["job_id"] = run.job_id;
    result["plan_sha256"] = run.plan_sha256;
    return result;
  });
}
Result<void> register_import_jobs(jobs::HandlerRegistry& registry, catalog::Catalog& catalog, std::string device,
                                  RunHooks hooks) {
  return guard<void>([&]() -> Result<void> {
    auto state = std::make_shared<Shared>(catalog, std::move(device), std::move(hooks));
    take(registry.add("import.run", [state](const auto&) { return std::make_unique<ImportRun>(state); }));
    return registry.add("import.asset", [state](const auto&) { return std::make_unique<ImportAsset>(state); });
  });
}
}  // namespace am::import
