#include <sqlite3.h>

#include <algorithm>
#include <map>
#include <set>

#include "am/foundation/uuid.hpp"
#include "am/services/model_axis.hpp"
#include "bulk_internal.hpp"

namespace am::metadata {
namespace bulk {
namespace {
using Catalog = catalog::Catalog;
using Kind = library::DatabaseKind;
// Borrowed connections belong to the catalog. Hold a connection mutex for
// a complete operation, never across calls to the repository or log.
struct Locked {
  sqlite3_mutex* mutex;
  db::Connection conn;
  Locked(Catalog& cat, Kind k) : Locked(cat.library().database(k)) {}
  explicit Locked(sqlite3* raw) : mutex(raw ? sqlite3_db_mutex(raw) : nullptr), conn(db::Connection::borrow(raw)) {
    if (!raw) fail("am.query.userdata_unavailable", Errc::incomplete);
    sqlite3_mutex_enter(mutex);
  }
  ~Locked() { sqlite3_mutex_leave(mutex); }
  Locked(const Locked&) = delete;
};
bool decision(db::Connection& db, const Json& a, const Json& c, const Json& b) {
  return scalar(db,
                "SELECT 1 FROM suggestion_decisions WHERE asset_id=? AND candidate_key=? AND basis_key=? AND "
                "scope='current_basis' AND decision='dismissed'",
                {a, c, b})
      .has_value();
}
Json parse(const Json& s) {
  if (!s.is_string() || !json::parse_strict(s.get_ref<const std::string&>())) return nullptr;
  auto j = Json::parse(s.get_ref<const std::string&>(), nullptr, false);
  return j.is_discarded() ? Json(nullptr) : j;
}
bool equal(const Json& a, const Json& b) { return nlohmann::json(a) == nlohmann::json(b); }
bool array_field(const std::string& f) { return f == "tags" || f == "categories" || f == "authors" || f == "links"; }
bool contains(const Json& list, const Json& v) {
  return std::any_of(list.begin(), list.end(), [&](const Json& x) { return equal(v, x); });
}
Json by_id(const Json& records, const Json& id, const char* key = "id") {
  for (const auto& x : records)
    if (x.at(key) == id) return x;
  return nullptr;
}
bool applied(const Json& m, const Json& target, const Json& v) {
  if (!target.is_object() || v.is_null()) return false;
  if (target.value("kind", "") == "custom" && v.is_object() && v.contains("value")) {
    auto old = by_id(m.value("custom_values", Json::array()), target.value("field_id", ""), "field_id");
    return !old.is_null() && equal(old.at("value"), v.at("value")) && old.value("unit", "") == v.value("unit", "");
  }
  if (target.value("kind", "") != "standard") return false;
  auto f = target.value("field", "");
  if (!m.contains(f)) return false;
  if (!array_field(f)) return equal(m.at(f), v);
  return v.is_array() && std::all_of(v.begin(), v.end(), [&](const Json& x) { return contains(m.at(f), x); });
}
void mark(Catalog& cat, const Json& s, bool remove) {
  const auto state =
      !remove && take(dismissed(cat, s.at("asset_id").get<std::string>(), s.at("candidate_key").get<std::string>(),
                                s.at("basis_key").get<std::string>()))
          ? "dismissed"
          : "open";
  Locked index(cat, Kind::index);
  if (remove) {
    auto q = statement(index.conn,
                       "DELETE FROM suggestions WHERE asset_id=? AND id=? AND candidate_key=? AND basis_key=? AND "
                       "value_json=? AND target_json=?",
                       {s.at("asset_id"), s.at("id"), s.at("candidate_key"), s.at("basis_key"), s.at("value_json"),
                        s.at("target_json")});
    take(q.step());
  } else {
    write(index.conn, "UPDATE suggestions SET state=? WHERE asset_id=? AND candidate_key=? AND basis_key=?",
          {state, s.at("asset_id"), s.at("candidate_key"), s.at("basis_key")});
  }
}
void dismiss(Catalog& cat, const Json& s, Json& r, const std::string& id, bool preview = false) {
  bool changed = false;
  {
    Locked u(cat, Kind::userdata);
    std::optional<db::Transaction> tx;
    if (!preview) tx.emplace(take(db::Transaction::begin(u.conn)));
    if (!decision(u.conn, s.at("asset_id"), s.at("candidate_key"), s.at("basis_key"))) {
      if (preview) {
        r["outcome"] = "changed";
        return;
      }
      write(u.conn,
            "INSERT INTO "
            "suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,value_json,candidate_key,basis_"
            "key,handler,handler_version,scope,decision,created_at) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,'current_basis','dismissed',strftime('%Y-%m-%dT%H:%M:%fZ','now'))",
            {id, s.at("asset_id"), s.at("owner_scope"), s.at("owner_id"), s.at("target_json"), s.at("value_json"),
             s.at("candidate_key"), s.at("basis_key"), s.at("handler"), s.at("handler_version")});
      changed = true;
    } else if (scalar(u.conn, "SELECT 1 FROM suggestion_decisions WHERE decision_id=?", {id}))
      r["outcome"] = "changed";
    if (preview) return;
    take(tx->commit());
  }
  if (changed) {
    r["outcome"] = "changed";
    auto log = edit_result(cat, "asset", s.at("asset_id").get<std::string>(), false);
    log["asset_id"] = s.at("asset_id");
    log_edit(cat, log, "suggestion.dismiss", id);
    for (auto& w : log["warnings"]) r["warnings"].push_back(w);
  }
  try {
    mark(cat, s, false);
  } catch (const Error&) {
    warn(r, "am.catalog.index_update_failed");
  }
}
bool valid_evidence(const Json& a, const Json& doc) {
  if (!a.is_array()) return false;
  for (const auto& e : a) {
    if (!e.is_object() || e.empty()) return false;
    for (const auto& [key, x] : e.items()) {
      if (!x.is_string()) return false;
      if (key == "note") continue;
      if (key == "sha256") {
        const auto& h = x.get_ref<const std::string&>();
        if (h.size() != 64 || h.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
        continue;
      }
      auto has = [&](const Json& owner, const char* list) {
        return owner.contains(list) && !by_id(owner.at(list), x).is_null();
      };
      if (key == "file_id" && (has(doc, "files") || has(doc, "historical_files"))) continue;
      if (key == "source_id" && doc.contains("origin") && has(doc.at("origin"), "sources")) continue;
      if ((key == "source_entry_id" || key == "input_object_id") && doc.contains("inputs") &&
          std::any_of(doc.at("inputs").begin(), doc.at("inputs").end(),
                      [&](const Json& in) { return has(in, key == "source_entry_id" ? "entries" : "objects"); }))
        continue;
      return false;
    }
  }
  return true;
}
Json make_claim(const Json& s, const Json& target, const Json& doc, const Json& value, bool custom, bool reject,
                const std::string& now) {
  auto basis = parse(s.at("basis"));
  static const std::set<std::string> methods{
      "user_input",       "file_metadata",         "document_extraction", "filename_inference", "directory_inference",
      "content_analysis", "geometric_measurement", "external_metadata",   "ai_inference",       "imported_metadata",
      "unknown"};
  std::string method = "unknown";
  if (basis.contains("method") && basis["method"].is_string() && methods.contains(basis["method"].get<std::string>()))
    method = basis["method"].get<std::string>();
  Json c = {{"id", Uuid::v4().to_string()},
            {"target", target},
            {"relation", reject ? "rejected" : "supports_selected"},
            {"method", method},
            {"created_at", now},
            {"handler", {{"id", s.at("handler")}, {"version", s.at("handler_version")}}}};
  if (!s.at("confidence").is_null()) c["confidence"] = s.at("confidence");
  if (basis.contains("evidence") && valid_evidence(basis["evidence"], doc)) c["evidence"] = basis["evidence"];
  if (reject) {
    c["review"] = {{"at", now}};
    c["value"] = custom ? value.at("value") : value;
    if (custom && value.contains("unit")) c["unit"] = value.at("unit");
  }
  return c;
}
bool same_claim(const Json& claims, const Json& proposal) {
  for (const auto& c : claims) {
    bool match = true;
    for (auto k : {"target", "relation", "handler", "method", "value", "unit"})
      if (c.contains(k) != proposal.contains(k) || (c.contains(k) && !equal(c.at(k), proposal.at(k)))) match = false;
    if (match) return true;
  }
  return false;
}
}  // namespace
Json select(Catalog& cat, const std::string& id) {
  auto items = [&] {
    Locked idx(cat, Kind::index);
    return rows(
        idx.conn,
        "SELECT "
        "json_object('id',id,'asset_id',asset_id,'owner_scope',owner_scope,'owner_id',owner_id,'target_json',"
        "target_json,'value_json',value_json,'handler',handler,'handler_version',handler_version,'basis',basis,'"
        "confidence',confidence,'content_key',content_key,'candidate_key',candidate_key,'basis_key',basis_key,'"
        "created_at',created_at) FROM suggestions WHERE asset_id=? "
        "AND CASE WHEN json_valid(target_json) THEN json_extract(target_json,'$.field_id') END IS NOT ? ORDER BY id",
        {id,model_axis::field_id});
  }();
  // Resolve state after releasing the index lock. An intervening dismissal
  // must also invalidate an earlier --all snapshot.
  for (auto& item : items)
    item["state"] =
        take(dismissed(cat, id, item.at("candidate_key").get<std::string>(), item.at("basis_key").get<std::string>()))
            ? "dismissed"
            : "open";
  return items;
}

namespace {
bool supported(const Json& s, const Json& target, const std::string& id) {
  static const std::set<std::string> fields{"tags",  "categories", "authors",     "links",
                                            "title", "license",    "description", "dates"};
  if (s.at("owner_scope") != "asset" || s.at("owner_id") != id || !target.is_object()) return false;
  if (target.value("field_id","") == model_axis::field_id) return false;
  return (target.value("kind", "") == "standard" && fields.contains(target.value("field", ""))) ||
         (target.value("kind", "") == "custom" && !target.value("field_id", "").empty());
}
std::string invalid_value(bool custom, bool merge, const Json& def, const Json& v) {
  if (custom && (def.is_null() || def.at("type").get<std::string>().starts_with("plugin:") ||
                 !contains(def.at("scopes"), "asset"))) return "am.suggestion.unsupported_target";
  if ((custom && !v.contains("value")) || v.is_null() || (merge && !v.is_array())) return "am.metadata.invalid_value";
  if (custom && (def.at("type") == "integer" || def.at("type") == "decimal") &&
      !def.value("dimension", "").empty() && def.at("dimension") != "dimensionless" && !v.contains("unit"))
    return "am.suggestion.unit_required";
  return {};
}

// Resolve each target once against a single optimistic snapshot. Conflicting
// scalar alternatives are excluded before staging the other fields.
void plan_changes(Catalog& cat, const Json& params, const Json& selected, Json& pending, Json& result,
                  const std::string& id, bool confirm, const Json& doc, const Json& m,
                  repository::ChangeRequest& change) {
  const bool reject = !confirm;
  pending["imported"] = Json::array();
  const auto defs = doc.value("field_definitions", Json::array());
  auto claims = m.value("claims", Json::array());
  std::string now;
  {
    Locked u(cat, Kind::userdata);
    now = scalar(u.conn, "SELECT strftime('%Y-%m-%dT%H:%M:%fZ','now')", {}).value();
  }
  std::map<std::string, std::vector<size_t>> groups;
  for (size_t i = 0; i < selected.size(); ++i) {
    auto& r = result[i];
    if (r.contains("message_id")) continue;
    const auto& s = selected[i];
    auto t = parse(s.at("target_json"));
    if (!supported(s, t, id)) {
      problem(r, "am.suggestion.unsupported_target");
      continue;
    }
    groups[nlohmann::json(t).dump()].push_back(i);
  }
  for (const auto& [key, indices] : groups) {
    auto target = Json::parse(key);
    bool custom = target.at("kind") == "custom";
    auto f = target.at(custom ? "field_id" : "field").get<std::string>();
    const bool merge = !custom && array_field(f);
    Json def = custom ? by_id(defs, f) : Json(nullptr);
    bool copy = custom && def.is_null();
    std::optional<Json> registered;
    if (custom) registered = take(lookup_definition(cat, f));
    if (copy) def = registered.value_or(Json(nullptr));
    std::vector<size_t> valid;
    Json value = merge ? m.value(f, Json::array()) : Json(nullptr);
    bool conflict = false;
    for (auto i : indices) {
      auto v = parse(selected[i].at("value_json"));
      if (auto reason = invalid_value(custom, merge, def, v); !reason.empty()) {
        problem(result[i], reason);
        continue;
      }
      if (confirm && merge) {
        for (const auto& x : v)
          if (!contains(value, x)) value.push_back(x);
      } else {
        if (confirm && !valid.empty() && !equal(v, value)) conflict = true;
        value = v;
      }
      valid.push_back(i);
    }
    if (conflict) {
      for (auto i : valid) problem(result[i], "am.repo.revision_conflict");
      continue;
    }
    if (valid.empty()) continue;
    if (copy) change.ops.emplace_back(repository::SetFieldDefinition{def});
    if (confirm && custom && !copy) {
      if (!registered)
        pending["imported"].push_back({{"definition", def}, {"indices", valid}});
      else if (def.at("schema_revision") != registered->at("schema_revision"))
        for (auto i : valid)
          warn(result[i], "metadata.definition_differs",
               {{"field_id", f},
                {"asset_revision", def.at("schema_revision")},
                {"library_revision", registered->at("schema_revision")}});
    }
    if (confirm) {
      if (params.value("drop_supporting_claims", false)) {
        const auto begin = change.ops.size();
        drop_support(change.ops, m, f, custom, custom ? value : Json{{"value", value}});
        // Removed support for the previous value cannot count as evidence for this one.
        for (auto k = begin; k < change.ops.size(); ++k) {
          const auto& removed = std::get<repository::RemoveClaim>(change.ops[k]).id;
          claims.erase(
              std::remove_if(claims.begin(), claims.end(), [&](const Json& c) { return c.at("id") == removed; }),
              claims.end());
        }
      }
      if (custom) {
        auto entry = Json{{"field_id", f}, {"value", value.at("value")}};
        if (value.contains("unit")) entry["unit"] = value.at("unit");
        change.ops.emplace_back(repository::SetCustomValue{f, entry});
      } else
        change.ops.emplace_back(repository::SetMetadata{"asset", f, value, true});
    }
    for (auto i : valid) {
      auto v = parse(selected[i].at("value_json"));
      auto c = make_claim(selected[i], target, doc, v, custom, reject, now);
      bool add = !same_claim(claims, c);
      if (add) {
        change.ops.emplace_back(repository::AddClaim{c});
        claims.push_back(c);
      }
      if (add || (confirm && !applied(m, target, v))) result[i]["outcome"] = "changed";
      if (confirm && f == "tags") tag_warnings(result[i], value);
    }
  }
}

repository::ChangeRequest plan_zip(Catalog& cat, const Json& params, const Json& selected, Json& pending, Json& result,
                                   const std::string& id, bool confirm, Json* values) {
  auto snap = take(cat.library().assets().snapshot({cat.library().config().library_id, id}, true));
  if (snap.in_trash()) fail("am.metadata.in_trash");
  if (snap.format_support() != repository::FormatSupport::supported) fail("am.repo.write_unsupported_version");
  const auto& doc = snap.manifest().known();
  const auto m = doc.at("asset").value("metadata", Json::object());
  repository::ChangeRequest change;
  change.ref = snap.ref();
  change.expected_rev = snap.revision();
  change.expected_manifest_sha256 = snap.base().manifest_sha256;
  change.op_id = pending.at("op_id").get<std::string>();
  plan_changes(cat, params, selected, pending, result, id, confirm, doc, m, change);
  if (values) *values = preview_values(doc, change);
  return change;
}
}  // namespace

void validate_selection(const Json& live, const Json& snapshot, const std::string& id) {
  auto current = by_id(live, snapshot.at("id"));
  if (current.is_null()) fail("am.suggestion.not_found", Errc::conflict);
  if (snapshot.at("asset_id") != id || !equal(current, snapshot)) fail("am.suggestion.changed", Errc::conflict);
}

bool project_suggestion(Json& state, const Request& r) {
  if (r.action == "dismiss") return false;
  const auto& s = r.args.at("snapshot");
  if (s.at("asset_id") != r.id) fail("am.suggestion.changed", Errc::conflict);
  if (r.action == "reject") return true;
  if (r.action != "confirm") fail("am.metadata.invalid_argument");
  const auto target = parse(s.at("target_json"));
  const auto value = parse(s.at("value_json"));
  auto& m = state["metadata"];
  if (target.at("kind") == "custom") {
    auto entry = value;
    entry["field_id"] = target.at("field_id");
    auto& list = m["custom_values"];
    auto pos = std::find_if(list.begin(), list.end(), [&](const auto& x) {
      return x.at("field_id") == entry.at("field_id");
    });
    if (pos == list.end()) list.push_back(entry);
    else *pos = entry;
  } else {
    auto field = target.at("field").get<std::string>();
    if (array_field(field)) {
      auto& list = m[field];
      if (list.is_null()) list = Json::array();
      for (const auto& item : value)
        if (!contains(list, item)) list.push_back(item);
    } else m[field] = value;
  }
  // A matching value may still need a supporting claim.
  return true;
}

bool stage_suggestion(Catalog& cat, const Request& r, const Json& doc, Json& state,
                      repository::ChangeRequest& change, Json& imports, Json& result) {
  Json pending, rows = Json::array({row(r.id)});
  auto& m = state.at("metadata");
  if (m.is_null()) m = Json::object();
  const auto start = change.ops.size();
  plan_changes(cat, {{"drop_supporting_claims", r.drop_supporting_claims}},
               Json::array({r.args.at("snapshot")}), pending, rows, r.id, r.action == "confirm", doc, m, change);
  const auto& item = rows.front();
  if (item.contains("message_id")) fail(item.at("message_id").get<std::string>(), Errc::conflict);
  for (const auto& w : item.at("warnings")) result["warnings"].push_back(w);
  for (const auto& entry : pending.at("imported")) imports.push_back(entry.at("definition"));
  for (size_t i = start; i < change.ops.size(); ++i) {
    if (auto* added = std::get_if<repository::AddClaim>(&change.ops[i])) m["claims"].push_back(added->claim);
    if (auto* removed = std::get_if<repository::RemoveClaim>(&change.ops[i])) {
      auto& claims = m.at("claims");
      claims.erase(std::remove_if(claims.begin(), claims.end(),
          [&](const Json& c) { return c.at("id") == removed->id; }), claims.end());
    }
  }
  project_suggestion(state, r);
  return item.at("outcome") == "changed";
}

void finish_suggestion(Catalog& cat, const Request& r) {
  const auto& snapshot = r.args.at("snapshot");
  if (r.action == "confirm") mark(cat, snapshot, true);
  else {
    auto result = row(r.id);
    dismiss(cat, snapshot, result, Uuid::v7().to_string());
  }
}

Json apply_selected(Catalog& cat, const Json& params, const Json& item, Json& pending,
                    const std::function<void()>& save, const std::function<void()>& committed,
                    std::uint64_t recovered, std::stop_token stop, unsigned cpu_slots, bool preview, Json* values) {
  const auto id = item.at("asset_id").get<std::string>();
  const auto& selected = item.at("selected");
  const auto action = params.at("action").get<std::string>();
  const bool reject = action == "suggestion.reject", confirm = action == "suggestion.confirm";
  Json result = Json::array();
  // A recovered commit can have already lost its index row. Finish the
  // local effects using the exact selection that was validated before commit.
  if (pending.contains("post_commit") || recovered) {
    result = pending.at("plan");
    if (recovered)
      for (auto& r : result)
        if (!r.contains("message_id")) r["revision"] = recovered;
  } else {
    auto live = select(cat, id);
    for (const auto& s : selected) {
      auto r = row(id);
      r["type"] = "suggestion";
      r["suggestion_id"] = s.at("id");
      auto current = by_id(live, s.at("id"));
      if (current.is_null() || !s.contains("asset_id"))
        problem(r, "am.suggestion.not_found");
      else if (!equal(current, s))
        problem(r, "am.suggestion.changed");
      result.push_back(r);
    }
    if (confirm || reject) {
      auto plan = guard<repository::ChangeRequest>(
          [&] { return plan_zip(cat, params, selected, pending, result, id, confirm, values); });
      auto failed = [&](const Error& error) {
        for (auto& r : result)
          if (!r.contains("message_id")) problem(r, error.message_id);
      };
      if (!plan)
        failed(plan.error());
      else if (!plan->ops.empty()) {
        pending["plan"] = result;
        // A checkpoint failure stops the job. It is never an asset-level failure.
        if (!preview) save();
        plan->stop = stop;
        plan->cpu_slots = cpu_slots;
        auto changed = apply_change(cat, *plan, preview);
        if (!changed && changed.error().code == Errc::cancelled && stop.stop_requested()) throw changed.error();
        if (!changed)
          failed(changed.error());
        else {
          if (!preview && !changed->change.no_op) {
            committed();
            auto log = edit_result(cat, "asset", id, false);
            log["asset_id"] = id;
            log_edit(cat, log, action, changed->change.op_id);
            for (auto& r : result)
              if (!r.contains("message_id"))
                for (auto& w : log["warnings"]) r["warnings"].push_back(w);
          }
          for (auto& r : result)
            if (!r.contains("message_id")) {
              r["revision"] = changed->change.revision;
              for (const auto& w : changed->warnings) warn(r, w.message_id);
              if (changed->change.verification.v3 == repository::CheckStatus::partial)
                warn(r, "metadata.validation_partial");
            }
        }
      }
    }
    pending["plan"] = result;
    if (!preview) {
      pending["post_commit"] = true;
      save();
    }
  }
  if (preview && confirm) return result;
  // As with single edits, register imported definitions only after a successful ZIP write.
  if (confirm && pending.contains("imported"))
    for (const auto& imported : pending.at("imported")) {
      auto first = imported.at("indices").front().get<size_t>();
      if (result.at(first).contains("message_id") || !result.at(first).contains("revision")) continue;
      auto added = register_definition(cat, imported.at("definition"));
      for (const auto& n : imported.at("indices")) {
        auto& r = result.at(n.get<size_t>());
        if (!added)
          warn(r, "metadata.definition_registration_failed", {{"cause", added.error().message_id}});
        else
          for (const auto& w : added->at("warnings")) r["warnings"].push_back(w);
      }
    }
  for (size_t i = 0; i < selected.size(); ++i) {
    auto& r = result[i];
    if (r.contains("message_id")) continue;
    try {
      if (confirm)
        mark(cat, selected[i], true);
      else
        dismiss(cat, selected[i], r, pending.at("decisions").at(i).get<std::string>(), preview);
    } catch (const Error& e) {
      if (confirm)
        warn(r, "am.catalog.index_update_failed");
      else
        problem(r, e.message_id);
    }
  }
  return result;
}
}  // namespace bulk
Result<bool> dismissed(catalog::Catalog& cat, const std::string& a, const std::string& c, const std::string& b) {
  return bulk::guard<bool>([&] {
    bulk::Locked user(cat, library::DatabaseKind::userdata);
    return bulk::decision(user.conn, a, c, b);
  });
}
Result<void> dismiss_suggestions(catalog::Catalog& cat, const std::string& id, const Json& snapshots) {
  return bulk::guard<void>([&]() -> Result<void> {
    const auto live = bulk::select(cat, id);
    for (const auto& s : snapshots) bulk::validate_selection(live, s, id);
    for (const auto& s : snapshots) bulk::finish_suggestion(cat, {"suggestion", "dismiss", id, {{"snapshot", s}}, {}, {}});
    return {};
  });
}

static Result<Json> list_suggestions(catalog::Catalog& cat, const std::string& id, bool editor,
                                     const repository::AssetSnapshot* current = nullptr) {
  using namespace bulk;
  return guard<Json>([&] {
    std::optional<repository::AssetSnapshot> owned;
    if (!current) {
      owned.emplace(take(cat.library().assets().snapshot({cat.library().config().library_id, id}, true)));
      current = &*owned;
    }
    const auto& doc = current->manifest().known();
    auto items = select(cat, id);
    for (auto& s : items) {
      if (editor) {
        if (s.at("state") != "open") continue;
        const auto snapshot = s;
        const auto t = parse(s.at("target_json"));
        s["snapshot"] = snapshot;
        s["problem"] = "am.suggestion.unsupported_target";
        if (supported(s, t, id)) {
          bool custom = t.at("kind") == "custom";
          Json def;
          if (custom) {
            auto field = t.at("field_id").get<std::string>();
            def = by_id(doc.value("field_definitions", Json::array()), field);
            if (def.is_null()) def = take(lookup_definition(cat, field)).value_or(Json(nullptr));
          }
          s["problem"] = invalid_value(custom, !custom && array_field(t.value("field", "")), def,
                                       parse(s.at("value_json")));
        }
      }
      s["target"] = parse(s.at("target_json"));
      s["value"] = parse(s.at("value_json"));
      const Json* owner = nullptr;
      const auto& scope = s.at("owner_scope");
      if (scope == "asset" && s.at("owner_id") == id) owner = &doc.at("asset");
      if (scope == "group" || scope == "file") {
        auto key = scope == "group" ? "groups" : "files";
        if (doc.contains(key))
          for (const auto& o : doc.at(key))
            if (o.at("id") == s.at("owner_id")) {
              owner = &o;
              break;
            }
      }
      s["applied"] =
          owner && owner->contains("metadata") && applied(owner->at("metadata"), s.at("target"), s.at("value"));
      s.erase("target_json");
      s.erase("value_json");
    }
    return Json{{"format", "am-suggestions"},
                {"version", 1},
                {"library_id", cat.library().config().library_id},
                {"asset_id", id},
                {"items", items}};
  });
}
Result<Json> suggestions(catalog::Catalog& cat, const std::string& id) {
  return list_suggestions(cat, id, false);
}
Result<Json> draft_suggestions(catalog::Catalog& cat, const std::string& id) {
  return list_suggestions(cat, id, true);
}
Result<Json> draft_suggestions(catalog::Catalog& cat, const repository::AssetSnapshot& snapshot) {
  if (cat.library().config().library_id != snapshot.ref().library_id)
    return Error::make(Errc::conflict, "Library changed").id("am.conflict");
  return list_suggestions(cat, snapshot.ref().asset_id, true, &snapshot);
}
}  // namespace am::metadata
