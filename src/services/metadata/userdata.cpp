#include <sqlite3.h>

#include <jsoncons/json.hpp>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <utility>

#include "am/domain/manifest/codec.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/catalog/query.hpp"
#include "am/services/model_axis.hpp"
#include "result.hpp"
#include "userdata_internal.hpp"

namespace am::metadata::userdata {
[[noreturn]] void fail(std::string id, Errc code) {
  throw Error::make(code, "Metadata operation failed").id(std::move(id));
}
db::Statement statement(db::Connection& db, std::string_view sql, const Params& params) {
  auto q = take(db.prepare(sql));
  int i = 0;
  for (const auto& p : params) {
    ++i;
    if (p.is_null())
      take(q.bind_null(i));
    else if (p.is_string())
      take(q.bind(i, p.get_ref<const std::string&>()));
    else if (p.is_number_integer())
      take(q.bind(i, p.get<std::int64_t>()));
    else
      fail("am.metadata.invalid_value");
  }
  return q;
}
std::optional<std::string> scalar(db::Connection& db, std::string_view sql, const Params& params) {
  auto q = statement(db, sql, params);
  if (take(q.step()) == db::Step::done || q.is_null(0)) return {};
  return take(q.text(0));
}
bool write(db::Connection& db, std::string_view sql, const Params& params) {
  auto q = statement(db, sql, params);
  take(q.step());
  return scalar(db, "SELECT changes()", {}).value() != "0";
}
Json rows(db::Connection& db, std::string_view sql, const Params& params) {
  auto q = statement(db, sql, params);
  auto out = Json::array();
  while (take(q.step()) == db::Step::row) out.push_back(Json::parse(take(q.text(0))));
  return out;
}
const Json& required(const Json& args, std::string_view key) {
  auto it = args.find(std::string(key));
  if (it == args.end()) fail("am.metadata.invalid_value");
  return *it;
}
std::string required_text(const Json& args, std::string_view key) {
  const auto& v = required(args, key);
  if (!v.is_string() || v.get_ref<const std::string&>().empty()) fail("am.metadata.invalid_value");
  return v.get<std::string>();
}
namespace {
// Unknown plugin defaults and constraints may contain numbers beyond the
// generic editor's DOM. Listing and type checks use the mirrored SQL header.
const std::string definition_select =
    "SELECT CASE WHEN type GLOB 'plugin:*' THEN json_object('id',field_id,'schema_revision',schema_revision,"
    "'name',name,'type',type,'scopes',json(scopes)) ELSE definition_json END FROM field_defs";
void require_editable_definition(const Json& d) {
  auto type = d.find("type");
  if (type != d.end() && type->is_string() && type->get_ref<const std::string&>().starts_with("plugin:"))
    fail("am.metadata.unsupported_type", Errc::unsupported);
}
void validate_definition(const Json& d) {
  static const auto validator = [] {
    std::string text;
    for (const auto part : manifest::published_schema_parts()) text += part;
    auto original = jsoncons::json::parse(text);
    jsoncons::json schema;
    schema["$schema"] = original.at("$schema");
    schema["$defs"] = original.at("$defs");
    schema["$ref"] = "#/$defs/fieldDefinition";
    return jsoncons::jsonschema::make_json_schema(schema);
  }();
  if (!validator.is_valid(jsoncons::json::parse(d.dump()))) fail("am.metadata.invalid_definition");
}
std::optional<Json> read_definition(db::Connection& db, std::string_view id) {
  if (id == model_axis::field_id) return {};
  auto text = scalar(db, definition_select + " WHERE field_id=?", {std::string(id)});
  return text ? std::optional<Json>(Json::parse(*text)) : std::nullopt;
}
}  // namespace
bool Editor::field(bool imported) {
  if (req.action == "list") {
    items = rows(db, definition_select + " WHERE field_id<>? ORDER BY name,field_id",{model_axis::field_id});
    return false;
  }
  if (id == model_axis::field_id) fail("am.metadata.invalid_definition");
  if (req.action == "undefine") {
    if (id.starts_with("plugin:")) fail("am.metadata.unsupported_type", Errc::unsupported);
    auto old = read_definition(db, id);
    if (!old) return false;
    require_editable_definition(*old);
    return write(db, "DELETE FROM field_defs WHERE field_id=?", {id});
  }
  Json definition = required(req.args, "value");
  if (!definition.is_object()) fail("am.metadata.invalid_definition");
  require_editable_definition(definition);
  if (imported) {
    id = required_text(definition, "id");
    if (id == model_axis::field_id) fail("am.metadata.invalid_definition");
    if (read_definition(db, id)) return false;
  } else if (req.action == "define") {
    if (!id.empty() || definition.contains("id") || definition.contains("schema_revision"))
      fail("am.metadata.invalid_definition");
    id = "user:" + Uuid::v4().to_string();
    definition["id"] = id;
    definition["schema_revision"] = 1;
  } else if (req.action == "update") {
    auto old = read_definition(db, id);
    if (!old) fail("am.metadata.value_not_found", Errc::not_found);
    require_editable_definition(*old);
    if ((definition.contains("id") && definition["id"] != id) ||
        (definition.contains("schema_revision") && definition["schema_revision"] != old->at("schema_revision")))
      fail("am.metadata.invalid_definition");
    definition["id"] = id;
    definition["schema_revision"] = old->at("schema_revision");
    if (nlohmann::json(definition) == nlohmann::json(*old)) return false;
    const auto rev = definition["schema_revision"].get<std::int64_t>();
    if (rev == INT64_MAX) fail("am.metadata.invalid_definition");
    definition["schema_revision"] = rev + 1;
  } else
    fail("am.metadata.invalid_value");
  validate_definition(definition);
  const auto& revision = definition.at("schema_revision");
  if (revision.is_number_unsigned() && revision.get<std::uint64_t>() > INT64_MAX)
    fail("am.metadata.invalid_definition");
  const auto value = [&](const char* name) { return definition.value(name, Json(nullptr)); };
  write(db,
        "INSERT INTO field_defs(field_id,schema_revision,name,type,scopes,dimension,unit,options_json,"
        "definition_json,created_at,updated_at) VALUES(?,?,?,?,?,?,?,?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
        "strftime('%Y-%m-%dT%H:%M:%fZ','now')) ON CONFLICT(field_id) DO UPDATE SET "
        "schema_revision=excluded.schema_revision,name=excluded.name,type=excluded.type,scopes=excluded.scopes,"
        "dimension=excluded.dimension,unit=excluded.unit,options_json=excluded.options_json,"
        "definition_json=excluded.definition_json,updated_at=excluded.updated_at",
        {id, definition.at("schema_revision"), definition.at("name"), definition.at("type"),
         definition.at("scopes").dump(), value("dimension"), value("unit"),
         definition.contains("options") ? Json(definition["options"].dump()) : Json(nullptr), definition.dump()});
  return true;
}
bool Editor::saved_search() {
  if (req.action == "list") {
    auto searches = statement(db, "SELECT search_id,name,query_json FROM saved_searches ORDER BY name,search_id", {});
    items = Json::array();
    while (take(searches.step()) == db::Step::row) {
      // A damaged row must not prevent listing or managing the other searches.
      auto parsed = Json::parse(take(searches.text(2)), nullptr, false);
      items.push_back({{"id", take(searches.text(0))}, {"name", take(searches.text(1))},
                       {"query", parsed.is_discarded() ? Json(nullptr) : std::move(parsed)}});
    }
    return false;
  }
  std::string query;
  if (req.action == "add" || req.action == "set") {
    const auto& supplied = required(req.args, "value");
    auto n = take(catalog::query::normalize(nlohmann::json(supplied)));
    query = n.dump();
  }
  if (req.action == "add") {
    if (!id.empty()) fail("am.metadata.invalid_value");
    id = Uuid::v7().to_string();
    return write(db,
                 "INSERT INTO saved_searches(search_id,name,query_json,created_at,updated_at) "
                 "VALUES(?,?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now'),strftime('%Y-%m-%dT%H:%M:%fZ','now'))",
                 {id, required_text(req.args, "name"), query});
  }
  auto stored = scalar(db, "SELECT query_json FROM saved_searches WHERE search_id=?", {id});
  if (!stored) fail("am.metadata.value_not_found", Errc::not_found);
  if (req.action == "rename")
    return write(db,
                 "UPDATE saved_searches SET name=?1,updated_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') "
                 "WHERE search_id=?2 AND name<>?1",
                 {required_text(req.args, "name"), id});
  if (req.action == "set") {
    // Earlier clients may have stored an equivalent query without optional defaults.
    auto previous = nlohmann::json::parse(*stored, nullptr, false);
    if (previous.is_discarded()) fail("am.query.invalid_value");
    auto normalized = take(catalog::query::normalize(previous));
    if (normalized.dump() == query) return false;
    return write(db,
                 "UPDATE saved_searches SET query_json=?1,updated_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') "
                 "WHERE search_id=?2 AND query_json<>?1",
                 {query, id});
  }
  if (req.action == "remove") return write(db, "DELETE FROM saved_searches WHERE search_id=?", {id});
  fail("am.metadata.invalid_value");
}
}  // namespace am::metadata::userdata

namespace am::metadata {
namespace {
// A Library owns one serialized userdata connection. SQLite locks individual
// calls on it, but another caller must not join an editor's transaction between
// statements. Use the connection's own recursive mutex, shared across services.
class UserdataLock {
 public:
  explicit UserdataLock(sqlite3* raw) {
    if (!raw) userdata::fail("am.query.userdata_unavailable", Errc::incomplete);
    mutex_ = sqlite3_db_mutex(raw);
    sqlite3_mutex_enter(mutex_);
  }
  UserdataLock(const UserdataLock&) = delete;
  UserdataLock& operator=(const UserdataLock&) = delete;
  void release() {
    if (mutex_) sqlite3_mutex_leave(std::exchange(mutex_, nullptr));
  }
  ~UserdataLock() { release(); }

 private:
  sqlite3_mutex* mutex_ = nullptr;
};

template <class T, class F>
Result<T> guarded(F f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception&) {
    return Error::make(Errc::invalid_argument, "Invalid metadata").id("am.metadata.invalid_value");
  }
}
Result<Json> edit(catalog::Catalog& cat, const Request& r, bool imported) {
  return guarded<Json>([&] {
    using namespace userdata;
    if (r.expected_rev || r.expected_manifest_sha256 || !r.args.is_object()) fail("am.metadata.invalid_value");
    auto* raw = cat.library().database(library::DatabaseKind::userdata);
    UserdataLock lock(raw);
    auto db = db::Connection::borrow(raw);
    const bool list = r.action == "list" || r.action == "dict-list" || r.action == "tree-list";
    std::string op;
    std::optional<db::Transaction> tx;
    if (!list) {
      if (cat.library().mode() != library::Mode::read_write) fail("am.library.storage_read_only", Errc::read_only);
      op = Uuid::v7().to_string();
      tx.emplace(take(db::Transaction::begin(db)));
    }
    Editor e{db, r, r.id};
    std::string kind = r.group;
    bool changed = false;
    if (r.group == "collection")
      changed = e.collection();
    else if (r.group == "tag")
      changed = e.tag();
    else if (r.group == "category")
      changed = e.category();
    else if (r.group == "field")
      changed = e.field(imported);
    else if (r.group == "saved-search") {
      changed = e.saved_search();
      kind = "saved_search";
    } else
      fail("am.metadata.invalid_value");
    auto result = edit_result(cat, kind, e.id, !changed);
    result["warnings"] = std::move(e.warnings);
    if (!e.items.is_null()) result["items"] = std::move(e.items);
    if (tx) take(tx->commit());
    lock.release();
    for (const auto& warning : result.at("warnings")) {
      if (warning.at("message_id") != "metadata.tag_keys_merged") continue;
      db::LogEntry entry;
      entry.code = "metadata.tag_keys_merged";
      entry.message = "Tag dictionary entries merged";
      entry.level = "warn";
      entry.detail_json = warning.at("args").dump();
      if (auto logged = cat.operation_log().append(entry); !logged)
        warn(result, "metadata.op_log_failed", {{"cause", logged.error().message_id}});
      break;
    }
    if (changed) log_edit(cat, result, kind + "." + r.action, op);
    return result;
  });
}
}  // namespace
Result<Json> edit_userdata(catalog::Catalog& cat, const Request& r) { return edit(cat, r, false); }
Result<std::optional<Json>> lookup_definition(catalog::Catalog& cat, std::string_view id) {
  return guarded<std::optional<Json>>([&] {
    auto* raw = cat.library().database(library::DatabaseKind::userdata);
    UserdataLock lock(raw);
    auto db = db::Connection::borrow(raw);
    return userdata::read_definition(db, id);
  });
}
Result<Json> register_definition(catalog::Catalog& cat, const Json& definition) {
  Request r;
  r.group = "field";
  r.action = "register";
  r.args["value"] = definition;
  return edit(cat, r, true);
}
}  // namespace am::metadata
