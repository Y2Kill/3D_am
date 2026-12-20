#include "am/services/match/relations.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <jsoncons/json.hpp>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <limits>
#include <map>
#include <sstream>

#include "am/foundation/json_text.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/storage/db/operation_log.hpp"
#include "match_schema.hpp"
#include "relations_schema.hpp"

namespace am::match {
namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
Error failure(std::string id, Errc code = Errc::invalid_argument) {
  return Error::make(code, "Relation operation failed").id(std::move(id));
}
template <class T, class F>
Result<T> guard(F&& f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return failure("am.db.out_of_memory", Errc::resource_exhausted);
  } catch (...) {
    return failure("am.internal", Errc::internal);
  }
}
const std::set<std::string> supported{"duplicate", "related", "not_duplicate", "deferred"};
const std::string selection =
    "SELECT rel_id,a_asset,a_rev,b_asset,b_rev,kind,note,evidence,created_at,updated_at "
    "FROM relations WHERE a_ref IS NULL AND b_ref IS NULL "
    "AND kind IN ('duplicate','related','not_duplicate','deferred')";
std::string utc() {
  const auto now = std::chrono::system_clock::now();
  const auto time = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &time);
#else
  gmtime_r(&time, &tm);
#endif
  std::ostringstream s;
  s << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S") << '.' << std::setfill('0') << std::setw(3)
    << std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000 << 'Z';
  return s.str();
}
std::array<std::string, 2> canonical(std::array<std::string, 2> p) {
  for (auto& value : p) {
    auto id = Uuid::parse(value);
    if (!id || id->version() != 4 || (id->bytes()[8] & 0xc0) != 0x80) throw failure("am.relations.pair_invalid");
    value = id->to_string();
  }
  if (p[0] == p[1]) throw failure("am.relations.pair_invalid");
  if (p[1] < p[0]) std::swap(p[0], p[1]);
  return p;
}
Json parsed(std::string_view text) {
  if (!json::parse_strict(text)) throw failure("am.relations.file_invalid");
  try {
    return Json::parse(text);
  } catch (const Json::exception&) {
    throw failure("am.relations.file_invalid");
  }
}
Json row(db::Statement& q) {
  Json result{{"rel_id", take(q.text(0))},
              {"a", {{"asset", take(q.text(1))}, {"rev", q.integer(2)}}},
              {"b", {{"asset", take(q.text(3))}, {"rev", q.integer(4)}}},
              {"kind", take(q.text(5))},
              {"note", q.is_null(6) ? Json(nullptr) : Json(take(q.text(6)))},
              {"evidence", q.is_null(7) ? Json(nullptr) : parsed(take(q.text(7)))},
              {"created_at", take(q.text(8))},
              {"updated_at", take(q.text(9))}};
  // Only locally confirmed rows have an envelope. Imported and legacy evidence stays unbound.
  auto& evidence = result["evidence"];
  if (evidence.contains("_binding")) {
    auto envelope = std::move(evidence);
    result["_binding"] = std::move(envelope.at("_binding"));
    evidence = std::move(envelope.at("evidence"));
  }
  return result;
}
struct Snapshot {
  Json revision = nullptr;
  std::string manifest;
};
Snapshot current(db::Connection& index, const std::string& id) {
  auto q =
      take(index.prepare("SELECT revision,manifest_sha256 FROM assets WHERE asset_id=? "
                         "AND in_trash=0 AND health<>'missing'"));
  take(q.bind(1, id));
  if (take(q.step()) != db::Step::row) return {};
  return {q.integer(0), take(q.text(1))};
}
bool stale(const Json& r, const Snapshot& a, const Snapshot& b) {
  if (a.revision != r["a"]["rev"] || b.revision != r["b"]["rev"]) return true;
  if (!r.contains("_binding")) return false;
  const auto& binding = r.at("_binding");
  return binding.at("a_manifest_sha256") != a.manifest || binding.at("b_manifest_sha256") != b.manifest;
}
using TimeKey = std::pair<std::int64_t, std::string>;
std::optional<TimeKey> time_key(const std::string& text) {
  if (text.size() < 20) return {};
  auto number = [&](std::size_t at, std::size_t length) {
    int value = 0;
    const auto r = std::from_chars(text.data() + at, text.data() + at + length, value);
    return r.ec == std::errc{} && r.ptr == text.data() + at + length ? value : -1;
  };
  using namespace std::chrono;
  const year_month_day date{year{number(0, 4)}, month{static_cast<unsigned>(number(5, 2))},
                            day{static_cast<unsigned>(number(8, 2))}};
  const int hour = number(11, 2), minute = number(14, 2), second = number(17, 2);
  if (!date.ok() || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) return {};
  std::size_t at = 19;
  std::string fraction;
  if (text[at] == '.') {
    ++at;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') fraction += text[at++];
    while (!fraction.empty() && fraction.back() == '0') fraction.pop_back();
  }
  int offset = 0;
  if (at + 1 == text.size() && (text[at] == 'Z' || text[at] == 'z')) {
  } else if (at + 6 == text.size() && (text[at] == '+' || text[at] == '-')) {
    const int h = number(at + 1, 2), m = number(at + 4, 2);
    if (h < 0 || h > 23 || m < 0 || m > 59) return {};
    offset = (h * 3600 + m * 60) * (text[at] == '+' ? 1 : -1);
  } else
    return {};
  const auto seconds = duration_cast<std::chrono::seconds>(sys_days(date).time_since_epoch()).count() + hour * 3600 +
                       minute * 60 + second - offset;
  return std::optional<TimeKey>(std::in_place, seconds, fraction);
}
bool newer(const Json& a, const Json& b) {
  const auto left = time_key(a["updated_at"].get<std::string>()), right = time_key(b["updated_at"].get<std::string>());
  if (left.has_value() != right.has_value()) return left.has_value();
  if (left && right) {
    if (*left != *right) return *left > *right;
  } else if (a["updated_at"] != b["updated_at"])
    return a["updated_at"] > b["updated_at"];
  return a["rel_id"] > b["rel_id"];
}
std::optional<Json> latest(db::Connection& db, const std::array<std::string, 2>& p) {
  auto q = take(db.prepare(selection + " AND a_asset=? AND b_asset=?"));
  take(q.bind(1, p[0]));
  take(q.bind(2, p[1]));
  std::optional<Json> best;
  while (take(q.step()) == db::Step::row) {
    auto r = row(q);
    if (!best || newer(r, *best)) best.emplace(std::move(r));
  }
  return best;
}
void erase(db::Connection& db, const std::array<std::string, 2>& p) {
  auto q =
      take(db.prepare("DELETE FROM relations WHERE a_ref IS NULL AND b_ref IS NULL AND a_asset=? AND b_asset=? "
                      "AND kind IN ('duplicate','related','not_duplicate','deferred')"));
  take(q.bind(1, p[0]));
  take(q.bind(2, p[1]));
  take(q.step());
}
void insert(db::Connection& db, const Json& r) {
  auto q = take(
      db.prepare("INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,note,evidence,created_at,updated_at) "
                 "VALUES(?,?,?,?,?,?,?,?,?,?)"));
  take(q.bind(1, Uuid::v7().to_string()));
  take(q.bind(2, r["a"]["asset"].get<std::string>()));
  take(q.bind(3, r["a"]["rev"].get<std::int64_t>()));
  take(q.bind(4, r["b"]["asset"].get<std::string>()));
  take(q.bind(5, r["b"]["rev"].get<std::int64_t>()));
  take(q.bind(6, r["kind"].get<std::string>()));
  if (r.value("note", Json(nullptr)).is_null())
    take(q.bind_null(7));
  else
    take(q.bind(7, r["note"].get<std::string>()));
  if (r.value("evidence", Json(nullptr)).is_null())
    take(q.bind_null(8));
  else
    take(q.bind(8, r["evidence"].dump()));
  take(q.bind(9, r["created_at"].get<std::string>()));
  take(q.bind(10, r["updated_at"].get<std::string>()));
  take(q.step());
}
Json marker(db::Connection& index) {
  Json out{{"index_instance", nullptr}, {"index_generation", nullptr}};
  auto q = take(index.prepare("SELECT key,value FROM meta WHERE key IN ('index_instance','index_generation')"));
  while (take(q.step()) == db::Step::row) {
    const auto key = take(q.text(0)), value = take(q.text(1));
    if (key == "index_generation") {
      std::int64_t generation = 0;
      const auto parsed = std::from_chars(value.data(), value.data() + value.size(), generation);
      if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && generation >= 0)
        out[key] = generation;
    } else
      out[key] = value;
  }
  return out;
}
bool changed(const Json& saved, const Json& now) {
  for (const auto* key : {"index_instance", "index_generation"})
    if (!saved.contains(key) || saved[key].is_null() || saved[key] != now[key]) return true;
  return false;
}
void journal(library::Library& lib, const char* code, std::size_t count, RelationsOutcome& out) {
  db::LogEntry entry;
  entry.level = "info";
  entry.code = code;
  entry.message = code;
  entry.detail_json = Json{{"pairs", count}}.dump();
  db::OperationLog log(lib.database(library::DatabaseKind::state));
  if (!log.append(entry)) out.warnings.push_back(failure("am.relations.log_failed", Errc::io_error));
}
void writable(library::Library& lib) {
  if (lib.mode() != library::Mode::read_write) throw failure("am.library.storage_read_only", Errc::read_only);
}
struct Read {
  db::Connection& db;
  explicit Read(db::Connection& c) : db(c) { take(db.exec("BEGIN")); }
  ~Read() { (void)db.exec("ROLLBACK"); }
};
using Pair = std::array<std::string, 2>;
struct Decision {
  Json evidence = nullptr;
  Snapshot a, b;
};
std::string normalize(const std::string& text);
template <class Schema>
Json validated(const std::string& text, const Schema& schema) {
  const auto normalized = normalize(text);
  try {
    bool valid = true;
    schema.validate(jsoncons::json::parse(normalized), [&](const jsoncons::jsonschema::validation_message&) {
      valid = false;
      return jsoncons::jsonschema::walk_state::abort;
    });
    if (!valid) throw failure("am.relations.file_invalid");
    return Json::parse(normalized);
  } catch (const jsoncons::ser_error&) {
    throw failure("am.relations.file_invalid");
  } catch (const Json::exception&) {
    throw failure("am.relations.file_invalid");
  }
}
void reverse_files(Json& evidence) {
  if (!evidence.is_array()) return;
  for (auto& e : evidence)
    if (e.contains("details") && e["details"].contains("files"))
      for (auto& file : e["details"]["files"]) std::swap(file["a_ref"], file["b_ref"]);
}
std::map<Pair, Decision> decisions(const RelationsOptions& o) {
  std::map<Pair, Decision> out;
  for (const auto& p : o.pairs) out.try_emplace(canonical(p));
  if (!o.source) return out;
  std::map<std::string, std::set<std::string>> filters;
  for (const auto& f : o.filters) {
    const auto equal = f.find('=');
    const auto key = f.substr(0, equal);
    if (equal == std::string::npos || (key != "method" && key != "kind")) throw failure("am.relations.filter_invalid");
    std::istringstream items(f.substr(equal + 1));
    std::string item;
    while (std::getline(items, item, ',')) {
      const auto& values = key == "kind" ? kinds() : std::set<std::string>{"sha256_input",  "sha256_file", "set_equal",
                                                                           "set_overlap",   "name_size",   "crc32_size",
                                                                           "same_asset_id", "image_phash"};
      if (!values.contains(item)) throw failure("am.relations.filter_invalid");
      filters[key].insert(item);
    }
    if (filters[key].empty()) throw failure("am.relations.filter_invalid");
  }
  std::ifstream input(*o.source, std::ios::binary);
  if (!input) throw failure("am.relations.file_invalid");
  std::string line;
  static const auto schema = jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(match_schema));
  while (std::getline(input, line)) {
    auto r = validated(line, schema);
    if (r.value("format", "") != "am-match-result" || r.value("version", 0) != 1)
      throw failure("am.relations.file_invalid");
    if (r.value("type", "") != "pair") continue;
    bool include = true;
    for (const auto& [key, values] : filters) {
      bool found = false;
      for (const auto& e : r.at("evidence")) found = found || values.contains(e.at(key).get<std::string>());
      include = include && found;
    }
    if (!include) continue;
    const Pair original{r.at("a").at("asset"), r.at("b").at("asset")};
    const auto p = canonical(original);
    auto evidence = r.at("evidence");
    if (!evidence.is_array() || evidence.empty()) throw failure("am.relations.file_invalid");
    if (p != original) {
      std::swap(r["a"], r["b"]);
      reverse_files(evidence);
    }
    auto& selected = out[p];
    if (!selected.evidence.is_null() && (selected.a.revision != r["a"]["rev"] || selected.b.revision != r["b"]["rev"]))
      throw failure("am.relations.report_stale");
    selected.a.revision = r["a"]["rev"];
    selected.b.revision = r["b"]["rev"];
    selected.evidence = std::move(evidence);
  }
  if (!input.eof()) throw failure("am.relations.file_invalid");
  return out;
}
std::string exact_integer(std::string_view token, bool revision) {
  const bool negative_token = token.front() == '-';
  if (negative_token) token.remove_prefix(1);
  std::string digits;
  std::size_t at = 0, fraction = 0;
  bool decimal = false;
  for (; at < token.size() && token[at] != 'e' && token[at] != 'E'; ++at) {
    if (token[at] == '.') {
      decimal = true;
      continue;
    }
    digits += token[at];
    if (decimal) ++fraction;
  }
  std::int64_t exponent = 0;
  constexpr std::size_t width = std::numeric_limits<std::uint64_t>::digits10 + 1;
  if (at < token.size()) {
    ++at;
    bool negative = false;
    if (at < token.size() && (token[at] == '+' || token[at] == '-')) negative = token[at++] == '-';
    const auto bound = static_cast<std::int64_t>(token.size() + width);
    for (; at < token.size(); ++at) exponent = std::min(bound, exponent * 10 + token[at] - '0');
    if (negative) exponent = -exponent;
  }
  const auto first = digits.find_first_not_of('0');
  if (first == std::string::npos && !revision) return "0";
  if (first == std::string::npos || negative_token) throw failure("am.relations.file_invalid");
  digits.erase(0, first);
  const auto power = exponent - static_cast<std::int64_t>(fraction);
  if (power >= 0) {
    if (power > static_cast<std::int64_t>(width) || digits.size() > width - static_cast<std::size_t>(power))
      throw failure("am.relations.file_invalid");
    digits.append(static_cast<std::size_t>(power), '0');
  } else {
    const auto remove = static_cast<std::size_t>(-power);
    if (remove >= digits.size()) throw failure("am.relations.file_invalid");
    for (std::size_t i = digits.size() - remove; i < digits.size(); ++i)
      if (digits[i] != '0') throw failure("am.relations.file_invalid");
    digits.resize(digits.size() - remove);
  }
  std::uint64_t value = 0;
  const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size() || (revision && value > INT64_MAX))
    throw failure("am.relations.file_invalid");
  return std::to_string(value);
}
std::string normalize(const std::string& text) {
  static const std::set<std::string> integers{"rev",          "shared_files", "file_pairs", "matched_keys",
                                              "intersection", "union",        "distance"};
  const auto tree = json::parse_strict(text);
  if (!tree) throw failure("am.relations.file_invalid");
  std::string normalized;
  std::size_t start = 0;
  for (const auto& node : tree->nodes) {
    if (node.kind != json::Kind::number || !integers.contains(node.edge)) continue;
    normalized.append(text, start, node.begin - start);
    normalized += exact_integer(std::string_view(text).substr(node.begin, node.end - node.begin), node.edge == "rev");
    start = node.end;
  }
  normalized.append(text, start, text.size() - start);
  return normalized;
}
Json import_document(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw failure("am.relations.file_invalid");
  const std::string text((std::istreambuf_iterator<char>(input)), {});
  static const auto schema = jsoncons::jsonschema::make_json_schema(
      jsoncons::json::parse(relations_schema),
      jsoncons::jsonschema::evaluation_options{}.require_format_validation(true));
  auto document = validated(text, schema);
  std::set<Pair> pairs;
  for (auto& r : document["relations"]) {
    Pair original{r["a"]["asset"], r["b"]["asset"]};
    Pair p;
    try {
      p = canonical(original);
    } catch (const Error&) {
      throw failure("am.relations.file_invalid");
    }
    if (!pairs.insert(p).second) throw failure("am.relations.file_invalid");
    if (p != original) {
      std::swap(r["a"], r["b"]);
      if (r.contains("evidence")) reverse_files(r["evidence"]);
    }
    r["note"] = r.value("note", Json(nullptr));
    r["evidence"] = r.value("evidence", Json(nullptr));
  }
  return document;
}
}  // namespace

namespace {
Json parameters(const Options& o) {
  return {{"min_jaccard", o.min_jaccard},
          {"near_jaccard", o.near_jaccard},
          {"max_file_fanout", o.max_file_fanout},
          {"include_weak", o.include_weak},
          {"group_by", o.group_by},
          {"hide_decided", o.hide_decided},
          {"mode", o.deep ? "deep" : "fast"},
          {"image", {{"identical_max", o.identical_max}, {"similar_max", o.similar_max}}}};
}
Result<Options> matching_options(const Json& j) {
  return guard<Options>([&] {
    Options o;
    const auto mode = j.value("mode", std::string("fast"));
    if (mode != "fast" && mode != "deep") throw failure("am.match.options_invalid");
    o.deep = mode == "deep";
    if (j.contains("image")) {
      o.identical_max = j["image"].value("identical_max", 6);
      o.similar_max = j["image"].value("similar_max", 14);
    }
    o.min_jaccard = j.at("min_jaccard");
    o.near_jaccard = j.at("near_jaccard");
    o.max_file_fanout = j.at("max_file_fanout");
    o.include_weak = j.at("include_weak");
    o.group_by = j.at("group_by").get<std::set<std::string>>();
    o.hide_decided = j.value("hide_decided", false);
    take(validate(o));
    return o;
  });
}
}  // namespace
Result<std::optional<Json>> Relations::verdict(const Endpoint& a, const Endpoint& b) {
  return guard<std::optional<Json>>([&]() -> std::optional<Json> {
    auto db = db::Connection::borrow(library_.database(library::DatabaseKind::userdata));
    auto found = latest(db, {a.asset, b.asset});
    if (!found) return {};
    auto index = db::Connection::borrow(library_.database(library::DatabaseKind::index));
    const bool changed = found->contains("_binding") ? stale(*found, current(index, a.asset), current(index, b.asset))
                                                     : (*found)["a"]["rev"] != a.rev || (*found)["b"]["rev"] != b.rev;
    return std::optional<Json>(std::in_place, Json{{"kind", (*found)["kind"]},
                                                   {"state", changed ? "stale" : "current"},
                                                   {"rel_id", (*found)["rel_id"]},
                                                   {"updated_at", (*found)["updated_at"]}});
  });
}
Result<RelationsOutcome> Relations::run(const RelationsOptions& o, const Sink& sink) {
  return guard<RelationsOutcome>([&] {
    RelationsOutcome out;
    auto db = db::Connection::borrow(library_.database(library::DatabaseKind::userdata));
    auto index = db::Connection::borrow(library_.database(library::DatabaseKind::index));
    if (o.action == "list" || o.action == "export") {
      if (!o.kind.empty() && !supported.contains(o.kind)) throw failure("am.relations.kind_invalid");
      if (!o.state.empty() && !std::set<std::string>{"current", "stale", "orphan", "superseded"}.contains(o.state))
        throw failure("am.relations.state_invalid");
      Read snapshot(db);
      Read index_snapshot(index);
      auto q = take(db.prepare(selection + " ORDER BY a_asset,b_asset"));
      Pair previous{};
      std::size_t count = 0;
      std::vector<Json> group;
      auto emit = [&] {
        std::sort(group.begin(), group.end(), newer);
        for (std::size_t i = 0; i < group.size(); ++i) {
          auto& r = group[i];
          const auto& p = previous;
          const bool superseded = i != 0;
          if ((!o.asset.empty() && p[0] != o.asset && p[1] != o.asset) || (!o.kind.empty() && r["kind"] != o.kind))
            continue;
          if (!o.assets.empty() && std::find(o.assets.begin(), o.assets.end(), p[0]) == o.assets.end() &&
              std::find(o.assets.begin(), o.assets.end(), p[1]) == o.assets.end())
            continue;
          auto a = current(index, p[0]), b = current(index, p[1]);
          const std::string state = superseded                                     ? "superseded"
                                    : a.revision.is_null() || b.revision.is_null() ? "orphan"
                                    : stale(r, a, b)                               ? "stale"
                                                                                   : "current";
          r.erase("_binding");
          if (!o.state.empty() && state != o.state) continue;
          if (o.action == "export") {
            if (superseded) continue;
            r.erase("rel_id");
          } else {
            r["state"] = state;
            r["current_revisions"] = {{"a", a.revision}, {"b", b.revision}};
          }
          if (sink) take(sink(r));
          ++count;
        }
        group.clear();
      };
      while (take(q.step()) == db::Step::row) {
        auto r = row(q);
        Pair p{r["a"]["asset"], r["b"]["asset"]};
        if (p != previous) {
          emit();
          previous = p;
        }
        group.push_back(std::move(r));
      }
      emit();
      out.summary = {{"count", count}, {"library_id", library_.config().library_id}, {"created_at", utc()}};
      return out;
    }
    writable(library_);
    if (o.action == "import") {
      if (!o.source) throw failure("am.relations.file_invalid");
      auto document = import_document(*o.source);
      struct Reports {
        std::shared_ptr<asset_zip::RandomAccessSink> file;
        ~Reports() {
          if (file) (void)file->discard();
        }
      } reports;
      const auto report_path =
          library_.root() / ".am/.am-tmp" / ("relations-report-" + Uuid::v7().to_string() + ".tmp");
      reports.file = take(asset_zip::file_sink(report_path));
      auto transaction = take(db::Transaction::begin(db));
      std::size_t count = 0, writes = 0;
      for (auto& r : document["relations"]) {
        Pair p{r["a"]["asset"], r["b"]["asset"]};
        Json report{{"a", p[0]}, {"b", p[1]}};
        if (!supported.contains(r["kind"].get<std::string>())) {
          report["result"] = "skipped_unsupported_kind";
          if (out.warnings.empty()) out.warnings.push_back(failure("am.relations.unsupported_kind", Errc::unsupported));
        } else if (current(index, p[0]).revision.is_null() || current(index, p[1]).revision.is_null())
          report["result"] = "skipped_missing_asset";
        else {
          auto old = latest(db, p);
          Json differs = Json::array();
          if (old) {
            for (const auto* key : {"kind", "note", "evidence"})
              if ((*old)[key] != r[key]) differs.push_back(key);
            if ((*old)["a"]["rev"] != r["a"]["rev"]) differs.push_back("a_rev");
            if ((*old)["b"]["rev"] != r["b"]["rev"]) differs.push_back("b_rev");
          }
          if (old && differs.empty())
            report["result"] = "unchanged";
          else if (old && !o.replace_conflicts) {
            report["result"] = "conflict";
            report["differs"] = differs;
          } else {
            erase(db, p);
            insert(db, r);
            ++writes;
            report["result"] = old ? "replaced" : "imported";
            if (old) report["differs"] = differs;
            if (o.after_pair) take(o.after_pair(writes));
          }
        }
        const auto line = report.dump() + "\n";
        take(reports.file->write_at(reports.file->size(), std::as_bytes(std::span(line.data(), line.size()))));
        ++count;
      }
      take(reports.file->flush());
      take(reports.file->close());
      take(transaction.commit());
      journal(library_, "relation.set", writes, out);
      std::ifstream input(report_path, std::ios::binary);
      if (!input) throw failure("am.relations.output_failed", Errc::io_error);
      std::string line;
      while (std::getline(input, line))
        if (sink) take(sink(parsed(line)));
      if (!input.eof()) throw failure("am.relations.output_failed", Errc::io_error);
      out.summary = {{"count", count}, {"written", writes}};
      return out;
    }
    if (o.action != "set" && o.action != "clear") throw failure("am.relations.action_invalid");
    if (o.action == "set" && !supported.contains(o.kind)) throw failure("am.relations.kind_invalid");
    if (o.pairs.empty() == !o.source.has_value() || (o.action == "clear" && o.source))
      throw failure("am.relations.pair_invalid");
    auto selected = decisions(o);
    if (selected.size() > 20 && !o.confirmed) {
      auto e = failure("am.cli.confirmation_required");
      e.ctx.detail = std::to_string(selected.size());
      throw e;
    }
    if (o.action == "set") {
      Read snapshot(index);
      Service service(library_.database(library::DatabaseKind::index));
      for (auto& [p, d] : selected) {
        auto a = current(index, p[0]), b = current(index, p[1]);
        if (a.revision.is_null() || b.revision.is_null()) throw failure("am.relations.asset_missing");
        if (o.source && (a.revision != d.a.revision || b.revision != d.b.revision))
          throw failure("am.relations.report_stale");
        if (!o.source) d.evidence = take(service.manual_evidence(p));
        d.a = std::move(a);
        d.b = std::move(b);
      }
    }
    auto transaction = take(db::Transaction::begin(db));
    std::size_t count = 0;
    for (auto& [p, d] : selected) {
      if (o.action == "set") {
        Json evidence{{"_binding", {{"a_manifest_sha256", d.a.manifest}, {"b_manifest_sha256", d.b.manifest}}},
                      {"evidence", std::move(d.evidence)}};
        const auto time = utc();
        erase(db, p);
        insert(db, {{"a", {{"asset", p[0]}, {"rev", d.a.revision}}},
                    {"b", {{"asset", p[1]}, {"rev", d.b.revision}}},
                    {"kind", o.kind},
                    {"note", o.note ? Json(*o.note) : Json(nullptr)},
                    {"evidence", evidence},
                    {"created_at", time},
                    {"updated_at", time}});
      } else
        erase(db, p);
      if (o.after_pair) take(o.after_pair(count + 1));
      ++count;
    }
    take(transaction.commit());
    journal(library_, o.action == "clear" ? "relation.cleared" : "relation.set", count, out);
    out.summary = {{"pairs", count}};
    return out;
  });
}

Result<Json> Relations::get_review(std::string_view name, std::string_view id) {
  return guard<Json>([&] {
    if (name.empty() == id.empty()) throw failure("am.dedup.review_selector_invalid");
    auto db = db::Connection::borrow(library_.database(library::DatabaseKind::userdata));
    auto q = take(
        db.prepare(std::string("SELECT review_id,name,params,cursor,created_at,updated_at FROM dedup_reviews WHERE ") +
                   (id.empty() ? "name=?" : "review_id=?") + " ORDER BY review_id"));
    take(q.bind(1, id.empty() ? name : id));
    std::vector<Json> found;
    while (take(q.step()) == db::Step::row)
      found.push_back({{"review_id", take(q.text(0))},
                       {"name", q.is_null(1) ? Json(nullptr) : Json(take(q.text(1)))},
                       {"params", parsed(take(q.text(2)))},
                       {"cursor", q.is_null(3) ? Json::object() : parsed(take(q.text(3)))},
                       {"created_at", take(q.text(4))},
                       {"updated_at", take(q.text(5))}});
    if (found.empty()) throw failure("am.dedup.review_not_found", Errc::not_found);
    if (found.size() > 1) {
      auto e = failure("am.dedup.review_name_ambiguous");
      for (const auto& r : found) {
        if (!e.ctx.detail.empty()) e.ctx.detail += ", ";
        e.ctx.detail += r["review_id"].get<std::string>();
      }
      throw e;
    }
    return found.front();
  });
}
Result<bool> Relations::resume(Options& options, std::string_view name, std::string_view id) {
  return guard<bool>([&] {
    auto r = take(get_review(name, id));
    auto saved = take(matching_options(r["params"]));
    saved.stop = options.stop;
    saved.progress = options.progress;
    saved.verdict = options.verdict;
    const auto& cursor = r["cursor"];
    if (cursor.contains("a") && !cursor["a"].is_null()) saved.after = canonical({cursor["a"], cursor["b"]});
    auto index = db::Connection::borrow(library_.database(library::DatabaseKind::index));
    const bool result = changed(cursor, marker(index));
    options = std::move(saved);
    return result;
  });
}
Result<RelationsOutcome> Relations::review(const ReviewOptions& o, const Sink& sink) {
  return guard<RelationsOutcome>([&] {
    RelationsOutcome out;
    auto db = db::Connection::borrow(library_.database(library::DatabaseKind::userdata));
    auto index = db::Connection::borrow(library_.database(library::DatabaseKind::index));
    if (o.action == "list") {
      Read snapshot(db);
      Read index_snapshot(index);
      const auto now = marker(index);
      auto q = take(db.prepare(
          "SELECT review_id,name,params,cursor,created_at,updated_at FROM dedup_reviews ORDER BY name,review_id"));
      std::size_t count = 0;
      while (take(q.step()) == db::Step::row) {
        auto cursor = q.is_null(3) ? Json::object() : parsed(take(q.text(3)));
        Json visible = cursor.contains("a") && !cursor["a"].is_null() ? Json{{"a", cursor["a"]}, {"b", cursor["b"]}}
                                                                      : Json(nullptr);
        if (sink)
          take(sink({{"review_id", take(q.text(0))},
                     {"name", q.is_null(1) ? Json(nullptr) : Json(take(q.text(1)))},
                     {"params", parsed(take(q.text(2)))},
                     {"cursor", visible},
                     {"created_at", take(q.text(4))},
                     {"updated_at", take(q.text(5))},
                     {"index_changed", changed(cursor, now)}}));
        ++count;
      }
      out.summary = {{"count", count}};
      return out;
    }
    writable(library_);
    auto tx = take(db::Transaction::begin(db));
    if (o.action == "delete") {
      const auto r = take(get_review(o.name, o.id));
      auto q = take(db.prepare("DELETE FROM dedup_reviews WHERE review_id=?"));
      take(q.bind(1, r["review_id"].get<std::string>()));
      take(q.step());
      out.summary = {{"review_id", r["review_id"]}, {"deleted", true}};
    } else if (o.action == "save") {
      if (o.name.empty() || !o.id.empty()) throw failure("am.dedup.review_selector_invalid");
      take(validate(o.matching));
      auto cursor = marker(index);
      cursor["a"] = nullptr;
      cursor["b"] = nullptr;
      if (o.cursor) {
        const auto p = canonical(*o.cursor);
        cursor["a"] = p[0];
        cursor["b"] = p[1];
      }
      auto old = get_review(o.name, {});
      if (!old && old.error().message_id != "am.dedup.review_not_found") throw old.error();
      const auto time = utc(), id = old ? (*old)["review_id"].get<std::string>() : Uuid::v7().to_string();
      auto q = take(db.prepare(
          "INSERT INTO dedup_reviews(review_id,name,params,cursor,created_at,updated_at) VALUES(?,?,?,?,?,?) "
          "ON CONFLICT(review_id) DO UPDATE SET "
          "params=excluded.params,cursor=excluded.cursor,updated_at=excluded.updated_at"));
      take(q.bind(1, id));
      take(q.bind(2, o.name));
      take(q.bind(3, parameters(o.matching).dump()));
      take(q.bind(4, cursor.dump()));
      take(q.bind(5, old ? (*old)["created_at"].get<std::string>() : time));
      take(q.bind(6, time));
      take(q.step());
      out.summary = {{"review_id", id}, {"name", o.name}};
    } else
      throw failure("am.relations.action_invalid");
    take(tx.commit());
    return out;
  });
}
}  // namespace am::match
