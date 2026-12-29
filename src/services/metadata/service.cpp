#include "am/services/metadata/service.hpp"
#include "am/services/model_axis.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>

#include "am/foundation/uuid.hpp"
#include "bulk_internal.hpp"
#include "userdata.hpp"
#include "am/foundation/tag_key.hpp"

namespace am::metadata {
namespace {
// hypothesis: covers bursts of independent edits within one owner process; re-measure in T-085.
constexpr unsigned kMaxElementRetries = 8;

template <class T>
T take(Result<T> result) {
  if (!result) throw result.error();
  return std::move(result).value();
}

Error invalid(std::string description) {
  return Error::make(Errc::invalid_argument, std::move(description))
      .in("services.metadata")
      .id("am.metadata.invalid_argument");
}

bool is_asset_edit(const Request& request) {
  if (request.group == "source") return request.action != "list";
  if (request.group == "cover") return request.action == "set";
  if (request.group == "meta") return true;
  if (request.group == "field")
    return request.action == "set" || request.action == "clear" || request.action == "propagate";
  if (request.group != "tag" && request.group != "category") return false;
  return request.action == "add" || request.action == "remove" || request.action == "replace" ||
         (request.group == "tag" && request.action == "rename");
}

std::string field_name(const Request& request) {
  if (request.group == "source") return "sources";
  if (request.group == "cover") return "primary_id";
  if (request.group == "tag") return "tags";
  if (request.group == "category") return "categories";
  const auto name = request.args.at("field").get<std::string>();
  if (name == model_axis::field_id) throw invalid("Reserved model field");
  if (request.group == "meta") {
    static const std::set<std::string> standard{"title", "description", "authors", "license", "links", "dates"};
    if (!standard.contains(name)) throw invalid("Unknown standard field");
  }
  if (name.empty()) throw invalid("Missing field identifier");
  return name;
}

const Json& member(const Json& object, std::string_view name) {
  static const Json missing;
  const auto i = object.find(name);
  return i == object.end() ? missing : *i;
}

const Json* find_id(const Json& rows, std::string_view key, std::string_view id) {
  for (const auto& row : rows) {
    const auto& value = member(row, key);
    if (value.is_string() && value.get_ref<const std::string&>() == id) return &row;
  }
  return nullptr;
}

repository::EditSource source_edit(const Request& r) {
  using Action = repository::EditSource::Action;
  if (!r.args.is_object() || r.drop_supporting_claims) throw invalid("Invalid source action");
  auto action = r.action == "add" ? Action::add : r.action == "set" ? Action::set :
                r.action == "remove" ? Action::remove : r.action == "confirm" ? Action::confirm :
                throw invalid("Unknown source action");
  repository::EditSource edit{action, {}};
  for (const auto& [key, value] : r.args.items()) {
    const auto& text = value.get_ref<const std::string&>();
    if (key == "source_id") edit.source_id = text;
    else if (key == "kind") edit.kind = text;
    else if (key == "name") edit.name = text;
    else if (key == "url") edit.url = text;
    else throw invalid("Unknown source field");
  }
  if (action == Action::add && !r.args.contains("source_id")) edit.source_id = Uuid::v4().to_string();
  return edit;
}

void current_value(Json& out, const repository::AssetSnapshot& snapshot, const Request& request,
                   const std::string& field) {
  out = {{"revision", snapshot.revision()}, {"manifest_sha256", snapshot.base().manifest_sha256}};
  const auto& metadata = member(snapshot.manifest().known().at("asset"), "metadata");
  if (request.group == "source") {
    const auto& rows = member(member(snapshot.manifest().known(), "origin"), "sources");
    if (const auto* row = find_id(rows, "id", request.args.value("source_id", ""))) out["value"] = *row;
  } else if (request.group == "cover") {
    const auto& previews = member(snapshot.manifest().known(), "previews");
    if (const auto* item = find_id(member(previews, "items"), "id", previews.is_object() ? previews.value("primary_id", "") : ""))
      out["value"] = item->at("file_id");
  } else if (request.group == "field") {
    if (const auto* value = find_id(member(metadata, "custom_values"), "field_id", field))
      out["value"] = value->at("value");
  } else if (metadata.contains(field)) {
    out["value"] = metadata.at(field);
  }
}

Json list_item(const Json& input, bool category) {
  if (!category) {
    if (!input.is_string()) throw invalid("A tag must be a string");
    return input;
  }
  if (!input.is_array() || input.empty() || std::any_of(input.begin(), input.end(), [](const Json& part) {
        return !part.is_string() || part.get_ref<const std::string&>().empty();
      }))
    throw invalid("A category path requires nonempty string segments");
  return {{"path", input}};
}

repository::SetMetadata list_edit(const Request& request, const Json& metadata, const std::string& field, Json& result,
                                  std::optional<Error>& precondition_error) {
  const bool category = request.group == "category";
  const auto& value = request.args.at("value");
  const bool by_key = !category && request.args.value("by_key", false);
  Json list = metadata.contains(field) ? metadata.at(field) : Json::array();
  if (category && request.action == "replace" && request.args.contains("branch_to")) {
    const auto& target = request.args.at("branch_to");
    list_item(value, true);
    list_item(target, true);
    auto under = [&](const Json& path) {
      return path.size() >= value.size() && std::equal(value.begin(), value.end(), path.begin());
    };
    if (under(target)) throw invalid("Cannot move a branch inside itself");
    bool matched = false;
    std::set<std::string> seen;
    Json moved = Json::array();
    for (auto& item : list) {
      auto& path = item.at("path");
      if (under(path)) {
        matched = true;
        Json next = target;
        for (auto i = value.size(); i < path.size(); ++i) next.push_back(path[i]);
        path = std::move(next);
      }
      if (seen.insert(path.dump()).second) moved.push_back(std::move(item));
    }
    if (!matched) throw Error::make(Errc::not_found, "Branch not present").id("am.metadata.value_not_found");
    list = std::move(moved);
  } else if (request.action == "replace" && !request.args.contains("to")) {
    if (!value.is_array()) throw invalid("List replacement requires an array");
    list = Json::array();
    std::set<std::string> unique;
    for (const auto& item : value) {
      auto entry = list_item(item, category);
      if (!unique.insert(entry.dump()).second)
        throw Error::make(Errc::invalid_argument, "Duplicate list element").id("am.metadata.duplicate_value");
      list.push_back(std::move(entry));
    }
  } else {
    auto entry = list_item(value, category);
    auto key = [](const Json& item) { return take(unicode::tag_search_key(item.get_ref<const std::string&>())); };
    const auto source = by_key ? key(entry) : std::string{};
    auto matches = [&](const Json& item) { return by_key ? key(item) == source : item == entry; };
    auto found = std::find_if(list.begin(), list.end(), matches);
    if (request.action == "add") {
      if (found == list.end()) list.push_back(std::move(entry));
    } else if (request.action == "remove") {
      // A mixed selection may lack the tag; only a selection frozen from its owners requires it.
      if (by_key && found == list.end() && request.args.value("require_value", false))
        throw Error::make(Errc::not_found, "Tag not present").id("am.metadata.value_not_found");
      list.erase(std::remove_if(list.begin(), list.end(), matches), list.end());
    } else {
      const auto next = list_item(request.args.at("to"), category);
      if (found == list.end()) {
        // Submit the unchanged field so change() can diagnose a concurrent rename first.
        precondition_error = Error::make(Errc::not_found, "Tag not present").id("am.metadata.value_not_found");
      } else if (by_key) {
        // Emit once at the first source position, even if a destination
        // spelling preceded it. Preserve the order of all unrelated tags.
        const auto destination = key(next);
        auto replaced = Json::array();
        bool emitted = false, merged = false;
        for (const auto& item : list) {
          const auto k = key(item);
          if (k == source && !emitted) {
            replaced.push_back(next);
            emitted = true;
          } else if (k == source || k == destination) {
            merged = true;
          } else {
            replaced.push_back(item);
          }
        }
        if (merged) warn(result, "metadata.tag_merged", {{"from", entry}, {"to", next}});
        list = std::move(replaced);
      } else if (entry != next) {
        if (std::find(list.begin(), list.end(), next) != list.end()) {
          list.erase(found);
          if (!category) warn(result, "metadata.tag_merged", {{"from", entry}, {"to", next}});
        } else {
          *found = next;
        }
      }
    }
  }
  if (!category) tag_warnings(result, list);
  // Preserve an existing empty array (it may be the target of a claim).
  const auto& previous = member(metadata, field);
  if (list.empty() && !(previous.is_array() && previous.empty())) return {"asset", field, std::nullopt, true};
  return {"asset", field, std::optional<Json>(std::in_place, std::move(list)), true};
}

struct FieldEdit {
  std::vector<repository::ChangeOperation> ops;
  std::optional<Json> imported_definition;
};

FieldEdit custom_edit(const Request& request, const std::string& field, const Json& document,
                      const std::optional<Json>& registered, Json& result) {
  FieldEdit edit;
  const auto* local = find_id(member(document, "field_definitions"), "id", field);
  if (!local && !registered)
    throw Error::make(Errc::not_found, "Unknown field definition").id("am.metadata.value_not_found");
  const Json& definition = local ? *local : *registered;
  if (definition.at("type").get_ref<const std::string&>().starts_with("plugin:"))
    throw Error::make(Errc::unsupported, "Plugin field requires its editor").id("am.metadata.unsupported_type");
  const auto& scopes = definition.at("scopes");
  if (std::find(scopes.begin(), scopes.end(), "asset") == scopes.end())
    throw invalid("Field does not support asset values");
  if (local && !registered) edit.imported_definition = *local;
  if (local && registered && local->at("schema_revision") != registered->at("schema_revision"))
    warn(result, "metadata.definition_differs",
         {{"field_id", field},
          {"asset_revision", local->at("schema_revision")},
          {"library_revision", registered->at("schema_revision")}});
  std::optional<Json> value;
  if (request.action == "set") {
    if (!local) edit.ops.emplace_back(repository::SetFieldDefinition{definition});
    value = Json{{"field_id", field}, {"value", request.args.at("value")}};
    if (request.args.contains("unit")) (*value)["unit"] = request.args.at("unit");
  }
  edit.ops.emplace_back(repository::SetCustomValue{field, std::move(value)});
  return edit;
}

template <class F>
Result<Json> guarded(F fn) {
  try {
    return fn();
  } catch (const Error& e) {
    return e;
  } catch (const Json::exception& e) {
    return invalid(e.what());
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Metadata allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception& e) {
    return Error::make(Errc::internal, e.what()).in("services.metadata").id("am.catalog.error");
  }
}
}  // namespace

std::vector<repository::ChangeOperation> source_operations(const Json& args, const Json& doc) {
  using Action = repository::EditSource::Action;
  if (args.size() != 2 || member(args, "field") != "sources") throw invalid("Expected one source operation");
  const auto* key = args.contains("add") ? "add" : args.contains("remove") ? "remove" : "confirm";
  const auto& triple = args.at(key);
  if (triple.contains("source_id")) throw invalid("Bulk sources are matched by kind, name and URL");
  auto item = source_edit({"source", "add", {}, triple, {}, {}});
  Json normalized = Json::object();
  take(repository::project_source(normalized, item));
  if (args.contains("add")) return {std::move(item)};
  const auto& wanted = normalized.at("origin").at("sources").front();
  const auto name = take(unicode::tag_search_key(wanted.value("name", "")));
  const auto action = args.contains("remove") ? Action::remove : Action::confirm;
  std::vector<repository::ChangeOperation> edits;
  for (const auto& row : member(member(doc, "origin"), "sources")) {
    if (action == Action::confirm && !repository::unconfirmed_source(row)) continue;
    if (row.at("kind") == wanted.at("kind") && member(row, "url") == member(wanted, "url") &&
        take(unicode::tag_search_key(row.value("name", ""))) == name)
      edits.emplace_back(repository::EditSource{action, row.at("id").get<std::string>()});
  }
  return edits;
}

void drop_support(std::vector<repository::ChangeOperation>& ops, const Json& metadata, const std::string& field,
                  bool custom, const Json& args) {
  if (!custom && (field == "tags" || field == "categories" || field == "links")) return;
  const auto& next = member(args, "value");
  if (custom) {
    const auto* current = find_id(member(metadata, "custom_values"), "field_id", field);
    if (!current || (nlohmann::json(current->at("value")) == nlohmann::json(next) &&
                     member(*current, "unit") == member(args, "unit")))
      return;
  } else if (nlohmann::json(member(metadata, field)) == nlohmann::json(next))
    return;
  for (const auto& c : member(metadata, "claims")) {
    if (c.at("relation") != "supports_selected") continue;
    const auto& t = c.at("target");
    if (custom ? member(t, "field_id") != field : member(t, "field") != field) continue;
    if (t.at("kind") == "standard_item") {
      const auto id = t.at("item_id").get<std::string>();
      auto a = find_id(member(metadata, "authors"), "id", id);
      auto b = find_id(next, "id", id);
      if (a && b && nlohmann::json(*a) == nlohmann::json(*b)) continue;
    }
    ops.emplace_back(repository::RemoveClaim{c.at("id").get<std::string>()});
  }
}

Result<Json> Service::execute(const Request& request, Json* current) {
  if (is_asset_edit(request)) return edit(request, std::nullopt, current);
  return guarded([&]() -> Result<Json> {
    if (current) *current = nullptr;
    if (request.expected_rev || request.expected_manifest_sha256) return invalid("Revision applies only to an asset");
    if (request.group == "source" && request.action == "list") {
      auto& library = catalog_.library();
      const auto& library_id = library.config().library_id;
      auto snap = take(library.assets().snapshot({library_id, request.id}, true));
      Json rows = Json::array();
      for (const auto& item : member(member(snap.manifest().known(), "origin"), "sources")) {
        Json row{{"source_id",item.at("id")},{"kind",item.at("kind")}};
        for (auto field : {"name","url","published_at","retrieved_at"}) row[field] = member(item, field);
        row["unconfirmed"] = repository::unconfirmed_source(item);
        rows.push_back(std::move(row));
      }
      return Json{{"format","am-asset-sources"},{"version",1},{"library_id",library_id},
                  {"asset_id",request.id},{"revision",snap.revision()},{"sources",std::move(rows)}};
    }
    return edit_userdata(catalog_, request);
  });
}

Result<Json> Service::edit_snapshot(const Request& request, repository::AssetSnapshot snapshot, Json* current) {
  return edit(request, std::move(snapshot), current);
}

Result<Json> Service::edit(const Request& request, std::optional<repository::AssetSnapshot> first, Json* current) {
  return run_edit(catalog_, request, std::move(first), current, false);
}

Result<Json> run_edit(catalog::Catalog& catalog_, const Request& request,
                      std::optional<repository::AssetSnapshot> first, Json* current, bool preview) {
  return guarded([&]() -> Result<Json> {
    if (current) *current = nullptr;
    if (!request.args.is_object() || !is_asset_edit(request)) return invalid("Expected asset edit");
    if (request.expected_manifest_sha256 && !request.expected_rev) return invalid("Manifest hash requires a revision");
    if (request.expected_manifest_sha256) {
      const auto& sha = *request.expected_manifest_sha256;
      if (sha.size() != 64 || sha.find_first_not_of("0123456789abcdef") != std::string::npos)
        return invalid("Expected lowercase SHA-256");
    }
    const auto& group = request.group;
    const bool source_set = group == "meta" && request.action == "set" && member(request.args,"field") == "sources";
    if (source_set && request.drop_supporting_claims) return invalid("Cannot discard source claims");
    const auto field = source_set ? "sources" : field_name(request);
    if ((group == "meta" || group == "field") && request.action != "set" && request.action != "clear" &&
        !(group == "field" && request.action == "propagate"))
      return invalid("Unknown field action");
    auto& library = catalog_.library();
    if (!preview && library.mode() != library::Mode::read_write)
      return Error::make(Errc::read_only, "Library is read-only").id("am.library.storage_read_only");
    repository::AssetRef ref{library.config().library_id, request.id};
    if (first && first->ref() != ref) return invalid("Snapshot identity mismatch");
    const bool retry = group != "source" && !request.expected_rev &&
                       (request.action == "add" || request.action == "remove");
    const auto op_id = request.op_id.value_or(Uuid::v4().to_string());
    for (unsigned attempt = 0;; ++attempt) {
      auto snapshot = first ? std::move(*first) : take(library.assets().snapshot(ref, true));
      first.reset();
      if (snapshot.in_trash())
        return Error::make(Errc::conflict, "Restore the asset before editing").id("am.metadata.in_trash");
      if (snapshot.format_support() != repository::FormatSupport::supported)
        return Error::make(Errc::unsupported, "Asset format is read-only").id("am.repo.write_unsupported_version");
      if (request.expected_rev && *request.expected_rev > snapshot.revision()) {
        if (current) current_value(*current, snapshot, request, field);
        return Error::make(Errc::conflict, "Expected revision is newer than snapshot")
            .id("am.repo.revision_conflict")
            .allow(ErrorAction::decide);
      }
      const auto& doc = snapshot.manifest().known();
      const auto& metadata = member(doc.at("asset"), "metadata");
      if (group == "field" && request.args.value("require_value", false)) {
        bool present = request.action == "propagate" ? find_id(member(doc, "field_definitions"), "id", field) != nullptr
            : find_id(member(metadata, "custom_values"), "field_id", field) != nullptr;
        if (!present) return Error::make(Errc::not_found, "Field no longer present").id("am.metadata.value_not_found");
      }
      auto result = edit_result(catalog_, "asset", request.id, false);
      FieldEdit edit;
      std::optional<Json> item_result;
      std::optional<Error> precondition_error;
      if (source_set) {
        edit.ops = source_operations(request.args, doc);
      } else if (group == "source") {
        edit.ops.emplace_back(source_edit(request));
      } else if (group == "cover") {
        edit.ops.emplace_back(repository::SetMetadata{"previews", field, std::make_optional(request.args.at("value")), true});
      } else if (group == "field" && request.action == "propagate") {
        const auto& definition = request.args.at("definition");
        if (definition.at("id") != field) return invalid("Definition ID mismatch");
        if (find_id(member(doc, "field_definitions"), "id", field))
          edit.ops.emplace_back(repository::SetFieldDefinition{definition});
      } else if (group == "field") {
        edit = custom_edit(request, field, doc, take(lookup_definition(catalog_, field)), result);
      } else if (group == "meta") {
        std::optional<Json> value;
        if (request.args.contains("add") || request.args.contains("remove")) {
          if ((field != "authors" && field != "links") || request.action != "set" ||
              request.args.contains("value") || (request.args.contains("add") && request.args.contains("remove")))
            return invalid("Expected one item operation");
          const bool add = request.args.contains("add");
          const auto& item = request.args.at(add ? "add" : "remove");
          const auto* key = field == "authors" ? "name" : "url";
          if (!item.is_object() || !member(item, key).is_string() || item.at(key).get_ref<const std::string&>().empty())
            return invalid("Expected an item identity");
          auto list = metadata.contains(field) ? metadata.at(field) : Json::array();
          auto found = std::find_if(list.begin(), list.end(), [&](const auto& entry) {
            if (field == "authors" && item.size() == 1) return member(entry, key) == item.at(key);
            return nlohmann::json(entry) == nlohmann::json(item);
          });
          if (add && found == list.end()) list.push_back(item);
          else if (!add && found != list.end()) list.erase(found);
          if (!list.empty() || (metadata.contains(field) && metadata.at(field).empty())) value = std::move(list);
          // Compare supporting claims with the resulting list, including all
          // untouched authors. The item arguments alone have no "value".
          if (request.drop_supporting_claims && field == "authors")
            item_result = value ? Json{{"value", *value}} : Json::object();
        } else if (request.action == "set") value = request.args.at("value");
        edit.ops.emplace_back(repository::SetMetadata{"asset", field, std::move(value), true});
      } else {
        edit.ops.emplace_back(list_edit(request, metadata, field, result, precondition_error));
      }
      repository::ChangeRequest change;
      change.ref = ref;
      change.stop = request.stop;
      change.cpu_slots = request.cpu_slots;
      if (request.drop_supporting_claims && request.action != "propagate")
        drop_support(change.ops, metadata, field, group == "field", item_result ? *item_result : request.args);
      if (change.ops.empty())
        change.ops = std::move(edit.ops);
      else
        change.ops.insert(change.ops.end(), edit.ops.begin(), edit.ops.end());
      change.op_id = op_id;
      change.expected_rev = request.expected_rev.value_or(snapshot.revision());
      change.expected_manifest_sha256 = request.expected_manifest_sha256;
      if (!change.expected_manifest_sha256 && change.expected_rev == snapshot.revision())
        change.expected_manifest_sha256 = snapshot.base().manifest_sha256;
      auto changed = bulk::apply_change(catalog_, change, preview);
      if (!changed) {
        if (changed.error().message_id == "am.repo.revision_conflict") {
          if (retry && attempt < kMaxElementRetries) continue;
          if (current) {
            auto latest = library.assets().snapshot(ref, true);
            if (!latest) return latest.error();
            current_value(*current, *latest, request, field);
          }
        }
        return changed.error();
      }
      if (precondition_error) return *precondition_error;
      if (preview) result["values"] = bulk::preview_values(doc, change);
      result["asset_id"] = request.id;
      result["revision"] = changed->change.revision;
      result["no_op"] = changed->change.no_op;
      for (const auto& w : changed->warnings) warn(result, w.message_id);
      if (changed->change.verification.v3 == repository::CheckStatus::partial ||
          (!changed->change.no_op &&
           changed->change.verification.container_verification == repository::ContainerVerification::partial))
        warn(result, "metadata.validation_partial");
      if (!preview && !changed->change.no_op) {
        log_edit(catalog_, result, group + "." + request.action, changed->change.op_id);
        if (edit.imported_definition) {
          auto added = register_definition(catalog_, *edit.imported_definition);
          if (!added)
            warn(result, "metadata.definition_registration_failed", {{"cause", added.error().message_id}});
          else
            for (const auto& w : added->at("warnings")) result.at("warnings").push_back(w);
        }
      }
      return result;
    }
  });
}

namespace {
bool element(const Request& r) {
  return (r.group == "tag" || r.group == "category") && (r.action == "add" || r.action == "remove");
}

// The same ordered reduction drives the editor and the repository plan. List
// operations always see the result of the previous action in this batch.
bool advance(Json& state, const Request& r, Json& result) {
  if (r.group == "source") return take(repository::project_source(state, source_edit(r)));
  if (r.group == "suggestion") return bulk::project_suggestion(state, r);
  const auto f = field_name(r);
  if (r.group == "cover" && r.action == "set") {
    const auto& id = r.args.at("value");
    if (member(state, "primary_preview") == id) return false;
    state["primary_preview"] = id;
    return true;
  }
  auto& m = state["metadata"];
  if (m.is_null()) m = Json::object();
  std::optional<Json> next;
  if (r.group == "tag" || r.group == "category") {
    if (!element(r) && r.action != "replace") throw invalid("Invalid list action");
    std::optional<Error> error;
    next = list_edit(r, m, f, result, error).value;
    if (error) throw *error;
  } else {
    if (r.action == "set") next = r.args.at("value");
    else if (r.action != "clear") throw invalid("Expected set or clear");
    if (r.group == "field") {
      auto& values = m["custom_values"];
      const auto it = std::find_if(values.begin(), values.end(), [&](const Json& v) { return v.at("field_id") == f; });
      if (!next) {
        if (it == values.end()) return false;
        values.erase(it);
      } else {
        Json v{{"field_id", f}, {"value", *next}};
        if (r.args.contains("unit")) v["unit"] = r.args.at("unit");
        if (it == values.end()) values.push_back(v);
        else {
          if (nlohmann::json(*it) == nlohmann::json(v)) return false;
          *it = v;
        }
      }
      return true;
    }
    if (r.group != "meta") throw invalid("Invalid action group");
  }
  if (next) {
    if (m.contains(f) && nlohmann::json(m.at(f)) == nlohmann::json(*next)) return false;
    m[f] = std::move(*next);
    return true;
  }
  return m.erase(f) != 0;
}
bool only_file_edits(const Json& doc, std::string_view text, std::uint64_t base, std::uint64_t current) {
  if (base >= current) return false;
  const auto axes = model_axis::axis_edits(doc,text);
  const auto initial = base;
  static const std::set<std::string> kinds{"file_add","file_remove","file_replace","preview_add",
                                           "preview_remove","group_change"};
  for (const auto& entry : doc.at("history").at("entries")) {
    const auto rev = entry.at("revision").get<std::uint64_t>();
    if (rev <= initial) continue;
    if (rev != base+1 || member(entry,"changes").empty()) return false;
    if (axes.contains(entry.at("operation_id").get_ref<const std::string&>())) {
      base = rev;
      continue;
    }
    if (entry.at("operation") != "files_changed") return false;
    for (const auto& row : entry.at("changes")) {
      if (row.value("target","").empty()) return false;
      if (row.at("kind") == "metadata_set" && row.at("target") == "previews") continue;
      if (!kinds.contains(row.at("kind").get<std::string>())) return false;
    }
    base = rev;
  }
  return base == current;
}

void check_draft_refs(const Json& doc, const repository::ChangeRequest& request) {
  auto require = [&](const Json& id, const std::string& field) {
    if (id.is_string() && !find_id(doc.at("files"),"id",id.get_ref<const std::string&>()))
      throw Error::make(Errc::conflict,"Draft refers to a removed file",field).id("am.files.draft_reference");
  };
  std::set<std::string> fields;
  for (const auto& def : member(doc,"field_definitions"))
    if (def.at("type") == "file_ref") fields.insert(def.at("id").get<std::string>());
  for (const auto& op : request.ops) {
    if (const auto* def = std::get_if<repository::SetFieldDefinition>(&op);
        def && def->definition.at("type") == "file_ref") {
      const auto field = def->definition.at("id").get<std::string>();
      fields.insert(field);
      require(member(def->definition,"default"),field);
    }
    if (const auto* edit = std::get_if<repository::SetMetadata>(&op); edit && edit->field == "license" && edit->value)
      require(member(*edit->value,"file_ref"),"license");
    if (const auto* value = std::get_if<repository::SetCustomValue>(&op);
        value && value->value && fields.contains(value->field_id))
      require(member(*value->value,"value"),value->field_id);
  }
}
}  // namespace

Result<bool> project(Json& state, const Request& r) {
  auto projected = guarded([&]() -> Result<Json> {
    Json result{{"warnings", Json::array()}};
    return Json(advance(state, r, result));
  });
  if (!projected) return projected.error();
  return projected->get<bool>();
}

Result<Json> Service::apply(const Batch& batch, std::vector<Outcome>& outcomes) {
  size_t index = 0;
  auto run = guarded([&]() -> Result<Json> {
    outcomes.assign(batch.actions.size(), {});
    auto& library = catalog_.library();
    if (library.mode() != library::Mode::read_write)
      return Error::make(Errc::read_only, "Library is read-only").id("am.library.storage_read_only");
    if (!batch.revision || batch.manifest_sha256.size() != 64 ||
        batch.manifest_sha256.find_first_not_of("0123456789abcdef") != std::string::npos)
      return invalid("Invalid draft base");
    const bool retry = std::all_of(batch.actions.begin(), batch.actions.end(), element);
    const bool sources_only = !batch.actions.empty() &&
        std::all_of(batch.actions.begin(), batch.actions.end(), [](const auto& r) { return r.group == "source"; });
    repository::AssetRef ref{library.config().library_id, batch.id};
    const auto proposal = std::find_if(batch.actions.begin(), batch.actions.end(),
                                       [](const auto& r) { return r.group == "suggestion"; });
    const auto op = proposal != batch.actions.end() && proposal->op_id ? *proposal->op_id : Uuid::v4().to_string();
    auto finish = [&] {
      for (const auto& r : batch.actions)
        if (r.group == "suggestion") bulk::finish_suggestion(catalog_, r);
    };
    for (unsigned attempt = 0;; ++attempt) {
      index = 0;
      auto snap = take(library.assets().snapshot(ref, true));
      if (snap.in_trash())
        return Error::make(Errc::conflict, "Restore the asset before editing").id("am.metadata.in_trash");
      if (snap.format_support() != repository::FormatSupport::supported)
        return Error::make(Errc::unsupported, "Asset format is read-only").id("am.repo.write_unsupported_version");
      const auto& doc = snap.manifest().known();
      auto result = edit_result(catalog_, "asset", batch.id, false);
      if (proposal != batch.actions.end()) {
        // As in metadata.bulk, the durable operation ID proves that this exact
        // submission committed even if its index rows have already gone.
        for (const auto& r : batch.actions)
          if (r.id != batch.id || (r.group == "suggestion" &&
              (r.args.at("snapshot").at("asset_id") != batch.id ||
               (r.action != "confirm" && r.action != "reject")))) return invalid("Invalid suggestion draft");
        for (const auto& e : doc.at("history").at("entries")) {
          if (e.at("operation_id") != op) continue;
          finish();
          result["asset_id"] = batch.id;
          result["revision"] = e.at("revision");
          result["no_op"] = true;
          outcomes.assign(batch.actions.size(), {"no_op", {}});
          return result;
        }
        const auto live = bulk::select(catalog_, batch.id);
        std::map<std::string, nlohmann::json> scalars;
        for (const auto& r : batch.actions) {
          if (r.group == "suggestion") {
            const auto& s = r.args.at("snapshot");
            bulk::validate_selection(live, s, batch.id);
            if (r.action == "confirm") {
              auto target = nlohmann::json::parse(s.at("target_json").get<std::string>());
              const auto f = target.value("field", "");
              if (f != "tags" && f != "categories" && f != "links" && f != "authors") {
                auto value = nlohmann::json::parse(s.at("value_json").get<std::string>());
                auto [pos, fresh] = scalars.emplace(target.dump(), value);
                if (!fresh && pos->second != value)
                  return Error::make(Errc::conflict, "Conflicting proposals").id("am.repo.revision_conflict");
              }
            }
          }
          ++index;
        }
        index = 0;
      }
      const bool follows_bulk = batch.preceding_bulk_revision == snap.revision() &&
                                batch.revision + 1 == snap.revision();
      if (batch.revision > snap.revision() ||
          (!retry && !sources_only && !follows_bulk && !only_file_edits(doc,snap.manifest_text(),batch.revision,snap.revision()) && (batch.revision != snap.revision() ||
                                      batch.manifest_sha256 != snap.base().manifest_sha256))) {
        index = static_cast<size_t>(std::find_if_not(batch.actions.begin(), batch.actions.end(), element) -
                                    batch.actions.begin());
        return Error::make(Errc::conflict, "Draft base changed").id("am.repo.revision_conflict");
      }
      const auto& previews = member(doc, "previews");
      Json state{{"metadata", member(doc.at("asset"), "metadata")}};
      if (doc.contains("origin")) state["origin"] = doc.at("origin");
      for (const auto& item : member(previews, "items"))
        if (item.at("id") == member(previews, "primary_id")) state["primary_preview"] = item.at("file_id");
      repository::ChangeRequest change;
      change.ref = ref;
      change.expected_rev = sources_only ? batch.revision : snap.revision();
      change.expected_manifest_sha256 = sources_only ? batch.manifest_sha256 : snap.base().manifest_sha256;
      change.op_id = op;
      change.stop = batch.stop;
      change.exact_base = !sources_only && !retry;
      std::map<std::string, Json> imports;
      for (const auto& r : batch.actions) {
        if (r.id != batch.id) return invalid("Draft asset mismatch");
        if (r.group == "source") {
          auto edit = source_edit(r);
          auto applied = repository::project_source(state, edit);
          // On a stale base, let history diagnose a concurrent removal before a missing ID.
          if (!applied && !(sources_only && batch.revision != snap.revision())) return applied.error();
          outcomes[index++] = {applied && *applied ? "applied" : "no_op", {}};
          change.ops.emplace_back(std::move(edit));
          continue;
        }
        if (r.group == "suggestion") {
          Json definitions = Json::array();
          bool applied = bulk::stage_suggestion(catalog_, r, doc, state, change, definitions, result);
          for (const auto& def : definitions) imports[def.at("id").get<std::string>()] = def;
          outcomes[index++] = {applied ? "applied" : "no_op", {}};
          continue;
        }
        const auto f = field_name(r);
        if (r.drop_supporting_claims && (r.group == "field" || r.group == "meta"))
          drop_support(change.ops, state.at("metadata"), f, r.group == "field", r.args);
        const bool changed = advance(state, r, result);
        outcomes[index] = {changed ? "applied" : "no_op", {}};
        if (r.group == "cover") {
          change.ops.emplace_back(repository::SetMetadata{"previews", f, std::make_optional(r.args.at("value")), true});
        } else if (r.group == "field") {
          auto edit = custom_edit(r, f, doc, take(lookup_definition(catalog_, f)), result);
          if (edit.imported_definition) imports[f] = *edit.imported_definition;
          for (auto& item : edit.ops) change.ops.push_back(std::move(item));
        } else {
          const auto& m = state.at("metadata");
          std::optional<Json> value;
          if (m.contains(f)) value = m.at(f);
          change.ops.emplace_back(repository::SetMetadata{"asset", f, std::move(value), true});
        }
        ++index;
      }
      if (batch.revision < snap.revision()) check_draft_refs(doc,change);
      auto changed = catalog_.change(change);
      if (!changed) {
        if ((retry || change.exact_base) && attempt < kMaxElementRetries && changed.error().message_id == "am.repo.revision_conflict")
          continue;
        return changed.error();
      }
      result["asset_id"] = batch.id;
      result["revision"] = changed->change.revision;
      result["no_op"] = changed->change.no_op;
      for (const auto& w : changed->warnings) warn(result, w.message_id);
      if (!changed->change.no_op) {
        log_edit(catalog_, result, "batch", changed->change.op_id);
        for (const auto& entry : imports)
          if (auto registered = register_definition(catalog_, entry.second); !registered)
            warn(result, "metadata.definition_registration_failed", {{"cause", registered.error().message_id}});
      } else {
        for (auto& status : outcomes) status = {"no_op", {}};
      }
      finish();
      return result;
    }
  });
  if (!run) {
    const auto& error = run.error();
    for (size_t i = 0; i < outcomes.size(); ++i) {
      const auto& r = batch.actions[i];
      bool referenced = error.message_id == "am.metadata.value_referenced" &&
                        member(r.args, "field") == error.ctx.detail;
      if (error.message_id == "am.metadata.source_referenced")
        referenced = r.group == "source" && r.action == "remove";
      if (error.message_id == "am.metadata.value_referenced" && r.group == "suggestion" && r.action == "confirm") {
        const auto target = Json::parse(r.args.at("snapshot").at("target_json").get<std::string>(), nullptr, false);
        referenced = member(target, "field") == error.ctx.detail || member(target, "field_id") == error.ctx.detail;
      }
      const bool cover = r.group == "cover" && (error.message_id == "am.metadata.cover_missing" ||
                                                error.message_id == "am.metadata.cover_not_image");
      if (referenced || cover || i == index || error.message_id == "am.repo.revision_conflict")
        outcomes[i] = {referenced ? "needs_decision" : "conflict", error.message_id};
      else if (outcomes[i].state != "no_op")
        outcomes[i] = {"conflict", "am.conflict"};
    }
  }
  return run;
}
}  // namespace am::metadata
