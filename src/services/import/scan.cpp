#include "am/services/import/scan.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <deque>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <sstream>

#include "am/domain/file_types.hpp"
#include "am/foundation/log.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/signature.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/version.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/import/project_3mf.hpp"
#include "am/services/import/exclusion_rules.hpp"
#include "am/services/import/zip_support.hpp"
#include "am/services/import/research.hpp"
#include "am/storage/archive/volume_detect.hpp"
#include "am/storage/asset_zip/probe.hpp"
#include "detail.hpp"
#include "matching.hpp"
#include "draft_scan.hpp"
#ifdef _WIN32
#include <windows.h>
#endif

namespace am::import {
namespace {
using namespace detail;
namespace fs = std::filesystem;
using J = PlanJson;
struct Name {
  std::string display, raw;
};
Name name(const fs::path& path) {
  Name result;
#ifdef _WIN32
  const auto& units = path.native();
  bool repaired = false;
  for (std::size_t i = 0; i < units.size(); ++i) {
    char32_t point = static_cast<unsigned short>(units[i]);
    if (point >= 0xd800 && point <= 0xdbff && i + 1 < units.size() && units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff)
      point = 0x10000 + ((point - 0xd800) << 10) + (static_cast<unsigned short>(units[++i]) - 0xdc00);
    else if (point >= 0xd800 && point <= 0xdfff) {
      point = 0xfffd;
      repaired = true;
    }
    if (point < 0x80)
      result.display += static_cast<char>(point);
    else if (point < 0x800) {
      result.display += static_cast<char>(0xc0 | (point >> 6));
      result.display += static_cast<char>(0x80 | (point & 63));
    } else if (point < 0x10000) {
      result.display += static_cast<char>(0xe0 | (point >> 12));
      result.display += static_cast<char>(0x80 | ((point >> 6) & 63));
      result.display += static_cast<char>(0x80 | (point & 63));
    } else {
      result.display += static_cast<char>(0xf0 | (point >> 18));
      result.display += static_cast<char>(0x80 | ((point >> 12) & 63));
      result.display += static_cast<char>(0x80 | ((point >> 6) & 63));
      result.display += static_cast<char>(0x80 | (point & 63));
    }
  }
  if (repaired) {
    std::vector<std::byte> bytes;
    for (auto unit : units) {
      const auto u = static_cast<unsigned short>(unit);
      bytes.push_back(static_cast<std::byte>(u & 255));
      bytes.push_back(static_cast<std::byte>(u >> 8));
    }
    result.raw = hex(bytes);
  }
#else
  const auto& bytes = path.native();
  bool repaired = false;
  for (std::size_t i = 0; i < bytes.size();) {
    const auto c = static_cast<unsigned char>(bytes[i]);
    std::size_t count = c < 128                  ? 1
                        : c >= 0xc2 && c <= 0xdf ? 2
                        : c >= 0xe0 && c <= 0xef ? 3
                        : c >= 0xf0 && c <= 0xf4 ? 4
                                                 : 0;
    bool valid = count && i + count <= bytes.size();
    for (std::size_t k = 1; valid && k < count; ++k) valid = (static_cast<unsigned char>(bytes[i + k]) & 0xc0) == 0x80;
    if (valid && count >= 3) {
      const auto second = static_cast<unsigned char>(bytes[i + 1]);
      valid = !(c == 0xe0 && second < 0xa0) && !(c == 0xed && second >= 0xa0) && !(c == 0xf0 && second < 0x90) &&
              !(c == 0xf4 && second >= 0x90);
    }
    if (valid) {
      result.display.append(bytes, i, count);
      i += count;
    } else {
      result.display += "\xef\xbf\xbd";
      ++i;
      repaired = true;
    }
  }
  if (repaired) result.raw = hex(std::as_bytes(std::span(bytes.data(), bytes.size())));
#endif
  return result;
}
void raw(J& value, const char* key, const Name& n) {
  if (n.raw.empty()) return;
  value[key] = n.raw;
#ifdef _WIN32
  value["raw_encoding"] = "utf-16le";
#else
  value["raw_encoding"] = "posix";
#endif
}
std::string folded(std::string_view text) {
  auto result = unicode::simple_casefold(text);
  return result ? *result : std::string(text);
}
fs::path normalized(const fs::path& path) {
  const auto absolute = paths::native(fs::absolute(path));
  const auto info = paths::node_info(absolute);
  if (info && info->cloud_placeholder) return fs::weakly_canonical(absolute.parent_path()) / absolute.filename();
  return fs::weakly_canonical(absolute);
}
bool within(const fs::path& child, const fs::path& parent) {
  const auto a_path = normalized(child);
  const auto b_path = normalized(parent);
  auto a = a_path.begin(), b = b_path.begin();
  for (; b != b_path.end(); ++a, ++b) {
    if (a == a_path.end()) return false;
#ifdef _WIN32
    if (CompareStringOrdinal(a->c_str(), static_cast<int>(a->native().size()), b->c_str(),
                             static_cast<int>(b->native().size()), TRUE) != CSTR_EQUAL)
      return false;
#else
    if (*a != *b) return false;
#endif
  }
  return true;
}
std::string numbered(char prefix, std::size_t index, unsigned width) {
  std::ostringstream out;
  out << prefix << std::setw(static_cast<int>(width)) << std::setfill('0') << index;
  return out.str();
}
std::string time_text(std::chrono::system_clock::time_point now) {
  const auto time = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &time);
#else
  gmtime_r(&time, &tm);
#endif
  char text[32]{};
  std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S", &tm);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
  std::ostringstream out;
  out << text << '.' << std::setw(3) << std::setfill('0') << ms << 'Z';
  return out.str();
}
struct Node {
  J value;
  fs::path actual, relative;
  FileKind kind = FileKind::unknown;
  RuleMatch rule;
  bool ready = false;
  bool project_3mf_by_name = false;
  J asset;
  std::vector<std::string> urls;
};
bool folder_payload(const Node& node, bool volume, const std::set<std::string>& extra) {
  if (node.ready || node.rule.confidence == Confidence::certain) return false;
  const auto kind = node.kind;
  if (volume || is_archive(kind) || kind == FileKind::stl_binary || kind == FileKind::stl_ascii ||
      kind == FileKind::obj_text || kind == FileKind::blend || kind == FileKind::ctb || kind == FileKind::gcode_text)
    return true;
  if (kind != FileKind::unknown && kind != FileKind::ole_compound) return false;

  const std::string_view filename = node.value.at("name").get_ref<const std::string&>();
  const auto dot = filename.rfind('.');
  if (dot == 0 || dot == filename.npos || dot + 1 == filename.size()) return false;
  const auto ext = folded(filename.substr(dot + 1));
  const auto* type = file_types::lookup(ext);
  if (!type) return extra.contains(ext);
  using enum file_types::Class;
  return type->group == mesh || type->group == cad || type->group == slicer;
}
struct Unit {
  J value;
  std::vector<std::size_t> members;
};
struct Candidate {
  J value;
  std::vector<std::size_t> members;
  std::size_t order = 0;
};
struct Scanner {
  const ScanRequest& request;
  J settings;
  std::vector<Node> nodes;
  J roots = J::array();
  std::vector<Unit> sets;
  std::map<std::size_t, std::size_t> node_set;
  std::set<std::size_t> unmerged_copies;
  std::uint64_t max_entries = 100000;  // Hypothesis inherited from the existing profile.
  bool incomplete = false, limited = false;
  std::set<std::string> ready_limits;
  ScanProgress progress;
  std::chrono::steady_clock::time_point last_hash_update{};
  ExclusionEngine exclusions;
  std::vector<std::string> rules;
  std::shared_ptr<archive::ZipInputJob> zip_job;
  explicit Scanner(const ScanRequest& r) : request(r), settings(r.profile.settings) {
    rules = settings.value("exclusions", J::object()).value("rules", exclusions.rule_ids());
    max_entries = settings.value("limits", J::object()).value("max_entries", max_entries);
    zip_job=scan_archive_job(r);
  }
  void cancel() const {
    if (request.stop.stop_requested() || (request.cancelled && request.cancelled())) throw error("am.import.cancelled", {}, Errc::cancelled);
  }
  void report(ScanStage stage, const fs::path& path) {
    if (!request.on_progress) return;
    progress.stage = stage;
    progress.current = path;
    request.on_progress(progress);
    cancel();
  }
  void io(const fs::path& path, ScanIo kind) const {
    cancel();
    if (request.hooks.before_io) take(request.hooks.before_io(path, kind));
  }
  void opening(const fs::path& path) const {
    io(path, ScanIo::open);
    if (request.hooks.on_open) request.hooks.on_open(path, false);
  }
  paths::NodeInfo node_info(const fs::path& path) const {
    return request.hooks.node_data ? paths::classify_windows_node(take(request.hooks.node_data(path)))
                                   : take(paths::node_info(path));
  }
  void unavailable(Node& n, const Error& cause, std::string_view code = {}) {
    incomplete = true;
    n.value["status"] = "unavailable";
    n.value["problem"] = {{"code", std::string(code.empty() ? errc_name(cause.code) : code)},
                          {"message_id", cause.message_id.empty() ? "am.import.node_unavailable" : cause.message_id}};
    AM_LOG(warning, "import", "import.scan.node_unavailable", "Source node unavailable",
           {{"path", name(n.actual).display, log::FieldKind::path}}, &cause);
  }
  void file(Node& n) {
    if(request.research) {
      if(request.research->reuse_file)if(auto cached=request.research->reuse_file(n.value)) {
        for(const auto* key:{"detected","sha256","status","problem","_cached","_ready","_asset"})if(cached->contains(key))n.value[key]=cached->at(key);
        n.ready=n.value.value("_ready",false);n.asset=n.value.value("_asset",J::object());
        // Cached recognition still passes through the same boundary and exclusion rules.
        const auto detected=n.value.value("detected",std::string{});
        for(std::uint16_t i=0;i<=static_cast<std::uint16_t>(FileKind::rtf);++i)
          if(to_string(static_cast<FileKind>(i))==detected)n.kind=static_cast<FileKind>(i);
        if(detected=="project.3mf")n.kind=FileKind::zip;
        n.rule=exclusions.evaluate({n.value["path"].get_ref<const std::string&>(),std::stoull(n.value["size"].get<std::string>()),
          detected.empty()?std::nullopt:std::optional<FileKind>{n.kind}},rules);
        return;
      }
      if(request.research->level==ResearchLevel::inventory) {
        n.rule=exclusions.evaluate({n.value["path"].get_ref<const std::string&>(),std::stoull(n.value["size"].get<std::string>()),std::nullopt},rules);
        return;
      }
      if(research_budget_exhausted(request)) {n.value["_budget_exhausted"]=true;return;}
    }
    opening(n.actual);
    auto input=take(asset_zip::import_source(n.actual,true));
    io(n.actual, ScanIo::header);
    std::array<std::uint8_t, kSignatureProbeBytes> header{};
    const auto read=take(input->read_at(0,std::as_writable_bytes(std::span(header))));
    const auto size = std::stoull(n.value["size"].get<std::string>());
    if (input->size()!=size || read < std::min<std::uint64_t>(header.size(), size))
      throw error("am.import.node_unavailable", {}, Errc::io_error);
    n.kind = detect_kind(std::span(header.data(), read), size);
    n.value["detected"] = to_string(n.kind);
    n.rule = exclusions.evaluate({n.value["path"].get_ref<const std::string&>(), size, n.kind}, rules);
    if(request.research && n.rule.confidence==Confidence::certain) return;
    if(request.research && n.kind==FileKind::zip) {
      zip_job=scan_archive_job(request);
      auto prepared=prepare_research_job(request,zip_job);
      if(!prepared) {n.value["_limit"]=zip_job->exceeded_limit();return;}
    }
    const bool skip_hash = request.research && request.research->lookup && request.research->max_object_hash_bytes &&
                           size > *request.research->max_object_hash_bytes;
    if (request.hash_inputs && skip_hash) n.value["_hash_skipped"] = "size";
    if (request.hash_inputs && !skip_hash) {
      report(ScanStage::hashes, n.actual);
      io(n.actual, ScanIo::hash);
      auto hash_state = take(asset_zip::Sha256::create());
      std::optional<ResearchScan::ImageStream> image;
      if (request.research && request.research->image_stream) image = request.research->image_stream();
      std::array<char, 65536> buffer{};
      std::uint64_t total = 0;
      while (total<size) {
        cancel();
        const auto count=take(input->read_at(total,std::as_writable_bytes(std::span(buffer))));
        if (!count) throw error("am.import.node_unavailable", {}, Errc::io_error);
        total+=count;
        const auto bytes=std::as_bytes(std::span(buffer.data(),count));
        take(hash_state.update(bytes));
        if (progress.hash_total && request.on_progress) {
          auto& done = progress.hashed_bytes;
          if (count > *progress.hash_total - done) progress.hash_total.reset();
          else done += count;
          const auto now = std::chrono::steady_clock::now();
          // Hypothesis: match the GUI sampling interval, even for very large files.
          if (!progress.hash_total || done == *progress.hash_total ||
              now - last_hash_update >= std::chrono::milliseconds(100)) {
            last_hash_update = now;
            report(ScanStage::hashes, n.actual);
          }
        }
        if (image) take(image->write(bytes));
      }
      n.value["sha256"] = hex(take(hash_state.finish()));
      if (image) {
        auto value = take(image->finish());
        if (!value.empty()) n.value["_image"] = std::move(value);
      }
    }
    if (n.kind == FileKind::zip) {
      report(ScanStage::archives, n.actual);
      io(n.actual, ScanIo::zip_probe);
      if (request.hooks.on_open) request.hooks.on_open(n.actual, false);
      auto source = take(asset_zip::import_source(n.actual, true));
      const auto probe = take(archive::ZipInput::probe(source,n.actual,zip_job,{},request.stop));
      n.ready = probe.outcome == asset_zip::ProbeOutcome::own ||
                probe.outcome == asset_zip::ProbeOutcome::own_corrupt ||
                probe.outcome == asset_zip::ProbeOutcome::own_unsupported_version;
      if (n.ready) {
        n.asset = {{"valid", false}};
        if(probe.error) n.asset["probe_error"]=probe.error->message_id;
        if(probe.error && probe.error->message_id=="am.zip.duplicate_name") n.asset["manifest_detected"]=true;
        repository::ContainerContents contents;
        if(request.research) n.asset["valid"]=probe.outcome==asset_zip::ProbeOutcome::own;
        else {
          repository::ContainerVerifyOptions options;
          options.zip_limits=zip_job->limits().zip;
          options.read=take(zip_job->verification(source,n.actual,request.stop));
          auto result=repository::verify_container(n.actual,options,&contents);
          cancel();
          if (!result && result.error().code==Errc::cancelled) throw result.error();
          if (result && result->error && result->error->code==Errc::cancelled) throw *result->error;
          if (auto limit=zip_job->exceeded_limit(); !limit.empty()) {
            incomplete=true;
            ready_limits.insert(limit);
            n.asset["limited"]=true;
            return;
          }
          auto verified=take(std::move(result));
          n.asset["valid"] = !verified.error.has_value() && probe.outcome == asset_zip::ProbeOutcome::own;
        }
        if (contents.document) {
          const auto& manifest = contents.document->known();
          if (manifest.contains("asset") && manifest["asset"].is_object()) {
            const auto& asset = manifest["asset"];
            if (asset.contains("id") && asset["id"].is_string()) n.asset["asset_id"] = asset["id"].get<std::string>();
            if (asset.contains("revision") && asset["revision"].is_number_unsigned())
              n.asset["revision"] = asset["revision"].get<std::uint64_t>();
            if (n.asset.contains("asset_id") && n.asset.contains("revision"))
              n.value["_import_asset"] = {{"asset", n.asset["asset_id"]}, {"rev", n.asset["revision"]},
                {"manifest_sha256", detail::hash(contents.manifest_text)}};
          }
        }
      } else if (probe.outcome == asset_zip::ProbeOutcome::foreign_zip) {
        auto input_archive = archive::ZipInput::open(n.actual,zip_job);
        if(input_archive) {
          const auto recognized=detect_project_3mf(*input_archive);
          if(project_3mf(recognized)) {
            n.value["detected"]="project.3mf";
            n.project_3mf_by_name=recognized->basis==Project3mfBasis::name;
          }
        }
      }
    }
    if (!request.research && folded(name(n.actual.extension()).display) == ".url" &&
        settings.value("provenance", J::object()).value("url_files", std::string("suggest")) == "suggest") {
      io(n.actual, ScanIo::shortcut);
      std::string line;
      bool first = true, section = false;
      auto parse_line = [&] {
        if (first && line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
        first = false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with('[')) {
          section = folded(line) == "[internetshortcut]";
        } else if (section && line.size() >= 4 && folded(line.substr(0, 4)) == "url=") {
          if (n.urls.size() == kShortcutLinks) return false;
          n.urls.push_back(name(fs::path(std::u8string(line.begin() + 4, line.end()))).display);
        }
        line.clear();
        return true;
      };
      auto discard = [&] {
        n.urls.clear();
        n.value["problem"] = {{"code","shortcut_limit_exceeded"},{"message_id","am.import.shortcut_limit_exceeded"}};
      };
      if (size > kShortcutBytes) return discard();
      std::array<char,8192> chunk{};
      std::uint64_t offset=0;
      while (offset<size) {
        cancel();
        const auto count=take(input->read_at(offset,std::as_writable_bytes(std::span(chunk))));
        if (!count) throw error("am.import.node_unavailable", {}, Errc::io_error);
        offset+=count;
        for (const auto ch : std::string_view(chunk.data(),count)) {
          if (ch == '\n') {
            if (!parse_line()) return discard();
          } else {
            if (line.size() == kShortcutLineBytes) return discard();
            line += ch;
          }
        }
      }
      if (!line.empty() && !parse_line()) discard();
    }
  }
  void walk(bool defer_files) {
    std::vector<std::size_t> files;
    if (defer_files) progress.hash_total = 0;
    struct Pending {
      fs::path actual, relative;
      std::size_t root;
      bool top;
    };
    std::vector<fs::path> resolved;
    for (std::size_t ri = 0; ri < request.roots.size(); ++ri) {
      cancel();
      fs::path actual;
      bool lookup_directory = false;
      try {
        io(request.roots[ri], ScanIo::stat);
        const auto info = node_info(request.roots[ri]);
        lookup_directory = info.kind == paths::NodeKind::directory;
        actual = request.research && info.kind==paths::NodeKind::link ?
            fs::weakly_canonical(paths::native(request.roots[ri].parent_path()))/request.roots[ri].filename() :
            info.cloud_placeholder ? normalized(request.roots[ri]) : fs::canonical(paths::native(request.roots[ri]));
      } catch (const Error& e) {
        throw error("am.import.root_unavailable", {}, e.code).caused_by(e);
      } catch (const std::exception&) {
        throw error("am.import.root_unavailable", {}, Errc::io_error);
      }
      const auto root_name = name(actual);
      J root = {{"path", root_name.display}};
      if (request.research && request.research->lookup) root["_lookup_directory"] = lookup_directory;
      raw(root, "path_raw", root_name);
      roots.push_back(root);
      resolved.push_back(std::move(actual));
    }
    for (std::size_t ri = 0; ri < resolved.size(); ++ri) {
      std::deque<Pending> pending{{resolved[ri], {}, ri, true}};
      bool truncated = false;
      while (!pending.empty()) {
        cancel();
        if (nodes.size() >= max_entries) {
          limited = incomplete = true;
          AM_LOG(warning, "import", "import.scan.limit_reached", "Import scan limit reached",
                 {{"limit", std::string("max_entries")}});
          break;
        }
        auto p = std::move(pending.back());
        pending.pop_back();
        Node n;
        n.actual = p.actual;
        n.relative = p.relative;
        const auto display = name(p.relative);
        auto relative = display.display;
#ifdef _WIN32
        std::replace(relative.begin(), relative.end(), '\\', '/');
#endif
        const auto original = name(p.actual.filename());
        n.value = {{"root", p.root},
                   {"path", relative},
                   {"name", original.display},
                   {"kind", "other"},
                   {"status", "available"}};
        raw(n.value, "name_raw", original);
        raw(n.value, "path_raw", display);
        try {
          if (!p.top) io(p.actual, ScanIo::stat);
          const auto info = node_info(p.actual);
          const bool link = info.kind == paths::NodeKind::link;
          const auto kind = link                                      ? "symlink"
                            : info.kind == paths::NodeKind::directory ? "directory"
                            : info.kind == paths::NodeKind::file      ? "file"
                                                                      : "other";
          n.value["kind"] = kind;
          if (!link) {
            if (!info.mtime_ns) throw error("am.import.node_unavailable", {}, Errc::io_error);
            n.value["mtime_ns"] = std::to_string(*info.mtime_ns);
            if (info.kind == paths::NodeKind::file) {
              if (!info.size) throw error("am.import.node_unavailable", {}, Errc::io_error);
              n.value["size"] = std::to_string(*info.size);
              if (info.cloud_placeholder)
                unavailable(n, error("am.import.cloud_placeholder", {}, Errc::incomplete), "cloud_placeholder");
              else if (defer_files) {
                files.push_back(nodes.size());
                if (progress.hash_total) {
                  if (*info.size > UINT64_MAX - *progress.hash_total) progress.hash_total.reset();
                  else *progress.hash_total += *info.size;
                }
              } else
                file(n);
              ++progress.files;
            } else if (info.kind == paths::NodeKind::directory) {
              report(ScanStage::walk, p.actual);
              io(p.actual, ScanIo::enumerate);
              const auto less = [](const auto& a, const auto& b) {
                const auto x = name(a), y = name(b);
                return x.display == y.display ? a.native() < b.native() : x.display < y.display;
              };
              const auto capacity = max_entries - nodes.size() - 1;
              std::set<fs::path, decltype(less)> children(less);
              n.value["empty"] = true;
              take(paths::visit_directory(p.actual,[&](const fs::path& child) {
                cancel();
                n.value["empty"] = false;
                // In DFS every child precedes all pending siblings of its ancestors.
                if (children.size() + pending.size() >= capacity) {
                  truncated = true;
                  if (!pending.empty()) pending.pop_front();
                  else if (children.empty() || !less(child,*children.rbegin())) return;
                  else children.erase(std::prev(children.end()));
                }
                children.insert(child);
                if (request.hooks.on_pending) request.hooks.on_pending(pending.size()+children.size());
              }));
              for (auto it = children.rbegin(); it != children.rend(); ++it)
                pending.push_back({p.actual / *it, p.relative / *it, p.root, false});
            }
          }
        } catch (const Error& e) {
          if (e.code == Errc::cancelled) throw;
          if(request.research && n.kind==FileKind::zip && !zip_job->exceeded_limit().empty()) {n.value["_limit"]=zip_job->exceeded_limit();incomplete=true;}
          else {
            if (p.top && !(request.research && request.research->lookup))
              throw error("am.import.root_unavailable", {}, e.code).caused_by(e);
            unavailable(n, e);
          }
        } catch (const std::exception&) {
          auto e = error("am.import.node_unavailable", {}, Errc::io_error);
          if (p.top && !(request.research && request.research->lookup))
            throw error("am.import.root_unavailable", {}, Errc::io_error);
          unavailable(n, e);
        }
        nodes.push_back(std::move(n));
        ++progress.nodes;
        if (request.on_progress) report(ScanStage::walk, nodes.back().value["kind"] == "directory" ? p.actual : p.actual.parent_path());
      }
      if (truncated) {
        limited = incomplete = true;
        AM_LOG(warning, "import", "import.scan.limit_reached", "Import scan limit reached",
               {{"limit", std::string("max_entries")}});
      }
      if (limited) {
        if (request.research && request.research->lookup)
          for (auto i = ri; i < resolved.size(); ++i) roots[i]["_lookup_truncated"] = true;
        break;
      }
    }
    // Drafts with hashing: process the same nodes in DFS order, without another
    // traversal or a second file open. Keep root failures fatal as in the walk.
    if (progress.hash_total == 0) progress.hash_total.reset();
    for (auto index : files) {
      auto& node = nodes[index];
      auto failed = [&](const Error& e) {
        if (e.code == Errc::cancelled) throw e;
        if (node.relative.empty()) throw error("am.import.root_unavailable", {}, e.code).caused_by(e);
        progress.hash_total.reset();
        report(ScanStage::walk, node.actual.parent_path());
        unavailable(node, e);
      };
      try {
        file(node);
      } catch (const Error& e) {
        failed(e);
      } catch (const std::exception&) {
        failed(error("am.import.node_unavailable", {}, Errc::io_error));
      }
    }
    std::sort(nodes.begin(), nodes.end(), [](const auto& a, const auto& b) {
      if (a.value["root"] != b.value["root"]) return a.value["root"] < b.value["root"];
      const auto x = a.value["path"].template get<std::string>(), y = b.value["path"].template get<std::string>();
      return x == y ? a.relative.native() < b.relative.native() : x < y;
    });
    for (std::size_t i = 0; i < nodes.size(); ++i) nodes[i].value["id"] = numbered('n', i + 1, 6);
  }
  void volumes() {
    archive::VolumeNamingRules config;
    const auto v = settings.value("volumes", J::object());
    config.rar_part = v.value("rar_part", true);
    config.rar_old = v.value("rar_old", true);
    config.split_numeric = v.value("split_numeric", true);
    config.zip_split = v.value("zip_split", true);
    config.copy_suffix = v.value("copy_suffix", false);
    config.copy_suffix_extensions = v.value("copy_suffix_extensions", config.copy_suffix_extensions);
    std::map<fs::path, std::vector<std::size_t>> directories;
    for (std::size_t i = 0; i < nodes.size(); ++i)
      if (nodes[i].value["kind"] == "file" && !nodes[i].ready &&
          nodes[i].value.value("detected", std::string{}) != "project.3mf")
        directories[nodes[i].actual.parent_path()].push_back(i);
    for (const auto& [key, members] : directories) {
      (void)key;
      cancel();
      std::vector<std::string> names;
      std::map<std::string, std::size_t> by_name;
      for (auto index : members) {
        const auto value = name(nodes[index].actual.filename()).display;
        names.push_back(value);
        by_name[value] = index;
      }
      const auto grouping = take(archive::group_volumes(names, config));
      for (const auto& copied : grouping.unmerged_copies) {
        unmerged_copies.insert(by_name.at(copied));
        if(request.research)nodes[by_name.at(copied)].value["_volume_copy_unmerged"]=true;
      }
      for (const auto& set : grouping.volume_sets) {
        Unit unit;
        unit.value = {{"id", numbered('v', sets.size() + 1, 4)},
                      {"scheme", archive::to_string(set.scheme)},
                      {"base", set.base},
                      {"members", J::array()},
                      {"missing_indices", set.missing_indices},
                      {"confirmed", false}};
        for (const auto& member : set.members) {
          const auto index = by_name.at(member);
          unit.members.push_back(index);
          unit.value["members"].push_back(nodes[index].value["id"]);
          node_set[index] = sets.size();
        }
        sets.push_back(std::move(unit));
      }
    }
  }
  std::vector<std::string> components(std::string_view path) const {
    std::vector<std::string> result;
    std::size_t at = 0;
    while (at < path.size()) {
      auto end = path.find('/', at);
      if (end == std::string_view::npos) end = path.size();
      result.emplace_back(path.substr(at, end - at));
      at = end + 1;
    }
    return result;
  }
  std::string boundary(std::size_t index) const {
    const auto& n = nodes[index];
    const auto root = n.value["root"].get<std::size_t>();
    if (request.single_candidate) return "single";
    if (!folder_keys.empty()) return folder_keys[index];
    if (settings.value("boundaries", J::object()).value("candidate", std::string("root")) == "root")
      return "root:" + std::to_string(root);
    const auto parts = components(n.value["path"].get<std::string>());
    const auto context = settings.value("boundaries", J::object()).value("context_levels", std::uint64_t{0});
    const auto depth = n.value["kind"] == "directory" ? parts.size() : parts.empty() ? 0 : parts.size() - 1;
    if (depth > context) {
      std::string base;
      for (std::size_t k = 0; k <= context; ++k) {
        if (k) base += '/';
        base += parts[k];
      }
      return std::to_string(root) + ":" + base;
    }
    if (n.value["kind"] == "directory") return {};
    return "loose:" + std::to_string(root) + ":" + n.value["id"].get<std::string>();
  }
  // Parent paths precede children in the scanner's sort order, even when
  // siblings with punctuation interleave. Use native paths for repaired names.
  std::vector<std::string> folder_keys;
  std::vector<BoundaryDetail> details;
  std::map<std::string, std::size_t> boundary_details;
  void propose_folders(const std::vector<std::size_t>& parents, const std::vector<bool>& payload);
  std::vector<Candidate> candidates(DraftScan*);
};
void reason(J& candidate, std::string value) {
  auto& reasons = candidate["reasons"];
  if (std::find(reasons.begin(), reasons.end(), value) == reasons.end()) reasons.push_back(std::move(value));
}
void Scanner::propose_folders(const std::vector<std::size_t>& parents, const std::vector<bool>& payload) {
  const auto count = nodes.size();
  folder_keys.resize(count);
  struct Summary {
    std::size_t parent, files = 0, children = 0;
    bool own = false, part = false, has_parts = false, outside = false;
    std::set<std::string> archives;
    bool useful() const { return own || has_parts || children; }
  };
  std::set<std::string> parts;
  for (const auto& part : settings.at("boundaries").value("parts", std::vector<std::string>{}))
    parts.insert(folded(part));
  std::vector<Summary> tree(count);
  for (std::size_t i = 0; i < count; ++i) {
    cancel();
    const auto& n = nodes[i];
    auto& s = tree[i];
    s.parent = parents[i] == i ? count : parents[i];
    if (n.value["kind"] == "directory") {
      s.part = parts.contains(folded(n.value["name"].get_ref<const std::string&>()));
    } else if (!n.ready && n.value["kind"] == "file") {
      s.files = 1;
      const auto volume = node_set.find(i);
      const bool archive = is_archive(n.kind) && n.value.value("detected", "") != "project.3mf";
      s.own = payload[i];
      if (s.own && s.parent != count && (archive || volume != node_set.end())) {
        const auto base = volume == node_set.end() ? name(n.relative.stem()).display
                                                  : sets[volume->second].value.at("base").get<std::string>();
        tree[s.parent].archives.insert(folded(base));
      }
    }
  }
  for (auto i = count; i-- > 0;) {
    const auto& s = tree[i];
    if (s.parent == count) continue;
    auto& parent = tree[s.parent];
    parent.files += s.files;
    if (!s.useful()) continue;
    if (nodes[i].value["kind"] != "directory") parent.own = true;
    else if (s.part) parent.has_parts = true;
    else ++parent.children;
  }
  for (std::size_t i = 0; i < count; ++i) {
    cancel();
    auto& s = tree[i];
    const auto& n = nodes[i];
    auto& key = folder_keys[i];
    if (s.parent != count) {
      key = folder_keys[s.parent];
      s.outside = tree[s.parent].outside;
    }
    if (!key.empty() || s.outside || n.ready) continue;
    const auto id = n.value["id"].get<std::string>();
    auto explain = [&](BoundaryReason code) {
      if (!key.empty()) boundary_details.emplace(key, details.size());
      details.push_back({id, {}, code, s.children, s.archives.size(), s.outside ? s.files : 0});
    };
    if (!s.useful()) {
      s.outside = true;
      explain(BoundaryReason::outside);
    } else if (n.value["kind"] != "directory") {
      if (const auto set = node_set.find(i); set != node_set.end() && sets[set->second].members.front() != i)
        continue;  // The group uses its first volume's key and explanation.
      key = (s.parent == count ? "file:" : "loose:") + id;
      explain(s.parent == count ? BoundaryReason::own_payload : BoundaryReason::loose);
    } else if (s.children >= 2) {
      explain(BoundaryReason::branching);
    } else if (!s.own && !s.has_parts) {
      explain(BoundaryReason::intermediate);
    } else {
      key = "folder:" + id;
      explain(s.archives.size() > 1 ? BoundaryReason::multiple_archives :
              s.children ? BoundaryReason::mixed :
              s.own ? BoundaryReason::own_payload : BoundaryReason::parts_only);
    }
  }
}

std::vector<Candidate> Scanner::candidates(DraftScan* draft) {
  const bool by_payload = request.profile.uses_payload_dir();
  const bool folders = !request.single_candidate && by_payload;
  if (folders || draft) {
    std::set<std::string> extra;
    if (by_payload)
      for (const auto& ext : settings.at("boundaries").value("payload_extensions", std::vector<std::string>{}))
        extra.insert(folded(ext));
    std::vector<bool> payload(nodes.size());
    std::vector<std::size_t> parents;
    parents.reserve(nodes.size());
    std::map<fs::path, std::size_t> dirs;
    for (const auto& n : nodes) {
      cancel();
      if (n.relative.empty()) dirs.clear();
      const auto i = parents.size();
      parents.push_back(n.relative.empty() ? i : dirs.at(n.relative.parent_path()));
      if (n.value["kind"] == "directory") dirs.emplace(n.relative, i);
      else if (n.value["kind"] == "file") payload[i] = !by_payload || folder_payload(n, node_set.contains(i), extra);
    }
    // A volume set has one boundary. An excluded member cannot start one,
    // but must follow the other volumes through regrouping and outside counts.
    if (by_payload) {
      for (const auto& set : sets) {
        const auto& members = set.members;
        if (std::any_of(members.begin(), members.end(), [&](auto i) { return payload[i]; }))
          for (auto i : members) payload[i] = true;
      }
    }
    if (folders) propose_folders(parents, payload);
    if (draft) {
      draft->parents = std::move(parents);
      draft->payload = std::move(payload);
    }
  }
  std::map<std::string, Candidate> groups;
  std::set<std::string> separated;
  for (std::size_t i = 0; i < nodes.size(); ++i)
    if (nodes[i].ready) separated.insert(boundary(i));
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    cancel();
    const auto& n = nodes[i];
    auto key = n.ready ? "ready:" + n.value["id"].get<std::string>() : boundary(i);
    const auto set = node_set.find(i);
    bool kept = false;
    if (set != node_set.end()) {
      const auto first = sets[set->second].members.front();
      key = boundary(first);
      for (auto member : sets[set->second].members) kept = kept || boundary(member) != key;
    }
    if (key.empty()) {
      if (!draft || n.value["kind"] == "directory") continue;
      key = "outside";
    }
    auto [it, added] = groups.try_emplace(key);
    auto& c = it->second;
    if (added) {
      c.order = i;
      const auto root = n.value["root"].get<std::size_t>();
      std::string base;
      const auto leaf = settings.value("boundaries", J::object()).value("candidate", std::string("root")) ==
                            "leaf_dir_with_payload" &&
                        !request.single_candidate;
      if (leaf && !key.starts_with("loose:") && !n.ready) {
        const auto parts = components(n.value["path"].get<std::string>());
        const auto count = settings.value("boundaries", J::object()).value("context_levels", std::uint64_t{0}) + 1;
        for (std::size_t k = 0; k < std::min<std::uint64_t>(parts.size(), count); ++k) {
          if (k) base += '/';
          base += parts[k];
        }
      }
      if (folders && n.value["kind"] == "directory") base = n.value.at("path");
      std::string title = n.value["name"].get<std::string>();
      if (request.single_candidate) title = "Selected sources";
      if (!base.empty()) {
        auto parts = components(base);
        title = parts.back();
      }
      c.value = {{"kind", n.ready ? "ready_asset" : "new_asset"},
                 {"root", root},
                 {"base_path", base},
                 {"title_hint", title},
                 {"context", J::object()},
                 {"confidence", key.starts_with("loose:") ? "low"
                                : leaf                    ? "medium"
                                                          : "high"},
                 {"reasons", J::array()},
                 {"inputs", J::array()},
                 {"entries", J::array()},
                 {"directories", J::array()},
                 {"volume_sets", J::array()},
                 {"suggested_links", J::array()},
                 {"matches", J::array()},
                 {"warnings", J::array()},
                 {"action", "import"}};
      if (folders && !n.ready && key != "outside") {
        const auto why = details.at(boundary_details.at(key)).reason;
        if (why == BoundaryReason::mixed || why == BoundaryReason::multiple_archives)
          c.value["confidence"] = "medium";
      }
      c.value["filtered_links"] = J::array();
      const auto initial = n.ready && n.asset.value("limited",false) ? "archive_limit_exceeded"
                           : n.ready ? (n.asset.value("valid", false) ? "ready_asset_manifest" : "ready_asset_invalid")
                           : request.single_candidate                                ? "user_single"
                           : key.starts_with("loose:")                               ? "loose_file_in_context"
                           : leaf || folders                                         ? "depth_rule"
                           : n.value["path"] == "" && n.value["kind"] == "directory" ? "root_directory"
                                                                                     : "root_file";
      reason(c.value, initial);
      if (n.ready) {
        if (!n.asset.value("valid", false)) c.value["action"] = "ask";
        for (const auto* field : {"asset_id", "revision"})
          if (n.asset.contains(field)) c.value[field] = n.asset[field];
        if(n.asset.value("probe_error",std::string{})=="am.zip.duplicate_name") c.value["warnings"].push_back(n.asset["probe_error"]);
        if(n.asset.value("manifest_detected",false)) c.value["warnings"].push_back("am.import.ready_asset_manifest_detected");
      }
      if ((leaf && !n.ready) || folders) {
        const auto parts = components(n.value["path"].get<std::string>());
        const auto context = settings.value("boundaries", J::object()).value("context_levels", std::uint64_t{0});
        const auto label = settings.value("provenance", J::object()).value("parent_as", std::string{});
        if (!label.empty()) {
          c.value["context"]["sources"] = J::array();
          const auto ancestors = !folders && n.value["kind"] == "directory" ? parts.size() :
                                 parts.empty() ? 0 : parts.size() - 1;
          for (std::size_t k = 0; k < (folders ? ancestors : std::min<std::uint64_t>(context, ancestors)); ++k)
            c.value["context"]["sources"].push_back({{"kind", label}, {"name", parts[k]}, {"confirmed", false}});
        }
      }
    }
    c.members.push_back(i);
    if (kept) reason(c.value, "volume_set_kept_together");
  }
  std::vector<Candidate> result;
  for (auto& [key, c] : groups) {
    bool payload = false;
    std::set<std::size_t> included_sets;
    std::map<std::string, std::string> case_names;
    bool collision = false;
    std::vector<std::size_t> free_files;
    for (auto index : c.members) {
      const auto& n = nodes[index];
      const auto id = n.value["id"].get<std::string>();
      if(n.project_3mf_by_name)reason(c.value,"project_3mf_by_name");
      if (n.value["status"] == "unavailable") {
        reason(c.value, "has_unavailable");
        c.value["action"] = "ask";
        payload = true;
      }
      if (n.value["kind"] == "directory") {
        c.value["directories"].push_back(id);
        if (n.value["status"] == "unavailable" || n.value.value("empty", false)) free_files.push_back(index);
        continue;
      }
      std::string decision = n.value["status"] == "unavailable"                           ? "ask"
                             : n.value["kind"] == "symlink" || n.value["kind"] == "other" ? "skip"
                             : n.rule.confidence == Confidence::certain                   ? "exclude"
                             : n.rule.confidence == Confidence::probable                  ? "ask"
                                                                                          : "include";
      if (n.ready && n.rule.confidence != Confidence::none) {
        decision = "ask";
        reason(c.value, "ready_asset_exclusion_conflict");
      }
      J entry = {{"node", id}, {"decision", decision}};
      if (n.value["kind"] == "symlink") entry["explanation_id"] = "am.import.link_not_followed";
      if (n.rule.confidence != Confidence::none) {
        static const std::map<std::string, std::string> explanations{
            {"macos.appledouble", "am.import.exclusion.appledouble"},
            {"macos.macosx_dir", "am.import.exclusion.macosx_dir"},
            {"macos.ds_store", "am.import.exclusion.ds_store"},
            {"windows.thumbs_db", "am.import.exclusion.thumbs_db"},
            {"windows.desktop_ini", "am.import.exclusion.desktop_ini"},
            {"os.icon_r", "am.import.exclusion.icon_r"}};
        entry["rule_id"] = n.rule.rule_id;
        entry["confidence"] = n.rule.confidence == Confidence::certain ? "certain" : "probable";
        entry["explanation_id"] =
            n.rule.explanation_id.empty() ? explanations.at(n.rule.rule_id) : n.rule.explanation_id;
      }
      if (decision == "include" || decision == "ask") payload = true;
      if (decision == "ask") c.value["action"] = "ask";
      c.value["entries"].push_back(entry);
      auto relative = n.value["path"].get<std::string>();
      if (relative.empty()) relative = n.value["name"].get<std::string>();
      const auto identity = folded(relative);
      auto [found, unique] = case_names.emplace(identity, relative);
      if (!unique && found->second != relative) collision = true;
      if (n.value["kind"] != "file") {
        if (n.value["status"] == "unavailable") free_files.push_back(index);
        continue;
      }
      const auto volume = node_set.find(index);
      if (unmerged_copies.contains(index)) reason(c.value, "volume_copy_unmerged");
      if (volume != node_set.end()) {
        if (included_sets.insert(volume->second).second) {
          const auto& set = sets[volume->second];
          c.value["volume_sets"].push_back(set.value);
          c.value["inputs"].push_back(
              {{"kind", "multivolume_archive"}, {"objects", J::array({{{"volume_set", set.value["id"]}}})}});
          reason(c.value, "volume_set_unconfirmed");
          c.value["action"] = "ask";
        }
      } else if (n.ready || (is_archive(n.kind) && n.value.value("detected", std::string{}) != "project.3mf"))
        c.value["inputs"].push_back({{"kind", "archive"}, {"objects", J::array({{{"node", id}}})}});
      else
        free_files.push_back(index);
      for (const auto& url : n.urls) {
        bool ad = false;
        for (const auto& pattern :
             settings.value("provenance", J::object()).value("url_ad_patterns", std::vector<std::string>{})) {
          auto expression = pattern;
          auto flags = std::regex::ECMAScript;
          if (expression.starts_with("(?i)")) {
            expression.erase(0, 4);
            flags |= std::regex::icase;
          }
          ad = ad || std::regex_search(url, std::regex(expression, flags));
        }
        c.value[ad ? "filtered_links" : "suggested_links"].push_back(
            {{"url", url}, {"confirmed", false}, {"ad", ad}, {"node", id}});
      }
    }
    const auto leaf =
        settings.value("boundaries", J::object()).value("candidate", std::string("root")) == "leaf_dir_with_payload" &&
        !request.single_candidate;
    if (separated.contains(key)) reason(c.value, "ready_asset_separated");
    if (key == "outside") {
      draft->outside.push_back(std::move(c.value));
      continue;
    }
    if (!payload && c.value["kind"] != "ready_asset" && (leaf || separated.contains(key))) {
      for (auto index : c.members)
        if (nodes[index].value["kind"] == "directory" && !nodes[index].value.value("empty", false))
          nodes[index].value["excluded_only"] = true;
      if (draft) draft->outside.push_back(std::move(c.value));
      continue;
    }
    if (collision) c.value["warnings"].push_back("case_collision");
    if (!free_files.empty()) {
      J objects = J::array();
      for (auto index : free_files) objects.push_back({{"node", nodes[index].value["id"]}});
      c.value["inputs"].push_back(
          {{"kind", free_files.size() == 1 && c.value["directories"].empty() ? "file" : "directory"},
           {"objects", objects}});
    }
    if (c.value["inputs"].empty() && !c.value["directories"].empty())
      c.value["inputs"].push_back(
          {{"kind", "directory"}, {"objects", J::array({{{"node", c.value["directories"][0]}}})}});
    result.push_back(std::move(c));
  }
  std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.order < b.order; });
  std::size_t input_id = 0;
  for (std::size_t i = 0; i < result.size(); ++i) {
    result[i].value["id"] = numbered('c', i + 1, 4);
    if (folders && result[i].value["kind"] != "ready_asset") {
      auto key = boundary(result[i].order);
      if (const auto set = node_set.find(result[i].order); set != node_set.end())
        key = boundary(sets[set->second].members.front());
      details.at(boundary_details.at(key)).candidate = result[i].value["id"];
    }
    for (auto& input : result[i].value["inputs"]) input["id"] = numbered('i', ++input_id, 6);
  }
  return result;
}

}  // namespace
PlanJson describe_source_path(const std::filesystem::path& path) {
  const auto source = name(path);
  J out{{"path", source.display}};
  raw(out, "path_raw", source);
  return out;
}
Result<void> validate_scan_paths(const ScanRequest& request, const std::optional<fs::path>& output) {
  try {
    for (const auto& root : request.roots) {
      if (request.library && (within(*request.library, root) || within(root, *request.library)))
        return error("am.import.library_overlaps_source");
      if (output && within(*output, root)) return error("am.import.output_inside_source");
    }
    return {};
  } catch (const std::exception&) {
    return error("am.import.root_unavailable", {}, Errc::io_error);
  } catch (...) {
    return error("am.import.root_unavailable", {}, Errc::io_error);
  }
}
Result<SourceInventory> scan_sources(const ScanRequest& request) {
  return detail::inventory(request, nullptr);
}
Result<SourceInventory> detail::inventory(const ScanRequest& request, DraftScan* draft) {
  try {
    take(validate_profile(request.profile));
    if (request.roots.empty() || (request.skip_identical && !request.hash_inputs))
      return error("am.import.arguments_invalid");
    take(validate_scan_paths(request));
    const auto start = std::chrono::steady_clock::now();
    Scanner scanner(request);
    struct ScanEnd {
      Scanner& scanner;
      const ScanRequest& request;
      std::chrono::steady_clock::time_point start;
      std::uint64_t candidates = 0;
      bool finished = false;
      ~ScanEnd() {
        AM_LOG(info, "import", "import.scan.finished", "Import scan finished",
               {{"nodes", scanner.progress.nodes},
                {"candidates", candidates},
                {"profile", request.profile.settings["id"].get<std::string>()},
                {"completeness", finished && !scanner.incomplete ? std::string("complete") : std::string("incomplete")},
                {"outcome", finished ? std::string("finished") : std::string("stopped")},
                {"duration_ms", static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                              std::chrono::steady_clock::now() - start)
                                                              .count())}});
      }
    } end{scanner, request, start};
    AM_LOG(info, "import", "import.scan.started", "Import scan started",
           {{"profile", request.profile.settings["id"].get<std::string>()}});
    scanner.walk(draft && request.hash_inputs);
    scanner.volumes();
    auto candidates = scanner.candidates(draft);
    end.candidates = candidates.size();
    scanner.cancel();
    J nodes = J::array(), output = J::array();
    std::uint64_t files = 0, unavailable = 0;
    for (auto& node : scanner.nodes) {
      files += node.value["kind"] == "file";
      unavailable += node.value["status"] == "unavailable";
      if(request.research) {
        node.value["_ready"]=node.ready;
        if(node.ready)node.value["_asset"]=node.asset;
        if(node.rule.confidence!=Confidence::none)node.value["_exclusion"]={{"rule",node.rule.rule_id},{"confidence",node.rule.confidence==Confidence::certain?"certain":"probable"},{"basis",node.rule.signature_confirmed?"signature":"name"}};
      }
      nodes.push_back(std::move(node.value));
    }
    for (auto& c : candidates) output.push_back(std::move(c.value));
    std::vector<std::string> not_applied;
    for (const auto* key : {"previews", "groups"})
      if (request.profile.settings.contains(key)) not_applied.push_back(key);
    const auto limits=snapshot_import_limits(request.profile);
    J value = {
        {"created_at", time_text(request.hooks.clock ? request.hooks.clock() : std::chrono::system_clock::now())},
        {"profile",
         {{"id", request.profile.settings["id"]},
          {"version", 1},
          {"sha256", request.profile.sha256},
          {"not_applied", not_applied}}},
        {"mode", request.profile.settings.value("mode", J::object()).value("strict", true) ? "strict" : "partial"},
        {"roots", scanner.roots},
        {"scan",
         {{"completeness", scanner.incomplete ? "incomplete" : "complete"},
          {"limits_hit", scanner.limited ? J::array({"max_entries"}) : J::array()},
          {"counts", {{"nodes", nodes.size()}, {"files", files}, {"unavailable", unavailable}}}}},
        {"nodes", std::move(nodes)},
        {"candidates", std::move(output)}};
    value["profile"]["limits"]={{"max_entries",std::to_string(limits.max_entries)},{"max_unpacked_bytes",std::to_string(limits.max_unpacked_bytes)},
      {"max_ratio",limits.max_ratio},{"max_seconds_per_container",std::to_string(limits.max_seconds_per_container)},{"max_temp_bytes",std::to_string(limits.max_temp_bytes)},
      {"max_depth",std::to_string(limits.max_depth)}};
    value["archives"]=J::array(); value["archive_entries"]=J::array();
    SourceInventory plan{std::move(value), std::move(scanner.details), request.profile.uses_payload_dir()};
    for (const auto& limit:scanner.ready_limits) plan.value["scan"]["limits_hit"].push_back(limit);
    if(request.research) {
      plan.value["_volume_hypotheses"]=J::array();
      for(const auto& c:plan.value["candidates"])plan.value["_volume_hypotheses"].push_back({{"volume_sets",c["volume_sets"]}});
    }
    if(!request.research || request.research->level!=ResearchLevel::inventory)
      take(inventory_zip_entries(plan,request,scanner.zip_job));
    // Volume verification may resolve its own question. A loose boundary still needs confirmation.
    if (!scanner.folder_keys.empty())
      for (auto& c : plan.value["candidates"])
        if (c.at("confidence") == "low") c["action"] = "ask";
    scanner.incomplete = plan.value["scan"]["completeness"] != "complete";
    end.finished = true;
    return plan;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error("am.import.out_of_memory", {}, Errc::resource_exhausted);
  } catch (const std::exception& e) {
    return error("am.import.scan_failed", e.what(), Errc::io_error);
  } catch (...) {
    return error("am.import.scan_failed", {}, Errc::io_error);
  }
}
ImportPlan detail::finish_plan(PlanJson value) {
  for (auto& node : value.at("nodes")) node.erase("_import_asset");
  value["format"] = "am-import-plan";
  value["version"] = 6;
  value["generator"] = {{"name", "am"}, {"version", kAppVersion}};
  return ImportPlan{std::move(value)};
}
Result<ImportPlan> scan(const ScanRequest& request, std::size_t* outside_files) {
  try {
    auto sources=scan_sources(request);
    if(!sources) return sources.error();
    take(match_candidates(*sources, request));
    auto plan = detail::finish_plan(std::move(sources->value));
    if (outside_files) {
      *outside_files = 0;
      for (const auto& boundary : sources->boundaries) *outside_files += boundary.outside_files;
    }
    return plan;
  } catch(const Error& e) {
    return e;
  } catch(const std::bad_alloc&) {
    return error("am.import.out_of_memory",{},Errc::resource_exhausted);
  } catch(...) {
    return error("am.import.scan_failed",{},Errc::io_error);
  }
}
}  // namespace am::import
