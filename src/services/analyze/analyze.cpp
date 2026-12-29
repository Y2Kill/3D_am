#include "am/services/analyze/analyze.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <sstream>

#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "am/foundation/version.hpp"
#include "am/services/import/exclusion_rules.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "am/storage/fs/publish.hpp"
#ifdef _WIN32
// clang-format off
#include <windows.h>
#include <psapi.h>
// clang-format on
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace am::analyze {
namespace {
namespace fs = std::filesystem;
using J = Json;
Error error(std::string id, Errc code = Errc::invalid_argument) {
  return Error::make(code, "Analysis operation failed").in("services.analyze").id(std::move(id));
}
template <class T>
T take(Result<T> r) {
  if (!r) {
    throw r.error();
  }
  return std::move(*r);
}
void take(Result<void> r) {
  if (!r) {
    throw r.error();
  }
}
std::string hex(std::span<const std::byte> bytes) {
  constexpr char digits[] = "0123456789abcdef";
  std::string out;
  for (const auto byte : bytes) {
    const auto n = std::to_integer<unsigned>(byte);
    out += digits[n >> 4];
    out += digits[n & 15];
  }
  return out;
}
std::string hash(std::string_view text) {
  auto state = take(asset_zip::Sha256::create());
  take(state.update(std::as_bytes(std::span(text.data(), text.size()))));
  return hex(take(state.finish()));
}
std::string base64_hex(std::string_view text) {
  std::string bytes;
  bytes.reserve(text.size() / 2);
  auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
  for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
    bytes += static_cast<char>((nibble(text[i]) << 4) | nibble(text[i + 1]));
  }
  constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const auto a = static_cast<unsigned char>(bytes[i]);
    const auto b = i + 1 < bytes.size() ? static_cast<unsigned char>(bytes[i + 1]) : 0;
    const auto c = i + 2 < bytes.size() ? static_cast<unsigned char>(bytes[i + 2]) : 0;
    out += alphabet[a >> 2];
    out += alphabet[((a & 3) << 4) | (b >> 4)];
    out += i + 1 < bytes.size() ? alphabet[((b & 15) << 2) | (c >> 6)] : '=';
    out += i + 2 < bytes.size() ? alphabet[c & 63] : '=';
  }
  return out;
}
const char* level(import::ResearchLevel l) {
  return l == import::ResearchLevel::inventory   ? "inventory"
         : l == import::ResearchLevel::structure ? "structure"
                                                 : "deep";
}
unsigned rank(std::string_view l) { return l == "inventory" ? 0 : l == "structure" ? 1 : 2; }
std::string now() {
  const auto time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &time);
#else
  gmtime_r(&time, &tm);
#endif
  std::ostringstream out;
  out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
  return out.str();
}
std::uint64_t memory_peak() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS counters{};
  return K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))
             ? static_cast<std::uint64_t>(counters.PeakWorkingSetSize)
             : 0;
#else
  rusage usage{};
  return getrusage(RUSAGE_SELF, &usage) == 0 ? static_cast<std::uint64_t>(usage.ru_maxrss) * 1024 : 0;
#endif
}
void cancel(const Request& r) {
  if (r.scan.stop.stop_requested() || (r.scan.cancelled && r.scan.cancelled())) {
    throw error("am.analyze.cancelled", Errc::cancelled);
  }
}
std::string_view problem_category(std::string_view reason) {
  if (reason.starts_with("volume_")) {
    return "volumes";
  }
  if (reason == "entry_corrupt" || reason == "archive_invalid" || reason == "archive_corrupt" ||
      reason == "ready_asset_invalid") {
    return "corrupt";
  }
  return "unavailable";
}
std::string read_file(const fs::path& p) {
  std::ifstream in(paths::native(p), std::ios::binary);
  if (!in) {
    throw error("am.analyze.reuse_invalid");
  }
  std::string text{std::istreambuf_iterator<char>(in), {}};
  if (in.bad()) {
    throw error("am.analyze.reuse_invalid");
  }
  return text;
}
std::string key(const J& n) {
  return hash(n.at("path").get<std::string>() + std::string(1, '\0') + n.value("path_raw", std::string{}));
}
std::string file_id(const J& roots, const J& n) {
  const auto& root = roots.at(n.at("root").get<std::size_t>());
  return "f-" + hash(root.at("path").get<std::string>() + std::string(1, '\0') + root.value("path_raw", std::string{}) +
                     std::string(1, '\0') + key(n));
}
std::map<std::string, std::string> versions(const J& list) {
  std::map<std::string, std::string> out;
  for (const auto& h : list) {
    out.emplace(h.at("id").get<std::string>(), h.at("version").get<std::string>());
  }
  return out;
}
struct Cache {
  J report;
  std::string digest;
  std::map<std::string, std::size_t> indices;
  std::map<std::string, std::vector<std::size_t>> children;
  std::set<std::string> accepted;
  std::map<std::string, std::string> current_ids;
  std::vector<std::size_t> subtree(const std::string& id) const {
    std::vector<std::size_t> result, stack{indices.at(id)};
    while (!stack.empty()) {
      const auto at = stack.back();
      stack.pop_back();
      result.push_back(at);
      const auto found = children.find(report["objects"][at]["id"].get<std::string>());
      if (found != children.end()) {
        for (auto it = found->second.rbegin(); it != found->second.rend(); ++it) {
          stack.push_back(*it);
        }
      }
    }
    return result;
  }
};
void cache_groups(Cache& cache, const J& hypotheses, const J& previous) {
  struct Groups {
    std::map<std::string, std::string> fingerprint;
    std::vector<std::set<std::string>> members;
  } old_groups, new_groups;
  auto group = [](const J& list, Groups& groups) {
    for (const auto& g : list) {
      const auto members = g.at("members").get<std::set<std::string>>();
      std::string identity = g.at("scheme");
      for (const auto& id : members) {
        identity += std::string(1, '\0') + id;
      }
      const auto fingerprint = hash(identity);
      for (const auto& id : members) {
        groups.fingerprint[id] = fingerprint;
      }
      groups.members.push_back(members);
    }
  };
  group(hypotheses, new_groups);
  group(previous, old_groups);
  auto accepted = cache.accepted;
  for (const auto& id : accepted) {
    if (old_groups.fingerprint[id] != new_groups.fingerprint[id]) {
      cache.accepted.erase(id);
    }
  }
  for (const auto* groups : {&old_groups, &new_groups}) {
    for (const auto& members : groups->members) {
      if (std::any_of(members.begin(), members.end(), [&](const auto& m) { return !cache.accepted.contains(m); })) {
        for (const auto& m : members) {
          cache.accepted.erase(m);
        }
      }
    }
  }
}
J naming_hypotheses(const import::SourceInventory& facts) {
  J list = J::array();
  std::map<std::string, std::string> ids;
  for (const auto& n : facts.value.at("nodes")) {
    ids[n.at("id").get<std::string>()] = file_id(facts.value.at("roots"), n);
  }
  const auto& source =
      facts.value.contains("_volume_hypotheses") ? facts.value.at("_volume_hypotheses") : facts.value.at("candidates");
  for (const auto& c : source) {
    for (const auto& set : c.at("volume_sets")) {
      J members = J::array();
      for (const auto& id : set.at("members")) {
        members.push_back(ids.at(id.get<std::string>()));
      }
      list.push_back({{"scheme", set.at("scheme")}, {"members", std::move(members)}, {"parts", J::array()}});
    }
  }
  return list;
}
Cache load_cache(const Request& request, const J& current_handlers) {
  Cache cache;
  if (!request.reuse) {
    return cache;
  }
  const auto bytes = read_file(*request.reuse);
  take(validate_report(bytes));
  cache.report = J::parse(bytes);
  cache.digest = hash(bytes);
  if (cache.report.at("redacted") == true ||
      rank(cache.report.at("level").get<std::string>()) > rank(level(request.level))) {
    throw error("am.analyze.reuse_invalid");
  }
  for (std::size_t i = 0; i < cache.report["objects"].size(); ++i) {
    const auto& o = cache.report["objects"][i];
    cache.indices.emplace(o.at("id").get<std::string>(), i);
    if (o.contains("parent")) {
      cache.children[o.at("parent").get<std::string>()].push_back(i);
    }
  }
  if (cache.report.at("profile").at("sha256") != request.scan.profile.sha256 ||
      cache.report.at("level") != level(request.level)) {
    return cache;
  }
  auto metadata = request.scan;
  metadata.hash_inputs = false;
  metadata.research = std::make_shared<import::ResearchScan>();
  metadata.research->level = import::ResearchLevel::inventory;
  const auto facts = take(import::scan_sources(metadata));
  const auto before = versions(cache.report.at("handlers")), after = versions(current_handlers);
  for (const auto& n : facts.value.at("nodes")) {
    if (n.at("kind") != "file") {
      continue;
    }
    const auto id = file_id(facts.value.at("roots"), n);
    const auto at = cache.indices.find(id);
    if (at == cache.indices.end()) {
      continue;
    }
    cache.current_ids[std::to_string(n.at("root").get<std::size_t>()) + ":" + key(n)] = id;
    const auto& old = cache.report["objects"][at->second];
    if (old.value("size", J()) != n.value("size", J()) || old.value("mtime_ns", J()) != n.value("mtime_ns", J())) {
      continue;
    }
    bool valid = true;
    for (const auto i : cache.subtree(id)) {
      for (const auto& dep : cache.report["objects"][i].at("dependencies")) {
        const auto name = dep.get<std::string>();
        const auto a = before.find(name), b = after.find(name);
        if (a == before.end() || b == after.end() || a->second != b->second) {
          valid = false;
        }
      }
    }
    if (valid) {
      cache.accepted.insert(id);
    }
  }
  cache_groups(cache, naming_hypotheses(facts), cache.report.at("volume_hypotheses"));
  return cache;
}
void replace(std::string& text, std::string_view needle, std::string_view replacement) {
  if (needle.empty()) {
    return;
  }
  auto folded = unicode::simple_casefold(text);
  auto match = unicode::simple_casefold(needle);
  if (!folded || !match) {
    return;
  }
  // Environment names and paths are normally ASCII. Non-ASCII replacements use exact bytes.
  if (folded->size() != text.size() || match->size() != needle.size()) {
    for (std::size_t p = 0; (p = text.find(needle, p)) != std::string::npos; p += replacement.size()) {
      text.replace(p, needle.size(), replacement);
    }
    return;
  }
  for (std::size_t p = 0; (p = folded->find(*match, p)) != std::string::npos; p += replacement.size()) {
    text.replace(p, needle.size(), replacement);
    folded->replace(p, needle.size(), replacement);
  }
}
std::string environment(const char* name) {
#ifdef _WIN32
  std::wstring wide;
  for (const auto* p = name; *p; ++p) {
    wide += static_cast<wchar_t>(*p);
  }
  const auto count = GetEnvironmentVariableW(wide.c_str(), nullptr, 0);
  if (!count) {
    return {};
  }
  std::wstring value(count, L'\0');
  const auto size = GetEnvironmentVariableW(wide.c_str(), value.data(), count);
  if (!size || size >= count) {
    return {};
  }
  value.resize(size);
  const auto utf = fs::path(value).u8string();
  return {utf.begin(), utf.end()};
#else
  const auto* value = std::getenv(name);
  return value ? value : "";
#endif
}
void redact(J& value) {
  if (value.is_string()) {
    auto text = value.get<std::string>();
    static const std::regex url(R"([a-z][a-z0-9+.-]{0,30}://[^\s<>"']+)", std::regex::icase);
    text = std::regex_replace(text, url, "[url]");
    for (const auto* name : {"HOME", "USERPROFILE", "USERNAME", "USER", "COMPUTERNAME", "HOSTNAME"}) {
      if (const auto secret = environment(name); !secret.empty()) {
        replace(text, secret, "[redacted]");
      }
    }
    value = std::move(text);
  } else if (value.is_array()) {
    for (auto& item : value) {
      if (!item.is_string()) {
        redact(item);
      }
    }
  } else if (value.is_object()) {
    value.erase("name_raw_b64");  // The original bytes would restore what is removed below.
    for (auto& [name, item] : value.items()) {
      // Generated IDs, enums, versions and digests are protocol values, not user text.
      if (name == "profile" && item.is_object() && item.contains("id")) {
        redact(item["id"]);
      } else if (name == "path" || name == "name" || name == "entry_path" || name == "base_path" || name == "base") {
        redact(item);
      } else if (item.is_object() || item.is_array()) {
        redact(item);
      }
    }
  }
}
std::string markdown(std::string s) {
  for (char& c : s) {
    if (c == '\n' || c == '\r' || c == '|' || c == '`') {
      c = ' ';
    }
  }
  return s;
}
struct Publication {
  fs::path out, temporary, json_tmp, md_tmp;
  bool json_published = false, md_published = false, done = false;
  std::vector<std::string> not_durable;  // published reports with an unconfirmed directory flush (T-054)
#ifdef _WIN32
  HANDLE lock = INVALID_HANDLE_VALUE;
#else
  int lock = -1;
#endif
  bool locked = false;
  void acquire() {
    const auto path = paths::native(out / ".am-analyze-lock");
#ifdef _WIN32
    lock =
        CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
    BY_HANDLE_FILE_INFORMATION info{};
    OVERLAPPED overlap{};
    if (!GetFileInformationByHandle(lock, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        info.nFileSizeHigh != 0 || info.nFileSizeLow != 0 ||
        !LockFileEx(lock, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlap)) {
      throw error("am.analyze.out_not_empty");
    }
#else
    lock = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (lock < 0) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
    struct stat info{};
    if (::fstat(lock, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size != 0 ||
        ::flock(lock, LOCK_EX | LOCK_NB) != 0) {
      throw error("am.analyze.out_not_empty");
    }
#endif
    locked = true;
  }
  ~Publication() {
    std::error_code ignored;
    if (!temporary.empty() && !out.empty() && temporary.parent_path().filename() == ".am-analyze-tmp" &&
        temporary.parent_path().parent_path() == out) {
      fs::remove_all(paths::native(temporary), ignored);
      fs::remove(paths::native(out / ".am-analyze-tmp"), ignored);
    }
    if (!done) {
      if (!json_tmp.empty()) {
        fs::remove(paths::native(json_tmp), ignored);
      }
      if (!md_tmp.empty()) {
        fs::remove(paths::native(md_tmp), ignored);
      }
      if (json_published) {
        fs::remove(paths::native(out / "report.json"), ignored);
      }
      if (md_published) {
        fs::remove(paths::native(out / "report.md"), ignored);
      }
    }
    if (locked) {
      fs::remove(paths::native(out / ".am-analyze-lock"), ignored);
    }
#ifdef _WIN32
    if (lock != INVALID_HANDLE_VALUE) {
      CloseHandle(lock);
    }
#else
    if (lock >= 0) {
      ::close(lock);
    }
#endif
  }
};
void preflight(const Request& request, Publication& publication) {
  if (request.output.empty() || request.scan.roots.empty()) {
    throw error("am.analyze.arguments_invalid");
  }
  auto paths_valid = import::validate_scan_paths(request.scan, request.output);
  if (!paths_valid) {
    if (paths_valid.error().message_id == "am.import.output_inside_source") {
      throw error("am.analyze.out_inside_input");
    }
    throw error("am.analyze.input_unavailable", Errc::io_error);
  }
  publication.out = fs::absolute(request.output).lexically_normal();
  std::error_code ec;
  const auto status = fs::symlink_status(paths::native(publication.out), ec);
  if (!ec && (fs::is_symlink(status) || (fs::exists(status) && !fs::is_directory(status)))) {
    throw error("am.analyze.out_not_empty");
  }
  fs::create_directories(paths::native(publication.out));
  // Refuse foreign output before acquiring a reserved lock or cleaning old temporary data.
  for (const auto& entry : fs::directory_iterator(paths::native(publication.out))) {
    const auto name = entry.path().filename();
    if (name == ".am-analyze-tmp") {
      continue;
    }
    const auto info = entry.symlink_status();
    if (name == ".am-analyze-lock" && fs::is_regular_file(info) && entry.file_size() == 0) {
      continue;
    }
    throw error("am.analyze.out_not_empty");
  }
  publication.acquire();
  // The reserved temporary parent is the sole permitted orphan in an otherwise empty output.
  const auto parent = publication.out / ".am-analyze-tmp";
  if (fs::exists(paths::native(parent))) {
    if (fs::is_symlink(fs::symlink_status(paths::native(parent)))) {
      throw error("am.analyze.out_not_empty");
    }
    fs::remove_all(paths::native(parent));
  }
  for (const auto& entry : fs::directory_iterator(paths::native(publication.out))) {
    if (entry.path().filename() != ".am-analyze-lock") {
      throw error("am.analyze.out_not_empty");
    }
  }
  publication.temporary = parent / Uuid::v4().to_string();
  fs::create_directories(paths::native(publication.temporary));
  publication.json_tmp = publication.temporary / "report.json.tmp";
  publication.md_tmp = publication.temporary / "report.md.tmp";
}
// Shared publication without replacement (T-054); the message id is unchanged.
void publish(const fs::path& from, const fs::path& to, std::vector<std::string>& not_durable) {
  const auto published = storage::fs::publish_no_replace(from, to);
  if (!published) throw error("am.analyze.output_unavailable", Errc::io_error).caused_by(published.error());
  if (!published->durable) not_durable.push_back(to.filename().string());
}
struct Report {
  const Request& request;
  const import::SourceInventory& facts;
  Cache& cache;
  J header, summary;
  std::ofstream output;
  std::map<std::string, std::string> node_ids, ids, parents, root_ids, handler_versions;
  std::map<std::string, const J*> archives, decisions;
  std::map<std::string, std::string> object_volume;
  std::map<std::string, std::size_t> owners;
  std::map<std::string, J> problem_ids;
  std::map<std::string, std::vector<std::pair<std::string, std::string>>> examples;
  std::set<std::string> limits;
  std::uint64_t reused = 0, reanalyzed = 0, fs_bytes = 0, archive_bytes = 0;
  bool first = true, complete = true;
  Report(const Request& r, const import::SourceInventory& f, Cache& c, J handlers, const fs::path& path)
      : request(r), facts(f), cache(c), output(paths::native(path), std::ios::binary) {
    if (!output) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
    handler_versions = versions(handlers);
    header = {{"format", "am-analysis"},
              {"version", 1},
              {"level", level(r.level)},
              {"profile",
               {{"id", r.scan.profile.settings.at("id")},
                {"version", r.scan.profile.settings.at("version")},
                {"sha256", r.scan.profile.sha256}}},
              {"app_version", kAppVersion},
              {"handlers", std::move(handlers)},
              {"redacted", r.redact},
              {"roots", J::array()},
              {"volume_sets", J::array()},
              {"volume_hypotheses", naming_hypotheses(f)},
              {"candidates", J::array()}};
    summary = {{"objects", 0},           {"by_kind", J::object()},      {"by_status", J::object()},
               {"by_type", J::object()}, {"by_container", J::object()}, {"by_basis", J::object()}};
    for (std::size_t i = 0; i < f.value.at("roots").size(); ++i) {
      const auto id = "root-" + std::to_string(i + 1);
      root_ids[std::to_string(i)] = id;
      J root{{"id", id}};
      if (!r.redact) {
        root["path"] = f.value["roots"][i]["path"];
      }
      header["roots"].push_back(std::move(root));
    }
    for (const auto& n : f.value.at("nodes")) {
      const auto id = file_id(f.value.at("roots"), n);
      node_ids[n.at("id").get<std::string>()] = id;
      parents[std::to_string(n.at("root").get<std::size_t>()) + ":" + n.at("path").get<std::string>()] = id;
    }
    ids = node_ids;
    for (const auto& cnd : f.value.at("candidates")) {
      const auto index = header["candidates"].size();
      header["candidates"].push_back({{"id", "candidate-" + std::to_string(index + 1)},
                                      {"root", root_ids.at(std::to_string(cnd.at("root").get<std::size_t>()))},
                                      {"base_path", cnd.at("base_path")},
                                      {"objects", 0},
                                      {"bytes", "0"},
                                      {"reasons", cnd.at("reasons")},
                                      {"proposal", true}});
      for (const auto& d : cnd.at("directories")) {
        owners[node_ids.at(d.get<std::string>())] = index;
      }
      for (const auto& d : cnd.at("entries")) {
        const auto ref =
            d.contains("node") ? d.at("node").get<std::string>() : d.at("archive_entry").get<std::string>();
        decisions[ref] = &d;
        if (d.contains("node")) {
          owners[node_ids.at(ref)] = index;
        }
      }
      for (const auto& set : cnd.at("volume_sets")) {
        J value = set;
        value["members"] = J::array();
        std::string identity = set.at("scheme");
        for (const auto& m : set.at("members")) {
          const auto id = node_ids.at(m.get<std::string>());
          value["members"].push_back(id);
          identity += id;
        }
        const auto id = "v-" + hash(identity);
        value["id"] = id;
        ids[set.at("id").get<std::string>()] = value["members"][0];
        for (const auto& m : value["members"]) {
          object_volume[m.get<std::string>()] = id;
        }
        // Reused groups retain their confirmed partition, assembled below from the old report.
        bool cached = !value["members"].empty();
        for (const auto& m : value["members"]) {
          cached = cached && cache.accepted.contains(m.get<std::string>());
        }
        if (!cached) {
          header["volume_sets"].push_back(std::move(value));
        }
      }
    }
    if (!cache.report.is_null()) {
      for (const auto& set : cache.report.at("volume_sets")) {
        bool accepted = true;
        for (const auto& id : set.at("members")) {
          accepted = accepted && cache.accepted.contains(id.get<std::string>());
        }
        if (accepted) {
          header["volume_sets"].push_back(set);
          for (const auto& id : set.at("members")) {
            object_volume[id.get<std::string>()] = set.at("id");
          }
        }
      }
    }
    for (auto& hypothesis : header["volume_hypotheses"]) {
      std::set<std::string> grouped;
      for (const auto& set : header["volume_sets"]) {
        if (std::find(hypothesis["members"].begin(), hypothesis["members"].end(), set["members"][0]) !=
            hypothesis["members"].end()) {
          hypothesis["parts"].push_back(
              {{"members", set["members"]}, {"confirmed", set["confirmed"]}, {"volume_set", set["id"]}});
          for (const auto& m : set["members"]) {
            grouped.insert(m.get<std::string>());
          }
        }
      }
      for (const auto& m : hypothesis["members"]) {
        if (!grouped.contains(m.get<std::string>())) {
          hypothesis["parts"].push_back({{"members", J::array({m})}, {"confirmed", false}});
        }
      }
    }
    if (r.level == import::ResearchLevel::inventory) {
      header["candidates"] = J::array();
    }
    for (const auto& a : f.value.at("archives")) {
      archives[a.contains("node")         ? a.at("node").get<std::string>()
               : a.contains("volume_set") ? a.at("volume_set").get<std::string>()
                                          : a.at("entry").get<std::string>()] = &a;
    }
    for (const auto& l : f.value.at("scan").at("limits_hit")) {
      limits.insert(l.get<std::string>());
    }
    if (f.value.at("scan").at("completeness") != "complete") {
      complete = false;
    }
    output << "{\"objects\":[";
  }
  void status(J& o, std::string_view value, std::string_view reason = {}) {
    o["status"] = value;
    o.erase("level");
    o.erase("reason");
    o.erase("limit");
    if (value == "analyzed") {
      o["level"] = level(request.level);
    } else if (value == "incomplete") {
      o["limit"] = reason;
    } else {
      o["reason"] = reason;
    }
  }
  void problem(J& o, std::string category) {
    if (std::find(o["problems"].begin(), o["problems"].end(), J(category)) == o["problems"].end()) {
      o["problems"].push_back(std::move(category));
    }
  }
  void emit(J o) {
    cancel(request);
    const auto id = o.at("id").get<std::string>();
    if (o.contains("parent") && owners.contains(o.at("parent").get<std::string>())) {
      owners[id] = owners.at(o.at("parent").get<std::string>());
    }
    if (owners.contains(id) && request.level != import::ResearchLevel::inventory) {
      auto& candidate = header["candidates"][owners.at(id)];
      candidate["objects"] = candidate["objects"].get<std::uint64_t>() + 1;
      candidate["bytes"] = std::to_string(std::stoull(candidate["bytes"].get<std::string>()) +
                                          std::stoull(o.value("size", std::string("0"))));
    }
    const auto state = o.at("status").get<std::string>();
    if (state == "incomplete") {
      limits.insert(o.at("limit").get<std::string>());
      problem(o, "limits");
    }
    if (o.value("reason", std::string{}) == "budget_exhausted") {
      limits.insert("max_unpacked_bytes");
      problem(o, "limits");
    }
    if (state == "partial" || state == "unsupported" || state == "unavailable" || state == "incomplete" ||
        o.value("reason", std::string{}) == "budget_exhausted") {
      complete = false;
    }
    if (o.at("path").get_ref<const std::string&>().size() > paths::ZipPathMapper::kMaxZipPathBytes) {
      problem(o, "long_paths");
    }
    if (o.value("encoding_exact", true) == false) {
      problem(o, "encoding");
    }
    if (o.value("detected", std::string{}) == "os.apple_double") {
      problem(o, "appledouble");
    }
    for (const auto& category : o.at("problems")) {
      auto& list = problem_ids[category.get<std::string>()];
      if (list.is_null()) {
        list = J::array();
      }
      list.push_back(id);
      auto& sample = examples[category.get<std::string>()];
      if (sample.size() < 20) {
        sample.emplace_back(id, o.at("path").get<std::string>());
      }
    }
    summary["objects"] = summary["objects"].get<std::uint64_t>() + 1;
    for (const auto& [field, counter] :
         {std::pair{"kind", "by_kind"}, std::pair{"status", "by_status"}, std::pair{"detected", "by_type"},
          std::pair{"container", "by_container"}, std::pair{"basis", "by_basis"}}) {
      const auto item = o.value(field, std::string("unknown"));
      summary[counter][item] = summary[counter].value(item, std::uint64_t{}) + 1;
    }
    const auto bytes = std::stoull(o.value("size", std::string("0")));
    if (o.at("source") == "filesystem") {
      fs_bytes += bytes;
    } else {
      archive_bytes += bytes;
    }
    if (o.at("reused") == true) {
      ++reused;
    } else {
      ++reanalyzed;
    }
    if (request.redact) {
      redact(o);
    }
    if (!first) {
      output << ',';
    }
    first = false;
    output << o.dump();
    if (!output) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
  }
  void recognize(J& o, std::string handler) {
    o["handler"] = handler;
    o["handler_version"] = handler_versions.at(handler);
    o["dependencies"] = J::array({"filesystem", "exclusions"});
    if (handler != "filesystem") {
      o["dependencies"].push_back(handler);
    }
    if (handler == "zip" || handler == "archive_host" || handler == "3mf" || handler == "ready_asset") {
      for (const auto* h : {"volumes", "3mf", "ready_asset"}) {
        if (std::find(o["dependencies"].begin(), o["dependencies"].end(), J(h)) == o["dependencies"].end()) {
          o["dependencies"].push_back(h);
        }
      }
      if (handler == "3mf" || handler == "ready_asset") {
        o["dependencies"].push_back("zip");
      }
    }
  }
  void archive_status(J& o, const J& a) {
    o["container"] = a.at("container");
    if (a.at("status") == "limit_exceeded") {
      status(o, "incomplete", a.at("problem").value("limit", std::string("unknown")));
    } else if (a.at("status") == "unreadable") {
      const auto reason = a.at("problem").value("code", std::string("archive_unreadable"));
      status(o, "unavailable", reason);
      problem(o, std::string(problem_category(reason)));
    } else if (a.value("_partial", false)) {
      const auto reason = a.value("_partial_reason", std::string("entry_corrupt"));
      status(o, "partial", reason);
      problem(o, std::string(problem_category(reason)));
    }
  }
  void write_objects() {
    for (const auto& n : facts.value.at("nodes")) {
      const auto node = n.at("id").get<std::string>(), id = node_ids.at(node),
                 root = root_ids.at(std::to_string(n.at("root").get<std::size_t>()));
      if (n.value("_cached", false) && cache.accepted.contains(id)) {
        for (const auto i : cache.subtree(id)) {
          auto o = cache.report["objects"][i];
          o["root"] = root;
          o["reused"] = true;
          if (o.contains("sha256")) {
            o["sha256_source"] = "reused_stat";
          }
          emit(std::move(o));
        }
        continue;
      }
      J o{{"id", id},
          {"root", root},
          {"path", n.at("path")},
          {"name", n.at("name")},
          {"source_key", key(n)},
          {"source", "filesystem"},
          {"kind", n.at("kind")},
          {"depth", 0},
          {"status", "analyzed"},
          {"level", level(request.level)},
          {"problems", J::array()},
          {"reused", false},
          {"basis", "name"}};
      const auto path = n.at("path").get<std::string>();
      if (!path.empty()) {
        const auto slash = path.rfind('/');
        const auto parent = slash == path.npos ? std::string{} : path.substr(0, slash);
        const auto at = parents.find(std::to_string(n.at("root").get<std::size_t>()) + ":" + parent);
        if (at != parents.end() && at->second != id) {
          o["parent"] = at->second;
        }
      }
      for (const auto* field : {"size", "mtime_ns", "sha256"}) {
        if (n.contains(field)) {
          o[field] = n.at(field);
        }
      }
      if (o.contains("sha256")) {
        o["sha256_source"] = "computed";
      }
      if (n.contains("name_raw")) {
        o["name_raw_b64"] = base64_hex(n.at("name_raw").get<std::string>());
        o["name_encoding"] = n.at("raw_encoding");
        o["encoding_exact"] = false;
      }
      auto handler = std::string("filesystem");
      const auto detected = n.value("detected", std::string{});
      if (request.level != import::ResearchLevel::inventory && !detected.empty()) {
        o["detected"] = detected;
        o["basis"] = detected == "unknown" ? "extension" : "signature";
        if (detected == "archive.zip") {
          handler = "zip";
        } else if (detected == "archive.rar4" || detected == "archive.rar5" || detected == "archive.7z") {
          handler = "archive_host";
        } else if (detected.starts_with("archive.")) {
          status(o, "unsupported", "no_handler");
        } else if (detected == "project.3mf") {
          handler = "3mf";
        }
        if (n.value("_ready", false)) {
          handler = "ready_asset";
          o["basis"] = "manifest";
          if (!n.at("_asset").value("valid", false)) {
            status(o, "partial", "ready_asset_invalid");
            problem(o, "corrupt");
          }
        }
      }
      recognize(o, handler);
      if (n.contains("_exclusion")) {
        auto ex = n.at("_exclusion");
        ex["confirmed"] = request.level != import::ResearchLevel::inventory && ex.at("confidence") == "certain";
        o["exclusion"] = ex;
        if (ex.at("confirmed") == true) {
          status(o, "skipped", "excluded_by_rule");
        }
      }
      if (request.level == import::ResearchLevel::deep && n.at("kind") == "file" && handler == "filesystem" &&
          o.at("status") == "analyzed") {
        status(o, "unsupported", "no_handler");
      }
      if (n.at("kind") == "symlink") {
        status(o, "skipped", "link_not_followed");
      }
      if (n.at("status") == "unavailable") {
        const auto reason = n.at("problem").value("code", std::string("read_failed"));
        status(o, reason == "cloud_placeholder" ? "skipped" : "unavailable", reason);
      }
      if (n.value("_budget_exhausted", false)) {
        status(o, "skipped", "budget_exhausted");
      }
      if (n.contains("_limit")) {
        status(o, "incomplete", n.at("_limit").get<std::string>());
      }
      if (path.empty() && limits.contains("max_entries")) {
        status(o, "incomplete", "max_entries");
      }
      if (const auto at = archives.find(node); at != archives.end()) {
        archive_status(o, *at->second);
      }
      if (object_volume.contains(id)) {
        o["volume_set"] = object_volume.at(id);
        if (std::find(o["dependencies"].begin(), o["dependencies"].end(), J("volumes")) == o["dependencies"].end()) {
          o["dependencies"].push_back("volumes");
        }
        problem(o, "volumes");
        for (const auto& v : header.at("volume_sets")) {
          if (v.at("id") == o.at("volume_set")) {
            if (v.at("members")[0] == id) {
              for (const auto& [ref, a] : archives) {
                if (a->value("volume_set", std::string{}) != "" && ids.at(ref) == id) {
                  archive_status(o, *a);
                }
              }
            }
            if (request.level != import::ResearchLevel::inventory && v.at("confirmed") == false &&
                o.at("status") == "analyzed") {
              status(o, "partial", "volume_set_unconfirmed");
            } else if (v.at("confirmed") == true && request.level == import::ResearchLevel::deep &&
                       o.at("status") == "unsupported") {
              status(o, "analyzed");
            }
          }
        }
      }
      if (owners.contains(id)) {
        const auto& c = facts.value.at("candidates")[owners.at(id)];
        if (std::find(c.at("warnings").begin(), c.at("warnings").end(), J("case_collision")) !=
            c.at("warnings").end()) {
          problem(o, "conflicting_names");
        }
      }
      if (n.value("_volume_hint_rejected", false)) {
        problem(o, "volume_hint_rejected");
      }
      if (n.value("_volume_copy_unmerged", false)) {
        problem(o, "volume_copy_unmerged");
        if (std::find(o["dependencies"].begin(), o["dependencies"].end(), J("volumes")) == o["dependencies"].end()) {
          o["dependencies"].push_back("volumes");
        }
      }
      emit(std::move(o));
    }
    std::map<std::string, std::string> entry_paths, entry_roots;
    for (const auto& n : facts.value.at("nodes")) {
      entry_paths[n.at("id").get<std::string>()] = n.at("path");
      entry_roots[n.at("id").get<std::string>()] = root_ids.at(std::to_string(n.at("root").get<std::size_t>()));
    }
    for (const auto& c : facts.value.at("candidates")) {
      for (const auto& s : c.at("volume_sets")) {
        const auto member = s.at("members")[0].get<std::string>(), set = s.at("id").get<std::string>();
        entry_paths[set] = entry_paths.at(member);
        entry_roots[set] = entry_roots.at(member);
      }
    }
    for (const auto& e : facts.value.at("archive_entries")) {
      const auto reference = e.at("id").get<std::string>(), archive = e.at("archive").get<std::string>();
      const auto parent = ids.at(archive),
                 id = "e-" + hash(parent + ":" + std::to_string(e.at("index").get<std::uint64_t>()));
      ids[reference] = id;
      const auto path = entry_paths.at(archive) + "!/" + e.at("path").get<std::string>();
      entry_paths[reference] = path;
      entry_roots[reference] = entry_roots.at(archive);
      const auto* a = archives.at(archive);
      J o{{"id", id},
          {"parent", parent},
          {"root", entry_roots.at(archive)},
          {"path", path},
          {"entry_path", e.at("path")},
          {"entry_index", e.at("index")},
          {"source_key", hash(path)},
          {"source", "archive"},
          {"kind", e.at("kind")},
          {"depth", a->at("depth")},
          {"status", "analyzed"},
          {"level", level(request.level)},
          {"problems", J::array()},
          {"reused", false},
          {"basis", "name"}};
      recognize(o, a->at("container") == "zip" ? "zip" : "archive_host");
      for (const auto* field : {"size", "sha256", "crc32", "name_encoding", "encoding_exact", "detected"}) {
        if (e.contains(field)) {
          o[field] = e.at(field);
        }
      }
      if (o.contains("sha256")) {
        o["sha256_source"] = "computed";
      }
      if (o.contains("detected")) {
        o["basis"] = o.at("detected") == "unknown" ? "extension" : "signature";
      }
      if (e.contains("path_raw")) {
        o["name_raw_b64"] = base64_hex(e.at("path_raw").get<std::string>());
      }
      if (request.level == import::ResearchLevel::deep && e.at("kind") == "file") {
        status(o, "unsupported", "no_handler");
      }
      const auto detected = o.value("detected", std::string{});
      if (detected.starts_with("archive.") && detected != "archive.zip" && detected != "archive.rar4" &&
          detected != "archive.rar5" && detected != "archive.7z") {
        status(o, "unsupported", "no_handler");
      }
      if (e.at("status") == "unavailable") {
        const auto reason = e.at("problem").value("code", std::string("read_failed"));
        status(o, "unavailable", reason);
        problem(o, std::string(problem_category(reason)));
      }
      if (const auto d = decisions.find(reference); d != decisions.end()) {
        if (d->second->contains("rule_id")) {
          o["exclusion"] = {{"rule", d->second->at("rule_id")},
                            {"confidence", d->second->at("confidence")},
                            {"basis", d->second->value("_rule_basis", std::string("name"))},
                            {"confirmed", d->second->at("decision") == "exclude"}};
        }
        if (d->second->at("decision") == "exclude") {
          status(o, "skipped", "excluded_by_rule");
        }
        const auto reason = d->second->value("explanation_id", std::string{});
        if (reason == "unsafe_entry_path") {
          status(o, "partial", "unsafe_path");
          problem(o, "unsafe_paths");
        }
        if (reason == "case_collision" || reason == "duplicate_entry_name") {
          problem(o, "conflicting_names");
        }
        if (reason == "nested_archive_depth_limit") {
          status(o, "incomplete", "max_depth");
        }
        if (reason == "nested_archive_cycle") {
          status(o, "partial", "nested_archive_cycle");
        }
      }
      if (e.at("kind") == "symlink") {
        status(o, "skipped", "link_not_followed");
      } else if (e.at("kind") == "other") {
        status(o, "skipped", "special_not_materialized");
      }
      if (const auto nested = archives.find(reference); nested != archives.end()) {
        const auto parent_handler = o.at("handler");
        recognize(o, o.value("detected", std::string{}) == "project.3mf" ? "3mf"
                     : nested->second->at("container") == "zip"          ? "zip"
                                                                         : "archive_host");
        if (std::find(o["dependencies"].begin(), o["dependencies"].end(), parent_handler) == o["dependencies"].end()) {
          o["dependencies"].push_back(parent_handler);
        }
        status(o, "analyzed");
        archive_status(o, *nested->second);
        problem(o, "nested");
      }
      if (a->at("status") == "limit_exceeded" && !o.contains("sha256") && o.at("status") != "skipped") {
        status(o, "incomplete", a->at("problem").value("limit", std::string("unknown")));
      }
      emit(std::move(o));
    }
  }
  void finish(const fs::path& md, const std::string& started, std::chrono::steady_clock::time_point start,
              std::uint64_t peak_temp) {
    header["started_at"] = started;
    header["finished_at"] = now();
    header["completeness"] = complete && limits.empty() ? "complete" : "incomplete";
    header["limits_hit"] = limits;
    summary["filesystem_bytes"] = std::to_string(fs_bytes);
    summary["archive_bytes"] = std::to_string(archive_bytes);
    header["summary"] = summary;
    header["measurements"] = {
        {"elapsed_ms",
         std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()},
        {"peak_memory_bytes", memory_peak()},
        {"peak_temp_bytes", peak_temp}};
    header["problems"] = J::array();
    for (const auto& [category, list] : problem_ids) {
      header["problems"].push_back({{"category", category}, {"objects", list}, {"needs_decision", false}});
    }
    if (request.reuse) {
      header["reuse"] = {{"source_sha256", cache.digest}, {"reused", reused}, {"reanalyzed", reanalyzed}};
    }
    if (request.redact) {
      redact(header);
    }
    const auto tail = header.dump();
    output << "]," << tail.substr(1);
    output.flush();
    if (!output) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
    output.close();
    std::ofstream out(paths::native(md), std::ios::binary);
    if (!out) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
    out << "# Resource analysis\n\n## Conditions\n\nLevel: " << level(request.level)
        << ". Profile: " << markdown(header["profile"]["id"].get<std::string>()) << ".\n\n";
    out << "## Completeness and limits\n\n"
        << header["completeness"].get<std::string>() << "\n\nLimits: " << header["limits_hit"].dump()
        << "\n\n## Summary\n\nStatus | Objects\n--- | ---:\n";
    for (const auto& [state, count] : summary["by_status"].items()) {
      out << state << " | " << count << '\n';
    }
    out << "\nFilesystem bytes: " << fs_bytes << ". Archive entry bytes: " << archive_bytes << ".\n\n## Volumes\n\n"
        << header["volume_sets"].size() << " sets. Naming hypotheses: " << header["volume_hypotheses"].size()
        << ".\n\n";
    for (const auto& set : header["volume_sets"]) {
      out << "- " << set["id"].get<std::string>() << ": " << set["scheme"].get<std::string>() << ", "
          << set["members"].size() << " members, confirmed=" << set["confirmed"] << ".\n";
    }
    out << "\n## Candidate proposals\n\nBase path | Objects | Bytes\n--- | ---: | ---:\n";
    for (const auto& c : header["candidates"]) {
      out << markdown(c["base_path"].get<std::string>()) << " | " << c["objects"] << " | "
          << c["bytes"].get<std::string>() << '\n';
    }
    out << "\n## Problems\n\nExamples are limited to 20 per category. Full references are in report.json.\n";
    for (const auto& [category, list] : examples) {
      out << "\n### " << category << "\n\n";
      for (const auto& [id, path] : list) {
        J text = path;
        if (request.redact) {
          redact(text);
        }
        out << "- " << id << ": " << markdown(text.get<std::string>()) << '\n';
      }
    }
    out << "\n## Limitations\n\nOnly the requested level was examined. Structure listings do not verify complete "
           "extraction. Deep hashes and CRC/size checks do not analyze geometry, images or documents; these have "
           "no_handler. Excluded objects, links and cloud placeholders are not opened for content analysis. No network "
           "requests are made.\n\nReused SHA-256 values are marked reused_stat and do not establish content identity "
           "in this run. Candidate boundaries are proposals. Volume hints are informational.\n\n";
    out << "## Measurements\n\n"
        << header["measurements"].dump()
        << "\n\nProcess peak resident memory and temporary bytes are observations, not limits.\n";
    out.flush();
    if (!out) {
      throw error("am.analyze.output_unavailable", Errc::io_error);
    }
  }
};
}  // namespace
Result<Json> run(const Request& request) {
  Publication publication;
  try {
    cancel(request);
    take(import::validate_profile(request.scan.profile));
    preflight(request, publication);
    const auto start = std::chrono::steady_clock::now();
    const auto started = now();
    const auto registry = handlers(request);
    cancel(request);
    auto cache = load_cache(request, registry);
    auto scan = request.scan;
    scan.hash_inputs = request.level == import::ResearchLevel::deep;
    scan.library.reset();
    scan.skip_identical = false;
    scan.research = std::make_shared<import::ResearchScan>();
    scan.research->level = request.level;
    scan.research->temporary = publication.temporary / "archives";
    scan.research->free_space = request.free_space;
    // The stat metadata passed to this callback has just been refreshed by the common walker.
    scan.research->reuse_file = [&](const J& n) -> std::optional<J> {
      if (cache.accepted.empty()) {
        return {};
      }
      const auto at = cache.current_ids.find(std::to_string(n.at("root").get<std::size_t>()) + ":" + key(n));
      if (at == cache.current_ids.end()) {
        return {};
      }
      const auto& id = at->second;
      if (!cache.accepted.contains(id)) {
        return {};
      }
      const auto& old = cache.report["objects"][cache.indices.at(id)];
      if (old.value("size", J()) != n.value("size", J()) || old.value("mtime_ns", J()) != n.value("mtime_ns", J())) {
        return {};
      }
      J result{{"_cached", true}};
      const auto reason = old.value("reason", std::string{});
      if (old.at("status") == "unavailable" && (!old.contains("detected") || reason.starts_with("am."))) {
        result["status"] = "unavailable";
        result["problem"] = {{"code", reason}, {"message_id", "am.import.node_unavailable"}};
      }
      for (const auto* field : {"detected", "sha256"}) {
        if (old.contains(field)) {
          result[field] = old.at(field);
        }
      }
      result["_ready"] = old.at("handler") == "ready_asset";
      if (old.at("handler") == "ready_asset") {
        result["_asset"] = {{"valid", old.value("reason", std::string{}) != "ready_asset_invalid"}};
      }
      return std::optional<J>{std::move(result)};
    };
    auto facts = take(import::scan_sources(scan));
    cancel(request);
    Report report(request, facts, cache, registry, publication.json_tmp);
    report.write_objects();
    report.finish(publication.md_tmp, started, start, scan.research->peak_temp_bytes);
    cancel(request);
    publish(publication.md_tmp, publication.out / "report.md", publication.not_durable);
    publication.md_published = true;
    cancel(request);
    publish(publication.json_tmp, publication.out / "report.json", publication.not_durable);
    publication.json_published = true;
    cancel(request);
    publication.done = true;
    J result{{"level", level(request.level)},        {"completeness", report.header["completeness"]},
             {"objects", report.summary["objects"]}, {"reused", report.reused},
             {"reanalyzed", report.reanalyzed},      {"limits_hit", report.header["limits_hit"]}};
    for (const auto& name : publication.not_durable)
      result["warnings"].push_back({{"message_id", "am.storage.publish_not_durable"}, {"name", name}});
    return result;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error("am.analyze.out_of_memory", Errc::resource_exhausted);
  } catch (...) {
    return error("am.analyze.output_unavailable", Errc::io_error);
  }
}

std::vector<Error> take_warnings(Json& result) {
  std::vector<Error> out;
  if (!result.is_object() || !result.contains("warnings")) return out;
  for (const auto& warning : result["warnings"]) {
    const auto name = warning.value("name", std::string{});
    out.push_back(storage::fs::publish_not_durable_warning(fs::path(std::u8string(name.begin(), name.end()))));
  }
  result.erase("warnings");
  return out;
}
}  // namespace am::analyze
