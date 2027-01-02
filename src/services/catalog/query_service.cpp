#include <algorithm>
#include <queue>
#include <sqlite3.h>
#include "am/services/catalog/libraries.hpp"
#include "am/domain/file_types.hpp"
#include <charconv>
#include <map>
#include <set>
#include <tuple>

#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/catalog/query.hpp"
#include "am/services/model_axis.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "am/storage/library/library.hpp"

namespace am::catalog::query {
namespace {
Error problem(std::string id, Errc code = Errc::invalid_argument) {
  return Error::make(code, "Catalog query failed").in("services.catalog").id(std::move(id));
}
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
template <class T, class F>
Result<T> guarded(F f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return problem("am.db.out_of_memory", Errc::resource_exhausted);
  } catch (const std::exception&) {
    return problem("am.catalog.error", Errc::internal);
  }
}
std::string join(const std::vector<std::string>& parts, std::string_view separator) {
  std::string s;
  for (const auto& part : parts) {
    if (!s.empty()) s += separator;
    s += part;
  }
  return s;
}
std::string fts_quote(std::string_view text) {
  std::string q = "\"";
  for (char c : text) {
    if (c == '"') q += '"';
    q += c;
  }
  return q + '"';
}
std::string hash(const Json& query) {
  auto s = query.dump();
  auto sha = take(asset_zip::Sha256::create());
  take(sha.update(std::as_bytes(std::span(s))));
  constexpr char digits[] = "0123456789abcdef";
  std::string out;
  for (auto b : take(sha.finish())) {
    auto n = std::to_integer<unsigned>(b);
    out += digits[n >> 4];
    out += digits[n & 15];
  }
  return out;
}
constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
std::string encode(const Json& j) {
  unsigned bits = 0, buffer = 0;
  std::string out;
  for (unsigned char c : j.dump()) {
    buffer = (buffer << 8) | c;
    bits += 8;
    while (bits >= 6) {
      bits -= 6;
      out += alphabet[(buffer >> bits) & 63];
    }
  }
  if (bits) out += alphabet[(buffer << (6 - bits)) & 63];
  return out;
}
Json decode(std::string_view s) {
  unsigned bits = 0, buffer = 0;
  std::string out;
  for (char c : s) {
    auto n = alphabet.find(c);
    if (n == s.npos) throw problem("am.query.cursor_invalid");
    buffer = (buffer << 6) | static_cast<unsigned>(n);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out += static_cast<char>((buffer >> bits) & 255);
    }
  }
  auto j = Json::parse(out, nullptr, false);
  if (bits >= 6 || (buffer & ((1U << bits) - 1)) || !j.is_object()) throw problem("am.query.cursor_invalid");
  return j;
}
std::string instant(db::IndexDate field) { return std::string(db::index_date_key(field)); }
// candidate_key is NOT NULL, so existence is exactly a positive distinct count.
std::string pending_suggestions(const std::string& asset) {
  return " FROM suggestions s WHERE s.asset_id=" + asset +
         " AND CASE WHEN json_valid(s.target_json) THEN json_extract(s.target_json,'$.field_id') END IS NOT '" +
         model_axis::field_id + "'"
         " AND NOT EXISTS (SELECT 1 FROM userdata.suggestion_decisions d WHERE d.asset_id=s.asset_id "
         "AND d.candidate_key=s.candidate_key AND d.scope='current_basis' AND d.decision='dismissed' "
         "AND d.basis_key=s.basis_key)";
}
std::string needs_review() {
  return "EXISTS (SELECT 1" + pending_suggestions("a.asset_id") + ")";
}
// Read this inside the snapshot. A long-lived reader may span a v1 -> v2 upgrade.
bool has_marks(db::Connection& db) {
  auto version = take(db.prepare("PRAGMA userdata.user_version"));
  if (take(version.step()) != db::Step::row || (version.integer(0) != 1 && version.integer(0) != 2))
    throw problem("am.query.userdata_unavailable", Errc::incomplete);
  return version.integer(0) == 2;
}

// Old read-only dictionaries can contain literal spellings. UNION closes cycles.
std::string tag_closure(const std::string& seeds) {
  return "WITH RECURSIVE edges(x,y) AS MATERIALIZED ("
         "SELECT am_tag_key(alias),am_tag_key(tag) FROM userdata.tag_aliases UNION ALL "
         "SELECT am_tag_key(tag_a),am_tag_key(tag_b) FROM userdata.tag_relations "
         "WHERE status='accepted' AND kind='synonym'), spellings(tag) AS (" + seeds +
         " UNION SELECT y FROM edges JOIN spellings ON x=tag"
         " UNION SELECT x FROM edges JOIN spellings ON y=tag) ";
}

struct Sql {
  bool marks = false;
  std::string marked() const {
    return marks ? "a.asset_id IN (SELECT asset_id FROM userdata.attention_marks)" : "0";
  }
  bool ordered_format = false;
  std::vector<Json> params;
  std::string param(Json value) {
    params.push_back(std::move(value));
    return "?" + std::to_string(params.size());
  }
  db::Statement prepare(db::Connection& db, const std::string& sql) const {
    auto stmt = take(db.prepare(sql));
    for (std::size_t i = 0; i < params.size(); ++i) {
      int k = static_cast<int>(i + 1);
      const auto& v = params[i];
      if (v.is_null())
        take(stmt.bind_null(k));
      else if (v.is_number_integer())
        take(stmt.bind(k, v.get<std::int64_t>()));
      else
        take(stmt.bind(k, v.get_ref<const std::string&>()));
    }
    return stmt;
  }
  std::string asset_match(std::string_view word, bool title = false) {
    return "a.rowid IN (SELECT rowid FROM fts_assets WHERE fts_assets MATCH " +
           param((title ? "title : " : "") + fts_quote(word) + "*") + ")";
  }
  std::string names(std::string_view s) {
    if (std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; }) < 3) return "0";
    return "a.asset_id IN (SELECT asset_id FROM fts_names WHERE fts_names MATCH " + param(fts_quote(s)) + ")";
  }
  std::string comparison(const std::string& field, std::string op, std::string value) {
    static const std::map<std::string, std::string> comparisons{
        {"gt", ">"}, {"ge", ">="}, {"lt", "<"}, {"le", "<="}, {"eq", "="}};
    const auto& cmp = comparisons.at(op);
    auto p = param(value);
    if (field == "size")
      return "coalesce((length(a.content_bytes),a.content_bytes)" + cmp + "(length(" + p + ")," + p + "),0)";
    if (field == "files")
      return "(length(CAST(a.file_count AS TEXT)),CAST(a.file_count AS TEXT))" + cmp + "(length(" + p + ")," + p + ")";
    auto column = field == "added" ? "a.created_at" : "a.modified_at";
    if (value.size() == 10) return "substr(" + std::string(column) + ",1,10)" + cmp + p;
    return instant(field == "modified" ? db::IndexDate::modified : db::IndexDate::created) + cmp + "substr(" + p +
           ",1,length(" + p + ")-1)";
  }
  std::string predicate(const Json& n) {
    if (n.is_null()) return "1";
    for (auto key : {"all", "any"})
      if (n.contains(key)) {
        std::vector<std::string> parts;
        for (const auto& child : n.at(key)) parts.push_back(predicate(child));
        return parts.empty() ? "1" : "(" + join(parts, std::string_view(key) == "all" ? " AND " : " OR ") + ")";
      }
    if (n.contains("not")) return "(NOT (" + predicate(n.at("not")) + "))";
    if (n.contains("word") || n.contains("phrase")) {
      auto s = n.begin().value().get<std::string>();
      auto a = asset_match(s), b = names(s);
      // Seek the next distinct path instead of walking every copy of a popular category.
      return "(" + a + " OR " + b +
             " OR a.asset_id IN (SELECT c.asset_id FROM asset_categories c WHERE c.path IN "
             "(WITH RECURSIVE paths(path) AS (SELECT min(path) FROM asset_categories UNION ALL "
             "SELECT (SELECT min(c.path) FROM asset_categories c WHERE c.path>paths.path) "
             "FROM paths WHERE path IS NOT NULL) "
             "SELECT p.path FROM paths p,json_each(p.path) j WHERE am_fold(j.value)=" +
             param(take(unicode::simple_casefold(s))) + ")))";
    }
    const auto field = n.at("field").get<std::string>(), op = n.at("op").get<std::string>();
    if (field == "field") {
      if (n.at("id") == model_axis::field_id) return "0";
      auto p = param(n.at("id"));
      auto match = op == "eq" ? " AND txt=" + param(n.at("value")) : "";
      return "a.asset_id IN (SELECT asset_id FROM asset_fields WHERE scope='asset' AND field_id=" + p + match + ")";
    }
    const auto& v = n.at("value");
    if (field == "name") return names(v.get_ref<const std::string&>());
    if (field == "review") return needs_review();
    if (field == "attention") return marked();
    if (field == "health") return "a.health=" + param(v);
    if (field == "tag") {
      const auto tag = param(take(tag_search_key(v.get_ref<const std::string&>())));
      return "a.asset_id IN (" + tag_closure("VALUES(" + tag + ")") +
             "SELECT asset_id FROM asset_tags WHERE tag_key IN (SELECT tag FROM spellings))";
    }
    if (field == "source")
      return "a.asset_id IN (SELECT asset_id FROM sources WHERE am_fold(name)=am_fold(" + param(v) + "))";
    if (field == "collection")
      return "a.asset_id IN (SELECT asset_id FROM userdata.collection_items WHERE coll_id=" + param(v) + ")";
    if (field == "category") {
      // Match whole JSON path segments. This also handles embedded slashes and quotes.
      auto p = param(v.dump());
      return "a.asset_id IN (SELECT c.asset_id FROM asset_categories c WHERE c.path IN (SELECT path FROM "
             "(SELECT DISTINCT path FROM asset_categories) p WHERE NOT EXISTS (SELECT 1 FROM json_each(" +
             p + ") j WHERE am_fold(json_extract(p.path,'$['||j.key||']')) IS NOT am_fold(j.value))))";
    }
    if (field == "format" && ordered_format)
      return "EXISTS (SELECT 1 FROM asset_formats f WHERE f.asset_id=a.asset_id AND f.type_id=" +
             param(v) + " COLLATE NOCASE)";
    if (field == "format")
      return "a.asset_id IN (SELECT asset_id FROM asset_formats WHERE type_id=" + param(v) + " COLLATE NOCASE)";
    if (op == "between") {
      auto low = comparison(field, "ge", v[0].get<std::string>());
      return "(" + low + " AND " + comparison(field, "le", v[1].get<std::string>()) + ")";
    }
    return comparison(field, op, v.get<std::string>());
  }
};
void words(const Json& n, bool neg, std::set<std::string>& out) {
  if (!neg && (n.contains("word") || n.contains("phrase"))) out.insert(n.begin().value().get<std::string>());
  if (n.contains("not")) words(n.at("not"), !neg, out);
  for (auto k : {"all", "any"})
    if (n.contains(k))
      for (const auto& child : n.at(k)) words(child, neg, out);
}
std::string rank_expr(Sql& sql, const Json& where) {
  std::set<std::string> terms;
  words(where, false, terms);
  std::vector<std::string> title, body;
  for (const auto& s : terms) {
    title.push_back(sql.asset_match(s, true));
    body.push_back(sql.asset_match(s));
  }
  return "CASE WHEN " + join(title, " AND ") + " THEN 3 WHEN " + join(body, " AND ") + " THEN 2 ELSE 1 END";
}
bool same_field(const Json& n, const std::string& field) {
  auto leaf = [&](const Json& j) {
    if (!j.is_object()) return false;
    const auto key = j.value("field", std::string{});
    return key == field || ((field == "review" || field == "attention") &&
                            (key == "review" || key == "attention"));
  };
  if (leaf(n) || (n.contains("not") && leaf(n.at("not")))) return true;
  return n.contains("any") && std::all_of(n.at("any").begin(), n.at("any").end(), leaf);
}
Json omit(const Json& n, const std::string& field) {
  if (same_field(n, field)) return nullptr;
  if (!n.contains("all")) return n;
  auto group = Json::array();
  for (const auto& c : n.at("all"))
    if (!same_field(c, field)) group.push_back(c);
  return Json{{"all", group}};
}
std::string conditions(Sql& sql, const Json& q, const Json& tree, bool page = false) {
  const auto trash = q.at("trash").get<std::string>();
  // Disqualify the low-selectivity counting index for pages. The ordering key or a
  // selective filter must drive the lookup, even without SQLite statistics.
  std::string prefix;
  if (page && trash == "only" && tree.is_null()) {
    // Test the sparse rowid set before fetching the (potentially large) asset.
    // The unary plus keeps the outer loop on the ordered range, not the rowid list.
    prefix = "+a.rowid IN (SELECT rowid FROM assets WHERE in_trash=1) AND ";
  } else if (trash != "include") {
    prefix = page ? "+a.in_trash" : "a.in_trash";
    prefix += trash == "only" ? "=1 AND " : "=0 AND ";
  }
  return prefix + sql.predicate(tree);
}
template <class F>
auto read_index(db::Connection& db, const Execution& exec, F f) {
  if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
  take(db.exec("BEGIN DEFERRED"));
  struct Read {
    db::Connection& db;
    ~Read() { (void)db.exec("ROLLBACK"); }
  } read{db};
  auto progress = take(db.progress_handler(512, [&] {
    if (exec.on_progress) exec.on_progress();
    return exec.stop.stop_requested();
  }));
  auto meta = take(
      db.prepare("SELECT key,value FROM meta WHERE key IN ('index_generation','index_instance','rebuild_required')"));
  std::map<std::string, std::string> m;
  while (take(meta.step()) == db::Step::row) m[take(meta.text(0))] = take(meta.text(1));
  if (m["rebuild_required"] != "0" || m["index_instance"].empty())
    throw problem("am.match.index_rebuild_required", Errc::incomplete);
  std::int64_t g = 0;
  const auto& str = m["index_generation"];
  const auto parsed = std::from_chars(str.data(), str.data() + str.size(), g);
  if (parsed.ec != std::errc{} || parsed.ptr != str.data() + str.size() || g < 0)
    throw problem("am.match.index_rebuild_required", Errc::incomplete);
  if (exec.expected && (exec.expected->generation != g || exec.expected->instance != m["index_instance"]))
    throw problem("am.query.cursor_stale", Errc::conflict);
  auto result = f(g, m["index_instance"]);
  if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
  return result;
}
template <class F>
Json read(db::Connection& db, const Json& input, const Execution& exec, F f) {
  auto q = take(normalize(input));
  if (q.at("scope") != "library") throw problem("am.query.scope_unsupported", Errc::unsupported);
  return read_index(db, exec, [&](auto g, const auto& instance) {
    auto result = f(q, g, instance);
    result["index_generation"] = g;
    result["query"] = q;
    return result;
  });
}
void validate_id(std::string_view id) {
  const auto uuid = Uuid::parse_canonical(id);
  if (!uuid || uuid->version() != 4 || (uuid->bytes()[8] & 0xc0) != 0x80) throw problem("am.query.invalid_value");
}
struct Key {
  std::string expression;
  bool desc = false;
  bool numeric = false;
  bool nocase = false;
};
std::vector<Key> keys(Sql& sql, const Json& q) {
  const auto& sort = q.at("sort");
  const bool desc = sort.at("dir") == "desc";
  const auto key = sort.at("key").get<std::string>();
  std::vector<Key> result;
  if (key == "title" || key == "size")
    result.push_back({key == "title" ? "a.title IS NULL" : "a.content_bytes IS NULL", false, true});
  if (key == "title") result.push_back({"a.title", desc, false, true});
  if (key == "size") {
    result.push_back({"a.size_len", desc, true});
    result.push_back({"a.content_bytes", desc});
  }
  if (key == "files") result.push_back({"a.file_count", desc, true});
  if (key == "relevance") result.push_back({rank_expr(sql, q.at("where")), desc, true});
  if (key == "added" || key == "relevance")
    result.push_back({instant(db::IndexDate::created), key == "relevance" || desc});
  if (key == "modified") result.push_back({instant(db::IndexDate::modified), desc});
  result.push_back({"a.asset_id", desc});
  return result;
}
Json as_json(db::Statement& s, int i) { return s.is_null(i) ? Json(nullptr) : Json(take(s.text(i))); }

struct PageRange {
  Sql sql;
  std::string predicate;
};

// Only choose the ordered walk if its bounded prefix already contains the
// complete page and the lookahead row. A popular format alone says nothing
// about the selectivity of its intersection with another condition.
bool ordered_format_page(db::Connection& db, const Json& q, int limit, bool marks) {
  if (q.at("sort").at("key") != "added" || q.at("trash") != "exclude") return false;
  const auto& tree = q.at("where");
  const Json* format = nullptr;
  if (tree.contains("all") && tree.at("all").size() == 2) {
    for (const auto& leaf : tree.at("all")) {
      if (leaf.value("field", "") == "format" && !format) format = &leaf;
      else if (leaf.value("field", "") != "health" || leaf.at("value") != "ok") return false;
    }
  } else if (tree.is_object() && tree.value("field", "") == "format") {
    format = &tree;
  }
  if (!format) return false;
  auto candidates = take(db.prepare(
      "SELECT 1 FROM asset_formats WHERE type_id=? COLLATE NOCASE LIMIT 1 OFFSET ?"));
  take(candidates.bind(1, format->at("value").get_ref<const std::string&>()));
  take(candidates.bind(2, static_cast<std::int64_t>(limit)));
  if (take(candidates.step()) != db::Step::row) return false;

  Sql probe;
  probe.marks = marks;
  probe.ordered_format = true;
  const std::string dir = q.at("sort").at("dir") == "desc" ? " DESC" : " ASC";
  // Hypothesis: inspect at most four pages, independent of library size.
  auto hits = probe.prepare(db,
      "SELECT 1 FROM (SELECT asset_id,health,in_trash FROM assets INDEXED BY assets_created ORDER BY " +
      instant(db::IndexDate::created) + dir + ",asset_id" + dir + " LIMIT " + std::to_string(4 * (limit + 1)) +
      ") a WHERE " + conditions(probe, q, tree, true) + " LIMIT 1 OFFSET " + std::to_string(limit));
  return take(hits.step()) == db::Step::row;
}

// An ordered index scan avoids loading every matching manifest for a broad FTS
// query. Preserve direct row lookups when even one page would exhaust the hits.
bool prefer_date_index(db::Connection& db, const Json& q, int limit) {
  const auto& tree = q.at("where");
  const auto& key = q.at("sort").at("key");
  const bool name = key == "added" && tree.is_object() && tree.value("field", "") == "name";
  const bool text = key == "relevance" && (tree.contains("word") || tree.contains("phrase"));
  if (!name && !text) return false;
  const auto& term = tree.at(name ? "value" : tree.contains("word") ? "word" : "phrase");
  auto probe =
      take(db.prepare(name ? "SELECT count(*) FROM (SELECT rowid FROM fts_names WHERE fts_names MATCH ? LIMIT ?)"
                           : "SELECT count(*) FROM (SELECT rowid FROM fts_assets WHERE fts_assets MATCH ? LIMIT ?)"));
  take(probe.bind(1, fts_quote(term.get_ref<const std::string&>()) + (name ? "" : "*")));
  take(probe.bind(2, static_cast<std::int64_t>(limit) + 1));
  take(probe.step());
  return probe.integer(0) > limit;
}

// Adjacent keys with the same direction use a row comparison. A change of
// direction (ascending relevance, descending date) starts a new comparison.
std::string after_key(const std::vector<Key>& keys, const std::vector<std::string>& aliases,
                      const std::vector<std::string>& bound, std::size_t first) {
  std::size_t end = first + 1;
  while (end < keys.size() && keys[end].desc == keys[first].desc) ++end;
  auto tuple = [&](const std::vector<std::string>& parts) {
    std::string out = "(" + parts[first];
    for (auto i = first + 1; i < end; ++i) out += "," + parts[i];
    return out + ")";
  };
  const auto lhs = tuple(aliases), rhs = tuple(bound);
  auto later = lhs + (keys[first].desc ? "<" : ">") + rhs;
  if (end == keys.size()) return later;
  return "(" + later + " OR (" + lhs + "=" + rhs + " AND " + after_key(keys, aliases, bound, end) + "))";
}

std::vector<PageRange> continuation(const Sql& base, const std::vector<Key>& keys,
                                    const std::vector<std::string>& aliases, const Json& values, bool nullable) {
  PageRange range{base, {}};
  const auto last = keys.size() - 1;
  const bool null_tail = nullable && values.at(0) == "1";
  if (nullable && !null_tail && values.at(0) != "0") throw problem("am.query.cursor_invalid");
  const auto first = null_tail ? last : nullable ? 1U : 0U;
  std::vector<std::string> bound(keys.size());
  for (std::size_t i = nullable ? 1U : 0U; i <= last; ++i) {
    const auto& value = values.at(i);
    if (null_tail && i < last) {
      if (!value.is_null()) throw problem("am.query.cursor_invalid");
      continue;
    }
    if (!value.is_string()) throw problem("am.query.cursor_invalid");
    if (keys[i].numeric) {
      const auto& text = value.get_ref<const std::string&>();
      std::int64_t number{};
      auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
      if (ec != std::errc{} || end != text.data() + text.size()) throw problem("am.query.cursor_invalid");
      bound[i] = range.sql.param(number);
    } else {
      bound[i] = range.sql.param(value);
    }
  }
  range.predicate = after_key(keys, aliases, bound, first);
  // A row comparison alone cannot seek an expression index or a NOCASE key
  // with a BINARY tie-breaker. Keep the tuple to resolve ties exactly.
  if (!null_tail && (keys[first].nocase || (!nullable && !keys[first].numeric)))
    range.predicate = aliases[first] + (keys[first].desc ? "<=" : ">=") + bound[first] + " AND " + range.predicate;
  if (!nullable) return {std::move(range)};
  std::string nulls = aliases[1] + " IS NULL";
  if (keys[1].numeric) nulls += " AND " + aliases[2] + " IS NULL";
  if (null_tail) {
    range.predicate = nulls + " AND " + range.predicate;
    return {std::move(range)};
  }
  return {std::move(range), PageRange{base, nulls}};
}
}  // namespace
Result<Service> Service::open(const std::filesystem::path& root) {
  return guarded<Service>([&] {
    library::OpenOptions options;
    options.mode = library::Mode::read_only;
    auto lib = take(library::Library::open(root, options));
    return take(open(lib));
  });
}
Result<Service> Service::open(const library::Library& lib) {
  return guarded<Service>([&] {
    const auto& root = lib.root();
    const auto& idx = lib.database_info(library::DatabaseKind::index);
    // The open-time snapshot predates the writer's automatic index rebuild.
    if (idx.state != library::DatabaseState::ok ||
        (idx.rebuild_required.value_or(true) &&
         (lib.mode() != library::Mode::read_write || take(lib.index_requires_rebuild()))))
      throw problem("am.match.index_rebuild_required", Errc::incomplete);
    const auto& ud = lib.database_info(library::DatabaseKind::userdata);
    if (ud.state != library::DatabaseState::ok) throw problem("am.query.userdata_unavailable", Errc::incomplete);
    auto c = take(db::Connection::open_readonly(root / ".am/index.sqlite", idx.read_mode == "immutable"));
    auto attach = take(c.prepare("ATTACH DATABASE ? AS userdata"));
    take(attach.bind(1, db::Connection::read_uri(root / ".am/userdata.sqlite", ud.read_mode == "immutable")));
    if (!attach.step()) throw problem("am.query.userdata_unavailable", Errc::incomplete);
    take(c.exec("PRAGMA query_only=ON"));
    take(c.register_unicode_fold());
    Service reader(std::move(c), lib.config().library_id, lib.config().name);
    reader.writable_ = lib.capabilities().writable &&
                       lib.capabilities().mode != repository::StorageMode::read_only_default;
    return reader;
  });
}
Result<ManagerValues> Service::manager_values(const Execution& exec) {
  return guarded<ManagerValues>([&] {
    return read_index(db_, exec, [&](auto, const auto&) {
      ManagerValues out;
      out.library = library_id_;
      out.writable = writable_;
      auto scan = [&](const char* sql, auto fn) {
        auto s = take(db_.prepare(sql));
        while (take(s.step()) == db::Step::row) fn(s);
      };
      scan("SELECT am_tag_key(tag),display FROM userdata.tag_dict ORDER BY created_at,tag", [&](auto& s) {
        auto& tag = out.tags[take(s.text(0))];
        if (!tag.dictionary) tag.display = take(s.text(1));
        tag.dictionary = true;
      });
      scan("SELECT am_tag_key(alias),am_tag_key(tag),1 FROM userdata.tag_aliases UNION "
           "SELECT am_tag_key(tag_a),am_tag_key(tag_b),0 FROM userdata.tag_relations "
           "WHERE kind='synonym' AND status='accepted'", [&](auto& s) {
        auto a = take(s.text(0)), b = take(s.text(1));
        if (a == b) return;
        if (s.integer(2)) out.tags[a].canonical = b;
        else out.tags[a].links.push_back(b);
        out.tags[b].links.push_back(a);
      });
      scan("SELECT tag_key,tag,count(*)-sum(in_trash) n,sum(in_trash) FROM asset_tags JOIN assets USING(asset_id) "
           "GROUP BY tag_key,tag ORDER BY tag_key,n DESC,tag", [&](auto& s) {
        auto& tag = out.tags[take(s.text(0))];
        auto spelling = take(s.text(1));
        if (!tag.dictionary && tag.spellings.empty()) tag.display = spelling;
        tag.owners = tag.spellings[spelling] = {s.integer(2), s.integer(3)};
      });
      auto distinct = take(db_.prepare("SELECT in_trash,count(DISTINCT asset_id) FROM asset_tags JOIN assets "
                                       "USING(asset_id) WHERE tag_key=? GROUP BY in_trash"));
      for (auto& [key, tag] : out.tags) {
        if (tag.display.empty()) tag.display = key;
        std::ranges::sort(tag.links);  // A relation may be stored in both directions.
        tag.links.erase(std::ranges::unique(tag.links).begin(), tag.links.end());
        if (tag.spellings.size() < 2) continue;
        take(distinct.bind(1, key));
        while (take(distinct.step()) == db::Step::row)
          (distinct.integer(0) ? tag.owners.trash : tag.owners.active) = distinct.integer(1);
        take(distinct.reset());
      }
      // Intern each distinct path once. Assignments arrive in owner order, so a
      // per-node last owner is sufficient even for siblings on the same asset.
      std::map<std::string, std::vector<ManagedCategory*>> paths;
      auto nodes = [&](const std::string& raw) -> const std::vector<ManagedCategory*>& {
        auto& chain = paths[raw];
        if (!chain.empty()) return chain;
        auto path = Json::parse(raw, nullptr, false);
        if (!path.is_array()) {
          path = Json::array();
          for (size_t pos = 0;;) {
            auto end = raw.find('/', pos);
            path.push_back(raw.substr(pos, end - pos));
            if (end == std::string::npos) break;
            pos = end + 1;
          }
        }
        if (path.empty()) throw problem("am.metadata.invalid_value");
        CategoryPath prefix;
        for (const auto& segment : path) {
          prefix.push_back(segment.get<std::string>());
          chain.push_back(&out.categories[prefix]);
        }
        return chain;
      };
      scan("SELECT path,display,sort_order FROM userdata.category_tree", [&](auto& s) {
        auto& item = *nodes(take(s.text(0))).back();
        item.display = take(s.text(1));
        item.dictionary = true;
        item.position = s.integer(2);
      });
      std::map<ManagedCategory*, std::string> last;
      scan("SELECT path,asset_id,in_trash FROM asset_categories JOIN assets USING(asset_id) ORDER BY asset_id",
           [&](auto& s) {
        const auto& chain = nodes(take(s.text(0)));
        auto id = take(s.text(1));
        auto count = s.integer(2) ? &Counts::trash : &Counts::active;
        ++(chain.back()->direct.*count);
        for (auto* node : chain) {
          auto& previous = last[node];
          if (previous == id) continue;
          previous = id;
          ++(node->branch.*count);
        }
      });
      scan("SELECT field_id,CASE WHEN type GLOB 'plugin:*' THEN json_object('id',field_id,'name',name,"
           "'type',type,'scopes',json(scopes),'unit',coalesce(unit,'')) ELSE definition_json END "
           "FROM userdata.field_defs", [&](auto& s) {
        const auto id = take(s.text(0));
        if (id != model_axis::field_id) out.fields[id].definition = Json::parse(take(s.text(1)));
      });
      scan("SELECT field_id,in_trash,count(DISTINCT asset_id) FROM asset_fields JOIN assets USING(asset_id) "
           "GROUP BY field_id,in_trash", [&](auto& s) {
        auto it = out.fields.find(take(s.text(0)));
        if (it == out.fields.end()) return;
        auto& counts = it->second.values;
        (s.integer(1) ? counts.trash : counts.active) = s.integer(2);
      });
      return out;
    });
  });
}

Result<ManagerAssets> Service::manager_assets(const ManagerFilter& filter, const Execution& exec) {
  return guarded<ManagerAssets>([&] {
    return read_index(db_, exec, [&](auto, const auto&) {
      using Kind = ManagerFilter::Kind;
      if (filter.keys.empty() && filter.kind != Kind::spelling) throw problem("am.metadata.invalid_argument");
      if ((filter.kind == Kind::values || filter.kind == Kind::definitions) &&
          filter.keys.front() == model_axis::field_id) return ManagerAssets{};
      std::string sql = "SELECT asset_id,in_trash FROM assets WHERE ";
      std::string arg;
      switch (filter.kind) {
        case Kind::tags:
        case Kind::other_spellings:
          sql += "asset_id IN (SELECT asset_id FROM asset_tags WHERE tag_key IN (SELECT value FROM json_each(?1))";
          if (filter.kind == Kind::other_spellings) sql += " AND tag<>?2";
          sql += ")";
          arg = Json(filter.keys).dump();
          break;
        case Kind::spelling:
          sql += "asset_id IN (SELECT asset_id FROM asset_tags WHERE tag=?1 AND tag_key=am_tag_key(?1))";
          arg = filter.spelling;
          break;
        case Kind::branch:
          sql += "asset_id IN (SELECT asset_id FROM asset_categories WHERE path IN (SELECT path FROM "
                 "(SELECT DISTINCT path FROM asset_categories) p WHERE NOT EXISTS (SELECT 1 FROM json_each(?1) j "
                 "WHERE json_extract(p.path,'$['||j.key||']') IS NOT j.value)))";
          arg = Json(filter.keys).dump();
          break;
        case Kind::values:
          sql += "asset_id IN (SELECT asset_id FROM asset_fields WHERE scope='asset' AND field_id=?1)";
          arg = filter.keys.front();
          break;
        case Kind::definitions:
          sql += "EXISTS (SELECT 1 FROM json_each(assets.manifest_json,'$.field_definitions') d "
                 "WHERE json_extract(d.value,'$.id')=?1)";
          arg = filter.keys.front();
          break;
      }
      auto query = take(db_.prepare(sql + " ORDER BY asset_id"));
      take(query.bind(1, arg));
      if (filter.kind == Kind::other_spellings) take(query.bind(2, filter.spelling));
      ManagerAssets result;
      while (take(query.step()) == db::Step::row)
        (query.integer(1) ? result.trash : result.active).push_back(take(query.text(0)));
      return result;
    });
  });
}

Result<Json> Service::editor_selection(const std::vector<std::string>& ids, const Execution& exec) {
  return guarded<Json>([&] {
    return read_index(db_, exec, [&](auto generation, const auto& instance) {
      Json result{{"instance", instance}, {"generation", generation}, {"rows", Json::array()}};
      auto tags = take(db_.prepare("SELECT tag_key,tag FROM asset_tags WHERE asset_id=? ORDER BY tag"));
      auto paths = take(db_.prepare("SELECT path FROM asset_categories WHERE asset_id=?"));
      auto fields = take(db_.prepare("SELECT field_id,type_id,txt,coalesce(unit,'') FROM asset_fields "
                                     "WHERE scope='asset' AND asset_id=?"));
      for (const auto& id : ids) {
        if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
        Json item{{"id", id}, {"tags", Json::object()}, {"categories", Json::object()}, {"fields", Json::object()}};
        auto scan = [&](db::Statement& query, auto append) {
          take(query.bind(1, id));
          while (take(query.step()) == db::Step::row) append();
          take(query.reset());
        };
        scan(tags, [&] { item["tags"].emplace(take(tags.text(0)), take(tags.text(1))); });
        scan(paths, [&] {
          const auto raw = take(paths.text(0));
          item["categories"][raw] = Json::parse(raw);
        });
        scan(fields, [&] {
          const auto key = take(fields.text(0)), type = take(fields.text(1)), raw = take(fields.text(2));
          if (key == model_axis::field_id) return;
          Json v = (type == "multi_enum" || type == "boolean") ? Json::parse(raw) : Json(raw);
          if (type == "multi_enum") std::sort(v.begin(), v.end());
          auto& field = item["fields"][key];
          field = {{"field_id", key}, {"value", v}, {"type", type}};
          auto unit = take(fields.text(3));
          if (!unit.empty()) field["unit"] = unit;
        });
        result["rows"].push_back(std::move(item));
      }
      return result;
    });
  });
}

Result<SourceHints> Service::source_hints(int limit, std::int64_t offset, const Execution& exec) {
  return guarded<SourceHints>([&] {
    if (limit < 1 || offset < 0) throw problem("am.query.invalid_value");
    auto page = take(all_source_hints(exec));
    const auto skip = std::min(offset, static_cast<std::int64_t>(page.rows.size()));
    page.rows.erase(page.rows.begin(), page.rows.begin() + skip);
    if (page.rows.size() > static_cast<std::size_t>(limit)) {
      page.more = true;
      page.rows.resize(limit);
    }
    return page;
  });
}

Result<SourceHints> Service::all_source_hints(const Execution& exec) {
  return guarded<SourceHints>([&] {
    return read_index(db_, exec, [&](auto generation, const auto& instance) {
      // Contiguous owners let both counters deduplicate without keeping ID sets.
      auto s = take(db_.prepare(R"sql(
        SELECT s.asset_id,s.kind,am_tag_key(coalesce(s.name,'')),coalesce(s.url,''),coalesce(s.name,'')
        FROM assets a CROSS JOIN sources s USING(asset_id)
        WHERE a.in_trash=0 AND (s.name<>'' OR s.url<>'') ORDER BY a.asset_id
      )sql"));
      struct Count {
        std::int64_t owners = 0, last = 0;
        void add(std::int64_t owner) {
          if (owner != last) {
            ++owners;
            last = owner;
          }
        }
      };
      struct Group {
        Count total;
        std::map<std::string, Count> spellings;
      };
      using SourceKey = std::tuple<std::string, std::string, std::string>;
      std::map<SourceKey, Group> groups;
      auto check = [&] {
        if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
      };
      std::string previous;
      std::int64_t owner = 0;
      while (take(s.step()) == db::Step::row) {
        check();
        auto id = take(s.text(0));
        if (!owner || previous != id) {
          ++owner;
          previous = std::move(id);
        }
        auto& group = groups[{take(s.text(1)), take(s.text(2)), take(s.text(3))}];
        group.total.add(owner);
        group.spellings[take(s.text(4))].add(owner);
      }
      if (exec.on_progress) exec.on_progress();
      check();
      // Map order supplies the binary tie breaks for both the label and the group.
      std::vector<typename decltype(groups)::iterator> order;
      order.reserve(groups.size());
      for (auto it = groups.begin(); it != groups.end(); ++it) {
        check();
        order.push_back(it);
      }
      std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
        check();
        return a->second.total.owners > b->second.total.owners;
      });
      SourceHints result;
      result.stamp = {generation, instance};
      result.rows.reserve(order.size());
      for (auto it : order) {
        check();
        auto node = groups.extract(it);
        auto& spellings = node.mapped().spellings;
        auto best = std::max_element(spellings.begin(), spellings.end(), [&](const auto& a, const auto& b) {
          check();
          return a.second.owners < b.second.owners;
        });
        result.rows.push_back({std::move(std::get<0>(node.key())), best->first, std::move(std::get<2>(node.key())),
                               node.mapped().total.owners});
      }
      return result;
    });
  });
}

Result<std::set<std::string>> Service::tag_keys(const std::vector<std::string>& tags, const Execution& exec) {
  return guarded<std::set<std::string>>([&] {
    return read_index(db_, exec, [&](auto, const auto&) {
      Json seeds = Json::array();
      for (const auto& name : tags) seeds.push_back(take(tag_search_key(name)));
      auto query = take(db_.prepare(tag_closure("SELECT value FROM json_each(?1)") + "SELECT tag FROM spellings"));
      take(query.bind(1, seeds.dump()));
      std::set<std::string> keys;
      while (take(query.step()) == db::Step::row) keys.insert(take(query.text(0)));
      return keys;
    });
  });
}

Result<EditorValues> Service::editor_values(const Execution& exec) {
  return guarded<EditorValues>([&] {
    return read_index(db_, exec, [&](auto generation, const auto& instance) {
      EditorValues result;
      result.instance = instance;
      result.generation = generation;
      std::map<std::string, EditorValue> tags, categories;
      auto scan = [&](const char* sql, auto fn) {
        auto s = take(db_.prepare(sql));
        while (take(s.step()) == db::Step::row) fn(s);
      };
      scan("SELECT am_tag_key(tag),display FROM userdata.tag_dict ORDER BY created_at,tag", [&](auto& s) {
        auto& t = tags[take(s.text(0))];
        if (!t.dictionary) t.display = take(s.text(1));
        t.dictionary = true;
      });
      scan("SELECT am_tag_key(tag),am_tag_key(alias) FROM userdata.tag_aliases", [&](auto& s) {
        auto it = tags.find(take(s.text(0)));
        if (it != tags.end()) it->second.aliases.push_back(take(s.text(1)));
      });
      // Accepted dictionary synonyms are bidirectional. Each keeps its own
      // spelling and owner count, unlike different spellings of one key.
      scan("SELECT am_tag_key(tag_a),am_tag_key(tag_b) FROM userdata.tag_relations "
           "WHERE kind='synonym' AND status='accepted'", [&](auto& s) {
        auto a = tags.find(take(s.text(0))), b = tags.find(take(s.text(1)));
        if (a != tags.end() && b != tags.end()) {
          a->second.synonyms.push_back(b->first);
          b->second.synonyms.push_back(a->first);
        }
      });
      // Only keys with multiple spellings need a second pass for distinct owners.
      // Read the covering (key, spelling, owner) index in grouping order.
      // Filtering the smaller trash set avoids sorting every active tag.
      scan("SELECT tag_key,tag,count(*) n FROM asset_tags WHERE asset_id NOT IN "
           "(SELECT asset_id FROM assets WHERE in_trash=1 AND asset_id IS NOT NULL) "
           "GROUP BY tag_key,tag ORDER BY tag_key,n DESC,tag", [&](auto& s) {
        auto& t = tags[take(s.text(0))];
        if (!t.dictionary && !t.count) t.display = take(s.text(1));
        t.count = t.count ? -1 : s.integer(2);
      });
      auto distinct = take(db_.prepare("SELECT count(DISTINCT t.asset_id) FROM asset_tags t "
                                      "JOIN assets a USING(asset_id) WHERE tag_key=? AND a.in_trash=0"));
      for (auto& [k, t] : tags) {
        if (t.count < 0) {
          take(distinct.bind(1, k));
          take(distinct.step());
          t.count = distinct.integer(0);
          take(distinct.reset());
        }
        t.key = k;
        t.keys.push_back(k);
        t.keys.push_back(take(tag_search_key(t.display)));
        result.tags.push_back(std::move(t));
      }
      auto category = [&](const std::string& raw) -> EditorValue& {
        auto path = Json::parse(raw, nullptr, false);
        if (!path.is_array()) {
          path = Json::array();
          for (size_t pos = 0;;) {
            auto end = raw.find('/', pos);
            path.push_back(raw.substr(pos, end - pos));
            if (end == std::string::npos) break;
            pos = end + 1;
          }
        }
        auto& c = categories[path.dump()];
        c.path = path.get<std::vector<std::string>>();
        return c;
      };
      scan("SELECT path FROM userdata.category_tree", [&](auto& s) { category(take(s.text(0))).dictionary = true; });
      scan("SELECT path,count(*) FROM asset_categories JOIN assets USING(asset_id) WHERE in_trash=0 GROUP BY path",
           [&](auto& s) { category(take(s.text(0))).count = s.integer(1); });
      for (auto& [k, c] : categories) {
        c.key = k;
        c.display = join(c.path, "/");
        c.keys.push_back(take(tag_search_key(c.display)));
        result.categories.push_back(std::move(c));
      }
      return result;
    });
  });
}

Result<std::vector<EditorValues::Match>> EditorValues::filter(bool category, std::string_view input,
                                                             std::size_t limit) const {
  return guarded<std::vector<Match>>([&] {
    const auto needle = take(tag_search_key(input));
    const auto& values = category ? categories : tags;
    enum Rank { own, alias, synonym, prefix, substring, missing };
    std::vector<std::pair<Rank, size_t>> ranked;
    for (size_t i = 0; i < values.size(); ++i) {
      Rank rank = missing;
      auto match = [&](const auto& keys, Rank exact) {
        for (const auto& k : keys) {
          if (k == needle) rank = std::min(rank, exact);
          else if (k.starts_with(needle)) rank = std::min(rank, prefix);
          else if (k.find(needle) != std::string::npos) rank = std::min(rank, substring);
        }
      };
      match(values[i].keys, own);
      match(values[i].aliases, alias);
      match(values[i].synonyms, synonym);
      if (rank != missing) ranked.emplace_back(rank, i);
    }
    const auto n = std::min(limit, ranked.size());
    std::partial_sort(ranked.begin(), ranked.begin() + n, ranked.end(), [&](auto a, auto b) {
      if (a.first != b.first) return a.first < b.first;
      const auto& x = values[a.second];
      const auto& y = values[b.second];
      if (x.count != y.count) return x.count > y.count;
      return a.second < b.second;
    });
    std::vector<Match> matches;
    for (size_t i = 0; i < n; ++i) matches.push_back({ranked[i].second, ranked[i].first <= alias});
    return matches;
  });
}

Result<IndexStamp> Service::stamp(const Execution& exec) {
  return guarded<IndexStamp>([&] {
    return read_index(db_, exec, [](auto generation, const auto& instance) {
      return IndexStamp{generation, instance};
    });
  });
}
Result<Json> Service::info(const Execution& exec) {
  return guarded<Json>([&] {
    return read_index(db_, exec, [&](auto generation, const auto& instance) {
      auto s = take(db_.prepare("SELECT count(*) FROM assets WHERE in_trash=0"));
      take(s.step());
      bool outdated = true;
      auto version = take(db_.prepare("SELECT value FROM meta WHERE key='file_types_version'"));
      if (take(version.step()) == db::Step::row) {
        auto text = take(version.text(0));
        unsigned parsed = 0;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, parsed);
        if (result.ec != std::errc{} || result.ptr != end)
          throw problem("am.db.index", Errc::corrupt_data);
        outdated = parsed < file_types::version;
      }
      return Json{{"formats_outdated", outdated}, {"name", name_},
                  {"library_id", library_id_},
                  {"index_instance", instance},
                  {"index_generation", generation},
                  {"count", s.integer(0)}};
    });
  });
}
Result<Json> Service::view(const std::vector<std::string>& ids, const Execution& exec) {
  return guarded<Json>([&] {
    if (ids.empty() || ids.size() > 500) throw problem("am.query.invalid_value");
    for (const auto& id : ids) validate_id(id);
    return read_index(db_, exec, [&](auto generation, const auto&) {
      auto asset =
          take(db_.prepare("SELECT revision,title,description,modified_at,health,health_detail,in_trash,"
                           "format_minor,stream_damage FROM assets WHERE asset_id=?"));
      auto tags = take(db_.prepare("SELECT tag FROM asset_tags WHERE asset_id=? ORDER BY tag"));
      auto categories = take(db_.prepare("SELECT path FROM asset_categories WHERE asset_id=? ORDER BY path"));
      auto suggestions = take(db_.prepare(
          "SELECT s.target_json,s.value_json FROM suggestions s WHERE s.asset_id=? AND s.owner_scope='asset' "
          "AND s.owner_id=s.asset_id AND NOT EXISTS (SELECT 1 FROM userdata.suggestion_decisions d "
          "WHERE d.asset_id=s.asset_id AND d.candidate_key=s.candidate_key AND d.scope='current_basis' AND d.decision='dismissed' AND d.basis_key=s.basis_key)"));
      const Json target{{"kind", "standard"}, {"field", "tags"}};
      Json rows = Json::array();
      for (const auto& id : ids) {
        if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
        const auto bind = [&](db::Statement& s) {
          take(s.reset());
          take(s.bind(1, id));
        };
        bind(asset);
        if (take(asset.step()) == db::Step::done) {
          rows.push_back({{"type", "not_found"}, {"asset_id", id}});
          continue;
        }
        Json row{{"type", "asset"},
                 {"asset_id", id},
                 {"revision", asset.integer(0)},
                 {"title", as_json(asset, 1)},
                 {"description", as_json(asset, 2)},
                 {"modified_at", take(asset.text(3))},
                 {"health", take(asset.text(4))},
                 {"health_detail", as_json(asset, 5)},
                 {"in_trash", asset.integer(6) != 0},
                 {"tags", nullptr},
                 {"suggested_tags", nullptr},
                 {"categories", nullptr}};
        // Newer minor and invalid V3 graphs have no keyed projections. V4 stream
        // damage alone does not invalidate the metadata graph.
        if (asset.integer(7) == 0 && (row["health"] != "corrupt" || asset.integer(8))) {
          auto& confirmed = row["tags"] = Json::array();
          auto& paths = row["categories"] = Json::array();
          bind(tags);
          while (take(tags.step()) == db::Step::row) confirmed.push_back(take(tags.text(0)));
          bind(categories);
          while (take(categories.step()) == db::Step::row) paths.push_back(Json::parse(take(categories.text(0))));
          bind(suggestions);
          std::set<std::string> proposed;
          while (take(suggestions.step()) == db::Step::row) {
            if (Json::parse(take(suggestions.text(0)), nullptr, false) != target) continue;
            const auto values = Json::parse(take(suggestions.text(1)), nullptr, false);
            if (values.is_array() &&
                std::all_of(values.begin(), values.end(), [](const Json& v) { return v.is_string(); }))
              for (const auto& tag : values) proposed.insert(tag.get<std::string>());
          }
          row["suggested_tags"] = proposed;
        }
        rows.push_back(std::move(row));
      }
      Json result{{"library_id", library_id_}, {"index_generation", generation}};
      result["rows"] = std::move(rows);
      return result;
    });
  });
}
Result<ModelSources> Service::model_sources(std::string_view id, const Execution& exec) {
  return guarded<ModelSources>([&] {
    validate_id(id);
    return read_index(db_,exec,[&](auto, const auto&) {
      // Read the definition once per asset, even when no model has an explicit value.
      auto header = take(db_.prepare(
          "SELECT manifest_sha256,health,format_minor,"
          "(SELECT d.value FROM json_each(a.manifest_json,'$.field_definitions') d "
          "WHERE json_extract(d.value,'$.id')=? LIMIT 1) FROM assets a WHERE a.asset_id=?"));
      take(header.bind(1,model_axis::field_id));
      take(header.bind(2,id));
      if (take(header.step()) != db::Step::row) throw problem("am.repo.asset_not_found",Errc::not_found);
      const auto health = take(header.text(1));
      if (health == "missing") throw problem("am.catalog.asset_missing",Errc::not_found);
      if (health == "corrupt") throw problem("am.catalog.known_corrupt",Errc::corrupt_data);
      if (header.integer(2) > 0) throw problem("am.catalog.newer_minor",Errc::unsupported);
      ModelSources result{take(header.text(0)),{}};
      const bool valid = header.is_null(3) || model_axis::compatible(model_axis::Json::parse(take(header.text(3))));
      auto files = take(db_.prepare(
          "SELECT f.file_id,f.storage_path,f.sha256,f.size,f.type_id,v.txt FROM files f "
          "LEFT JOIN asset_fields v ON v.asset_id=f.asset_id AND v.scope='file' AND v.owner_id=f.file_id "
          "AND v.field_id=? WHERE f.asset_id=? ORDER BY length(f.size) DESC,f.size DESC,f.storage_path COLLATE BINARY"));
      take(files.bind(1,model_axis::field_id));
      take(files.bind(2,id));
      while (take(files.step()) == db::Step::row) {
        if (exec.stop.stop_requested()) throw problem("am.cancelled",Errc::cancelled);
        const auto path = take(files.text(1));
        const auto type = files.is_null(4) ? std::string(model_axis::inferred_type(path)) : take(files.text(4));
        if (!model_axis::supports(type)) continue;
        std::optional<std::string> code;
        if (!files.is_null(5)) code = take(files.text(5));
        result.files.push_back({take(files.text(0)),path,take(files.text(2)),take(files.text(3)),type,
                                model_axis::resolve(valid,code)});
      }
      // Keep the SQL size/path ordering within each format.
      std::stable_sort(result.files.begin(), result.files.end(), [](const auto& a, const auto& b) {
        return geometry::model_format(a.type) < geometry::model_format(b.type);
      });
      return result;
    });
  });
}
Result<PreviewSources> Service::preview_sources(std::string_view id, const Execution& exec, PreviewSelection selection) {
  return guarded<PreviewSources>([&] {
    validate_id(id);
    return read_index(db_, exec, [&](auto, const auto&) {
      // Details only need the indexed identity. One joined row still distinguishes
      // a known corrupt asset with no usable files, without a sort or a full scan.
      const bool manifest_only = selection == PreviewSelection::manifest_only;
      auto s = take(db_.prepare(manifest_only ?
          "SELECT a.manifest_sha256,f.file_id,NULL,NULL,a.health,a.format_minor "
          "FROM assets a LEFT JOIN files f ON f.asset_id=a.asset_id WHERE a.asset_id=? LIMIT 1" :
          "SELECT a.manifest_sha256,f.file_id,f.storage_path,f.sha256,a.health,a.format_minor "
          "FROM assets a LEFT JOIN files f ON f.asset_id=a.asset_id WHERE a.asset_id=? "
          "ORDER BY (f.file_id=a.primary_preview) DESC,length(f.size) DESC,f.size DESC,f.storage_path COLLATE BINARY"));
      take(s.bind(1, id));
      if (take(s.step()) != db::Step::row) throw problem("am.repo.asset_not_found", Errc::not_found);
      if (take(s.text(4)) == "missing") throw problem("am.catalog.asset_missing", Errc::not_found);
      if (take(s.text(4)) == "corrupt" && s.is_null(1)) throw problem("am.catalog.known_corrupt", Errc::corrupt_data);
      if (s.integer(5) > 0) throw problem("am.catalog.newer_minor", Errc::unsupported);
      PreviewSources result{take(s.text(0)), {}};
      if (manifest_only) return result;
      do {
        if (!s.is_null(1)) result.files.push_back({take(s.text(1)), take(s.text(2)), take(s.text(3))});
      } while (take(s.step()) == db::Step::row);
      return result;
    });
  });
}
Result<Json> Service::count(const Json& input, const Execution& exec) {
  return guarded<Json>([&] {
    return read(db_, input, exec, [&](const Json& q, auto, const auto&) {
      Sql sql;
      sql.marks = q.at("v") == 3 && has_marks(db_);
      auto where = conditions(sql, q, q.at("where"));
      auto s = sql.prepare(db_, "SELECT count(*) FROM assets a WHERE " + where);
      take(s.step());
      return Json{{"count", s.integer(0)}};
    });
  });
}
struct FacetTotals {
  using Counts = std::map<std::string, std::int64_t>;
  std::map<std::string, Counts> counts;
  std::map<std::string, Counts> active, fallback;

  Json finish(int limit, const Execution& exec) const {
    Json groups = Json::object();
    struct Bucket {
      std::string label;
      std::int64_t count;
    };
    auto before = [](const Bucket& a, const Bucket& b) {
      return a.count != b.count ? a.count > b.count : a.label < b.label;
    };
    for (const auto& [field, values] : counts) {
      std::vector<Bucket> buckets;
      for (const auto& [key, n] : values) {
        if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
        if (field != "tag") buckets.push_back({key, n});
        else {
          const auto& variants = active.contains(key) ? active.at(key) : fallback.at(key);
          // Iteration in byte order breaks ties between equally frequent spellings.
          auto best = std::max_element(variants.begin(), variants.end(),
                                      [](const auto& a, const auto& b) { return a.second < b.second; });
          buckets.push_back({best->first, n});
        }
      }
      const auto size = std::min(buckets.size(), static_cast<std::size_t>(limit));
      std::partial_sort(buckets.begin(), buckets.begin() + size, buckets.end(), before);
      auto& group = groups[field] = Json::array();
      for (std::size_t i = 0; i < size; ++i) {
        auto& item = buckets[i];
        group.push_back({{"value", field == "category" ? Json::parse(item.label) : Json(item.label)},
                         {"count", item.count}});
      }
    }
    return groups;
  }
};

Result<Json> Service::facets(const Json& input, const std::vector<std::string>& fields, int limit,
                             const Execution& exec) {
  return facets_impl(input, fields, limit, exec, nullptr);
}
Result<Json> Service::facets_impl(const Json& input, const std::vector<std::string>& fields, int limit,
                                  const Execution& exec, FacetTotals* totals) {
  return guarded<Json>([&] {
    return read(db_, input, exec, [&](const Json& q, auto, const auto&) {
      if (limit < 1 || limit > 1000) throw problem("am.query.invalid_value");
      const bool marks = (q.at("v") == 3 || std::ranges::find(fields, "attention") != fields.end()) &&
                         has_marks(db_);
      Json result = Json::object();
      for (const auto& field : fields) {
        if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
        if (totals) totals->counts.try_emplace(field);
        std::string source, column;
        bool unique = false;
        if (field == "review" || field == "attention") {
          const std::string value = field == "review" ? "pending" : "marked";
          Sql sql;
          sql.marks = marks;
          const auto where = conditions(sql, q, omit(q.at("where"), field));
          auto s = sql.prepare(db_, "SELECT count(*) FROM assets a WHERE " + where + " AND " +
                                   (field == "review" ? needs_review() : sql.marked()));
          take(s.step());
          if (totals) totals->counts[field][value] += s.integer(0);
          result[field] = Json::array({{{"value", value}, {"count", s.integer(0)}}});
          continue;
        }
        if (field == "format") {
          source = "CROSS JOIN asset_formats f ON f.asset_id=a.asset_id";
          column = "f.type_id";
          unique = true;
        } else if (field == "health") {
          column = "a.health";
          unique = true;
        } else if (field == "tag") {
          // Counts respect the other filters. The label is library-wide, even
          // for trash-only results. Use a stored spelling if none are active.
          Sql sql;
          sql.marks = marks;
          const auto where = conditions(sql, q, omit(q.at("where"), field));
          if (totals) {
            // Count owners once per key. Labels, unlike counts, use all active
            // assets, including libraries where the other filters had no hits.
            auto owners = sql.prepare(db_,
                "SELECT f.tag_key,count(DISTINCT a.asset_id) FROM assets a "
                "JOIN asset_tags f ON f.asset_id=a.asset_id WHERE " + where + " AND f.tag<>'' GROUP BY f.tag_key");
            while (take(owners.step()) == db::Step::row)
              totals->counts[field][take(owners.text(0))] += owners.integer(1);
            auto labels = take(db_.prepare(
                "SELECT f.tag_key,f.tag,sum(a.in_trash=0),count(*) FROM asset_tags f "
                "JOIN assets a ON a.asset_id=f.asset_id WHERE f.tag<>'' GROUP BY f.tag_key,f.tag"));
            while (take(labels.step()) == db::Step::row) {
              auto key = take(labels.text(0)), tag = take(labels.text(1));
              if (labels.integer(2)) totals->active[key][tag] += labels.integer(2);
              totals->fallback[key][tag] += labels.integer(3);
            }
            continue;
          }
          auto s = sql.prepare(db_,
              // Per-spelling counts need no DISTINCT: (asset_id,tag) is unique.
              // Only keys with several spellings pay for an exact asset count.
              "WITH spellings(tag,n) AS MATERIALIZED ("
              "SELECT f.tag,count(*) FROM assets a CROSS JOIN asset_tags f ON f.asset_id=a.asset_id "
              "WHERE " + where + " AND f.tag<>'' GROUP BY f.tag),"
              " keys(k,n,fallback) AS MATERIALIZED (SELECT am_tag_key(tag),sum(n),min(tag) FROM spellings GROUP BY 1),"
              " marked(k,n,fallback,many) AS MATERIALIZED (SELECT k,n,fallback,"
              "(SELECT min(tag) FROM asset_tags WHERE tag_key=k)<>(SELECT max(tag) FROM asset_tags WHERE tag_key=k) "
              "FROM keys),"
              " counts(k,n,fallback,many) AS MATERIALIZED (SELECT m.k,CASE WHEN m.many THEN ("
              "SELECT count(DISTINCT a.asset_id) FROM asset_tags f CROSS JOIN assets a ON a.asset_id=f.asset_id "
              "WHERE f.tag_key=m.k AND " + where + ") ELSE m.n END,m.fallback,m.many FROM marked m),"
              " labels AS MATERIALIZED (SELECT am_tag_key(tag) k,display,row_number() OVER ("
              "PARTITION BY am_tag_key(tag) ORDER BY created_at,tag) pos FROM userdata.tag_dict) "
              "SELECT coalesce(nullif(d.display,''),CASE WHEN c.many THEN (SELECT t.tag FROM asset_tags t "
              "JOIN assets active ON active.asset_id=t.asset_id WHERE t.tag_key=c.k AND active.in_trash=0 "
              "GROUP BY t.tag ORDER BY count(*) DESC,t.tag COLLATE BINARY LIMIT 1) END,c.fallback) AS val,c.n,c.k "
              "FROM counts c LEFT JOIN labels d ON d.k=c.k AND d.pos=1 "
              "ORDER BY c.n DESC,val COLLATE BINARY,c.k LIMIT " + std::to_string(limit));
          auto& values = result[field] = Json::array();
          while (take(s.step()) == db::Step::row) {
            Json item{{"value", take(s.text(0))}, {"count", s.integer(1)}};
            if (exec.include_tag_keys) {
              auto key = take(s.text(2));
              if (key != take(tag_search_key(item.at("value").get_ref<const std::string&>())))
                item["key"] = std::move(key);
            }
            values.push_back(std::move(item));
          }
          continue;
        } else if (field == "category") {
          source = "CROSS JOIN asset_categories f ON f.asset_id=a.asset_id";
          column = "f.path";
          unique = true;
        } else if (field == "source") {
          source = "JOIN sources f ON f.asset_id=a.asset_id";
          column = "f.name";
        } else
          throw problem("am.query.invalid_value");
        Sql sql;
        sql.marks = marks;
        auto where = conditions(sql, q, omit(q.at("where"), field));
        auto s =
            sql.prepare(db_, "SELECT " + column + " AS val," + (unique ? "count(*)" : "count(DISTINCT a.asset_id)") +
                                 " AS n FROM assets a " + source + " WHERE " + where + " AND " + column +
                                 "<>'' GROUP BY val" +
                                 (totals ? "" : " ORDER BY n DESC,val COLLATE BINARY LIMIT " + std::to_string(limit)));
        auto values = Json::array();
        while (take(s.step()) == db::Step::row) {
          auto value = take(s.text(0));
          if (totals) {
            if (field == "category") value = Json::parse(value).dump();
            totals->counts[field][value] += s.integer(1);
            continue;
          }
          values.push_back(
              {{"value", field == "category" ? Json::parse(value) : Json(value)}, {"count", s.integer(1)}});
        }
        result[field] = values;
      }
      return Json{{"facets", result}};
    });
  });
}
Result<Json> Service::page(const Json& input, int limit, std::string_view after, const Execution& exec) {
  return page_impl(input, limit, after, exec, nullptr);
}
Result<Json> Service::page_impl(const Json& input, int limit, std::string_view after, const Execution& exec,
                                Json* positions) {
  return guarded<Json>([&] {
    return read(db_, input, exec, [&](const Json& q, auto generation, const auto& instance) {
      if (limit < 1 || limit > 1000) throw problem("am.query.invalid_value");
      Sql sql;
      sql.marks = (exec.include_attention || q.at("v") == 3) && has_marks(db_);
      auto sort = keys(sql, q);
      Json identity{{"v", 1},
                    {"library_id", library_id_},
                    {"index_generation", generation},
                    {"index_instance", instance},
                    {"query_hash", hash(q)},
                    {"sort", q.at("sort")}};
      sql.ordered_format = after.empty() && (!positions || positions->is_null()) &&
                           ordered_format_page(db_, q, limit, sql.marks);
      auto where = conditions(sql, q, q.at("where"), true);
      std::vector<std::string> select, order, aliases;
      const bool nullable = q.at("sort").at("key") == "title" || q.at("sort").at("key") == "size";
      for (std::size_t i = 0; i < sort.size(); ++i) {
        std::string k = "k" + std::to_string(i);
        select.push_back(sort[i].expression + " AS " + k);
        aliases.push_back(k + (sort[i].nocase ? " COLLATE NOCASE" : ""));
        // The discriminator stays in the cursor. Native NULLS LAST lets SQLite use assets_title.
        if (!nullable || i != 0)
          order.push_back(aliases.back() + (sort[i].desc ? " DESC" : " ASC") +
                          (nullable && i == 1 ? " NULLS LAST" : ""));
      }
      std::vector<PageRange> ranges{{sql, {}}};
      if (positions && !positions->is_null()) {
        if (!positions->is_array() || positions->size() != sort.size()) throw problem("am.query.cursor_invalid");
        ranges = continuation(sql, sort, aliases, *positions, nullable);
      } else if (!after.empty()) {
        auto cursor = decode(after);
        if (cursor.value("v", Json(nullptr)) == 3 && cursor.contains("snapshot"))
          throw problem("am.query.cursor_stale", Errc::conflict);
        if (cursor.value("v", Json(nullptr)) != 1 || !cursor.contains("asset_id") ||
            !cursor.at("asset_id").is_string() || !cursor.contains("key") || !cursor.at("key").is_array())
          throw problem("am.query.cursor_invalid");
        for (auto it = identity.begin(); it != identity.end(); ++it) {
          if (!cursor.contains(it.key()) || cursor.at(it.key()).type() != it.value().type()) {
            // JSON parsing can distinguish unsigned and signed representations of the same generation.
            if (!cursor.contains(it.key()) || !cursor.at(it.key()).is_number_integer() ||
                !it.value().is_number_integer())
              throw problem("am.query.cursor_invalid");
          }
          if (cursor.at(it.key()) != it.value()) throw problem("am.query.cursor_stale");
        }
        const auto& values = cursor.at("key");
        if (values.size() != sort.size() || values.back() != cursor.at("asset_id"))
          throw problem("am.query.cursor_invalid");
        ranges = continuation(sql, sort, aliases, values, nullable);
      }
      if (positions) *positions = Json::array();
      auto rows = Json::array();
      Json last = nullptr;
      const bool by_date = sql.ordered_format || prefer_date_index(db_, q, limit);
      const auto projection =
          "SELECT * FROM (SELECT a.asset_id,a.revision,a.title,a.formats,a.file_count,"
          "a.content_bytes,a.created_at,a.health,a.in_trash,a.incomplete,a.primary_preview," +
          join(select, ",") + " FROM assets a" + (by_date ? " INDEXED BY assets_created" : "") + " WHERE " + where +
          ")";
      const auto ordering = " ORDER BY " + join(order, ",") + " LIMIT ";
      // A single first volume has no ordering cost. For multiple matches,
      // restart with the canonical ordering before returning any names.
      auto probe = take(db_.prepare(
          "SELECT original_name FROM input_objects WHERE asset_id=? AND volume_index<=0 LIMIT 2"));
      std::optional<db::Statement> ordered, total_sources;
      std::optional<db::Statement> mark;
      if (exec.include_attention && sql.marks)
        mark.emplace(take(db_.prepare("SELECT note FROM userdata.attention_marks WHERE asset_id=?")));
      auto suggestions = take(db_.prepare("SELECT count(DISTINCT s.candidate_key)" + pending_suggestions("?")));
      bool more = false;
      for (const auto& range : ranges) {
        const auto seek = range.predicate.empty() ? "" : " WHERE " + range.predicate;
        const auto sql_text =
            projection + seek + ordering + std::to_string(static_cast<std::size_t>(limit + 1) - rows.size());
        if (exec.on_page_plan) {
          auto explain = range.sql.prepare(db_, "EXPLAIN QUERY PLAN " + sql_text);
          std::vector<std::string> details;
          while (take(explain.step()) == db::Step::row) details.push_back(take(explain.text(3)));
          exec.on_page_plan(details);
        }
        auto stmt = range.sql.prepare(db_, sql_text);
        while (take(stmt.step()) == db::Step::row) {
          if (rows.size() == static_cast<std::size_t>(limit)) {
            more = true;
            break;
          }
          auto id = take(stmt.text(0));
          auto sources = Json::array();
          std::int64_t source_count = 0;
          take(probe.reset());
          take(probe.bind(1, id));
          if (take(probe.step()) == db::Step::row) {
            auto name = take(probe.text(0));
            if (take(probe.step()) == db::Step::done) {
              sources.push_back(std::move(name));
              source_count = 1;
            } else {
              if (!ordered)
                ordered.emplace(take(db_.prepare(
                    "SELECT original_name FROM input_objects WHERE asset_id=? AND volume_index<=0 "
                    "ORDER BY input_id,volume_index,object_id LIMIT 4")));
              take(ordered->reset());
              take(ordered->bind(1, id));
              while (take(ordered->step()) == db::Step::row)
                if (++source_count <= 3) sources.push_back(take(ordered->text(0)));
            }
          }
          if (source_count == 4) {
            if (!total_sources)
              total_sources.emplace(
                  take(db_.prepare("SELECT count(*) FROM input_objects WHERE asset_id=? AND volume_index<=0")));
            take(total_sources->reset());
            take(total_sources->bind(1, id));
            take(total_sources->step());
            source_count = total_sources->integer(0);
            take(total_sources->reset());
          }
          take(suggestions.reset());
          take(suggestions.bind(1, id));
          take(suggestions.step());
          auto row = Json::object();
          row.emplace("library_id", library_id_);
          if (mark) {
            take(mark->reset());
            take(mark->bind(1, id));
            if (take(mark->step()) == db::Step::row) row.emplace("attention_note", as_json(*mark, 0));
          }
          row.emplace("asset_id", std::move(id));
          row.emplace("revision", stmt.integer(1));
          row.emplace("title", as_json(stmt, 2));
          row.emplace("formats", stmt.is_null(3) ? Json::array() : Json::parse(take(stmt.text(3))));
          row.emplace("file_count", stmt.integer(4));
          row.emplace("content_bytes", as_json(stmt, 5));
          row.emplace("created_at", take(stmt.text(6)));
          row.emplace("health", take(stmt.text(7)));
          row.emplace("in_trash", stmt.integer(8) != 0);
          row.emplace("incomplete", stmt.integer(9) != 0);
          row.emplace("primary_preview", as_json(stmt, 10));
          row.emplace("sources", std::move(sources));
          row.emplace("source_count", source_count);
          row.emplace("suggestion_count", suggestions.integer(0));
          rows.push_back(std::move(row));
          last = Json::array();
          for (std::size_t i = 0; i < sort.size(); ++i) last.push_back(as_json(stmt, 11 + static_cast<int>(i)));
          if (positions) positions->push_back(last);
        }
        if (more) break;
      }
      Json next = nullptr;
      if (more && !positions) {
        identity["asset_id"] = last.back();
        identity["key"] = last;
        next = encode(identity);
      }
      if (positions) return Json{{"rows", std::move(rows)}, {"more", more}};
      return Json{{"rows", std::move(rows)}, {"next_cursor", next}};
    });
  });
}

namespace {
std::string path_text(const std::filesystem::path& path) {
  auto bytes = path.generic_u8string();
  return {bytes.begin(), bytes.end()};
}
Json describe(const OpenedLibrary& lib) {
  return {{"library_id", lib.ref.library_id.empty() ? Json(nullptr) : Json(lib.ref.library_id)},
          {"path", path_text(lib.ref.path)}, {"name", lib.ref.name}, {"state", state_name(lib.state)},
          {"index_generation", lib.reader ? Json(lib.stamp.generation) : Json(nullptr)},
          {"message_id", lib.reader ? Json(nullptr) : Json(lib.message_id)}};
}

// SQLite's NOCASE compares ASCII-folded bytes up to NUL, then the full
// byte lengths. The SQL projection already split uint64 sizes into length
// and digits, and normalized fractional dates. Do not reconstruct either.
int compare_part(const Key& key, const Json& a, const Json& b) {
  if (a.is_null() || b.is_null()) return int(!a.is_null()) - int(!b.is_null());
  const auto& x = a.get_ref<const std::string&>();
  const auto& y = b.get_ref<const std::string&>();
  if (key.numeric) {
    std::int64_t left{}, right{};
    std::from_chars(x.data(), x.data() + x.size(), left);
    std::from_chars(y.data(), y.data() + y.size(), right);
    return (left > right) - (left < right);
  }
  if (!key.nocase) return x.compare(y);
  const int order = sqlite3_strnicmp(x.data(), y.data(), static_cast<int>(std::min(x.size(), y.size())));
  return order ? order : (x.size() > y.size()) - (x.size() < y.size());
}
struct Slice {
  Json rows, positions;
  std::size_t next = 0;
};
Json merge_rows(const std::vector<OpenedLibrary>& libs, const Json& q, std::vector<Slice>& slices,
                Json& positions, int limit, std::stop_token stop) {
  Sql sql;
  const auto sort = keys(sql, q);
  auto later = [&](std::size_t i, std::size_t j) {
    const auto& a = slices[i].positions.at(slices[i].next);
    const auto& b = slices[j].positions.at(slices[j].next);
    for (std::size_t k = 0; k < sort.size(); ++k) {
      int order = 0;
      if (k + 1 == sort.size()) order = libs[i].ref.library_id.compare(libs[j].ref.library_id);
      if (!order) order = compare_part(sort[k], a.at(k), b.at(k));
      if (order) return sort[k].desc ? order < 0 : order > 0;
    }
    return false;
  };
  std::priority_queue<std::size_t, std::vector<std::size_t>, decltype(later)> heads(later);
  for (std::size_t i = 0; i < slices.size(); ++i)
    if (!slices[i].rows.empty()) heads.push(i);
  auto rows = Json::array();
  while (!heads.empty() && rows.size() < static_cast<std::size_t>(limit)) {
    if (stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
    const auto i = heads.top();
    heads.pop();
    auto& part = slices[i];
    positions[i] = std::move(part.positions[part.next]);
    rows.push_back(std::move(part.rows[part.next]));
    if (++part.next < part.rows.size()) heads.push(i);
  }
  return rows;
}
}  // namespace

Result<Json> MultiQuery::run(const std::vector<LibraryRef>& refs, const Json& input,
                             const Execution& exec, const OpenPolicy& policy) const {
  return guarded<Json>([&] {
    auto q = take(normalize(input));
    q["scope"] = "all";
    const bool totals = count || !facets.empty();
    if ((totals && !after.empty()) || limit < 1 || limit > 1000 || facet_limit < 1 || facet_limit > 1000)
      throw problem("am.query.invalid_value");
    auto libs = take(open_libraries(refs, exec.stop, policy));
    // The slowest path decides when the opens end. Observe the indexes again so
    // that a write during that wait does not make a first page stale.
    for (auto& lib : libs) {
      if (!lib.reader) continue;
      auto stamp = lib.reader->stamp({exec.stop, {}});
      if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
      if (stamp) lib.stamp = std::move(*stamp);
      else lib = {lib.ref, LibraryState::index_unusable, stamp.error().message_id, {}, {}};
    }
    auto descriptions = Json::array();
    for (const auto& lib : libs) descriptions.push_back(describe(lib));
    // CLI argument order is not part of the set. Preserve it in the header,
    // but use stable slots for the cursor, even for offline explicit paths.
    std::ranges::sort(libs, [](const auto& a, const auto& b) {
      return std::tie(a.ref.library_id, a.ref.path) < std::tie(b.ref.library_id, b.ref.path);
    });
    auto membership = Json::array();
    for (const auto& lib : libs) {
      membership.push_back({lib.ref.library_id, path_text(lib.ref.path), state_name(lib.state),
                            lib.stamp.generation, lib.stamp.instance});
    }
    const bool single = libs.size() == 1;
    const auto identity = hash(Json::array({q, membership}));
    if (on_snapshot) on_snapshot(identity);
    auto positions = Json::array();
    for (std::size_t i = 0; i < libs.size(); ++i) positions.push_back(nullptr);
    if (!after.empty()) {
      auto cursor = decode(after);
      auto v = cursor.value("v", Json(nullptr));
      if (v != 1 && v != 3) throw problem("am.query.cursor_invalid");
      if (single != (v == 1)) throw problem("am.query.cursor_stale", Errc::conflict);
      if (!single) {
        if (!cursor.contains("snapshot") || !cursor["snapshot"].is_string() ||
            !cursor.contains("positions") || !cursor["positions"].is_array())
          throw problem("am.query.cursor_invalid");
        if (cursor["snapshot"] != identity) throw problem("am.query.cursor_stale", Errc::conflict);
        positions = std::move(cursor["positions"]);
        if (positions.size() != libs.size()) throw problem("am.query.cursor_invalid");
      } else if (!libs[0].reader) throw problem("am.query.cursor_stale", Errc::conflict);
    }
    for (std::size_t i = 1; i < libs.size(); ++i) {
      const auto& left = libs[i - 1].ref;
      const auto& right = libs[i].ref;
      if (!left.library_id.empty() && left.library_id == right.library_id)
        throw Error::make(Errc::conflict, "Duplicate library", path_text(left.path) + " | " + path_text(right.path))
            .id("am.query.duplicate_library").for_library(left.library_id);
    }
    if (std::ranges::none_of(libs, [](const auto& lib) { return lib.reader.has_value(); }))
      throw Error::make(Errc::incomplete, "No available library", descriptions.dump()).id("am.query.no_libraries");

    Json result{{"libraries", std::move(descriptions)}, {"query", q}, {"next_cursor", nullptr}};
    q["scope"] = "library";
    std::vector<Slice> slices(libs.size());
    std::int64_t total = 0;
    FacetTotals groups;
    bool more = false;
    auto fields = facets;
    std::ranges::sort(fields);
    fields.erase(std::unique(fields.begin(), fields.end()), fields.end());
    for (std::size_t i = 0; i < libs.size(); ++i) {
      auto& lib = libs[i];
      if (!lib.reader) continue;
      Execution local = exec;
      local.expected = &lib.stamp;
      if (single) result["index_generation"] = lib.stamp.generation;
      if (!totals) {
        if (single) {
          auto page = take(lib.reader->page(q, limit, after, local));
          result["rows"] = std::move(page.at("rows"));
          result["next_cursor"] = std::move(page.at("next_cursor"));
        } else {
          auto& slice = slices[i];
          slice.positions = positions[i];
          auto part = take(lib.reader->page_impl(q, limit, {}, local, &slice.positions));
          slice.rows = std::move(part.at("rows"));
          more |= part.at("more").get<bool>();
        }
      }
      if (count) total += take(lib.reader->count(q, local)).at("count").get<std::int64_t>();
      if (!fields.empty()) {
        auto data = take(lib.reader->facets_impl(q, fields, facet_limit, local, single ? nullptr : &groups));
        if (single) result["facets"] = std::move(data.at("facets"));
      }
    }
    if (count) result["count"] = total;
    if (!single && !fields.empty()) result["facets"] = groups.finish(facet_limit, exec);
    if (!single && !totals) {
      result["rows"] = merge_rows(libs, q, slices, positions, limit, exec.stop);
      for (const auto& part : slices) more |= part.next < part.rows.size();
      if (more) result["next_cursor"] = encode({{"v", 3}, {"snapshot", identity}, {"positions", positions}});
    }
    if (exec.stop.stop_requested()) throw problem("am.cancelled", Errc::cancelled);
    return result;
  });
}
Result<std::vector<AssetName>> asset_names(library::Library& library, const std::vector<std::string>& ids) {
  return guarded<std::vector<AssetName>>([&] {
    std::vector<AssetName> names;
    auto* handle = library.database(library::DatabaseKind::index);
    if (!handle || ids.empty()) return names;
    auto index = db::Connection::borrow(handle);
    auto query = take(index.prepare(R"(
      SELECT a.asset_id,a.title,i.original_name,i.kind,
        (SELECT count(*) FROM input_objects o WHERE o.asset_id=a.asset_id AND o.volume_index<=0)
      FROM assets a LEFT JOIN input_objects i ON i.rowid=(
        SELECT rowid FROM input_objects o WHERE o.asset_id=a.asset_id AND o.volume_index<=0
        ORDER BY input_id,volume_index,object_id LIMIT 1)
      WHERE a.asset_id IN (SELECT value FROM json_each(?1)))"));
    take(query.bind(1, Json(ids).dump()));
    while (take(query.step()) == db::Step::row) {
      auto field = [&](int column) { return query.is_null(column) ? std::string{} : take(query.text(column)); };
      const auto kind = field(3);
      const auto count = query.integer(4);
      names.push_back({field(0), field(1), field(2), count, count == 1 && (kind == "archive" || kind == "file")});
    }
    return names;
  });
}
}  // namespace am::catalog::query
