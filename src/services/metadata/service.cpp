#include "am/services/metadata/service.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "am/foundation/uuid.hpp"
#include "result.hpp"
#include "userdata.hpp"
#include "warning_key.hpp"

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
  if (request.group == "meta") return true;
  if (request.group == "field")
    return request.action == "set" || request.action == "clear" || request.action == "propagate";
  if (request.group != "tag" && request.group != "category") return false;
  return request.action == "add" || request.action == "remove" || request.action == "replace" ||
         (request.group == "tag" && request.action == "rename");
}

std::string field_name(const Request& request) {
  if (request.group == "tag") return "tags";
  if (request.group == "category") return "categories";
  const auto name = request.args.at("field").get<std::string>();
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

void current_value(Json& out, const repository::AssetSnapshot& snapshot, const Request& request,
                   const std::string& field) {
  out = {{"revision", snapshot.revision()}, {"manifest_sha256", snapshot.base().manifest_sha256}};
  const auto& metadata = member(snapshot.manifest().known().at("asset"), "metadata");
  if (request.group == "field") {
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

void warn_tags(Json& result, const Json& tags) {
  std::map<std::string, std::string> seen;
  for (const auto& item : tags) {
    const auto& tag = item.get_ref<const std::string&>();
    auto [it, inserted] = seen.try_emplace(take(tag_warning_key(tag)), tag);
    if (!inserted && it->second != tag) warn(result, "metadata.tag_variant", {{"tag", tag}, {"other", it->second}});
  }
}

repository::SetMetadata list_edit(const Request& request, const Json& metadata, const std::string& field, Json& result,
                                  std::optional<Error>& precondition_error) {
  const bool category = request.group == "category";
  const auto& value = request.args.at("value");
  Json list = metadata.contains(field) ? metadata.at(field) : Json::array();
  if (request.action == "replace") {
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
    auto found = std::find(list.begin(), list.end(), entry);
    if (request.action == "add") {
      if (found == list.end()) list.push_back(std::move(entry));
    } else if (request.action == "remove") {
      list.erase(std::remove(list.begin(), list.end(), entry), list.end());
    } else {
      const auto next = list_item(request.args.at("to"), false);
      if (found == list.end()) {
        // Submit the unchanged field so change() can diagnose a concurrent rename first.
        precondition_error = Error::make(Errc::not_found, "Tag not present").id("am.metadata.value_not_found");
      } else if (entry != next) {
        if (std::find(list.begin(), list.end(), next) != list.end()) {
          list.erase(found);
          warn(result, "metadata.tag_merged", {{"from", entry}, {"to", next}});
        } else {
          *found = next;
        }
      }
    }
  }
  if (!category) warn_tags(result, list);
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
void tag_warnings(Json& result, const Json& tags) { warn_tags(result, tags); }

Result<Json> Service::execute(const Request& request, Json* current) {
  if (is_asset_edit(request)) return edit(request, std::nullopt, current);
  return guarded([&]() -> Result<Json> {
    if (current) *current = nullptr;
    if (request.expected_rev || request.expected_manifest_sha256) return invalid("Revision applies only to an asset");
    return edit_userdata(catalog_, request);
  });
}

Result<Json> Service::edit_snapshot(const Request& request, repository::AssetSnapshot snapshot, Json* current) {
  return edit(request, std::move(snapshot), current);
}

Result<Json> Service::edit(const Request& request, std::optional<repository::AssetSnapshot> first, Json* current) {
#ifdef AM_T094
  t094::Run measurement;
#endif
  return guarded([&]() -> Result<Json> {
    if (current) *current = nullptr;
    if (!request.args.is_object() || !is_asset_edit(request)) return invalid("Expected asset edit");
    if (request.expected_manifest_sha256 && !request.expected_rev) return invalid("Manifest hash requires a revision");
    if (request.expected_manifest_sha256) {
      const auto& sha = *request.expected_manifest_sha256;
      if (sha.size() != 64 || sha.find_first_not_of("0123456789abcdef") != std::string::npos)
        return invalid("Expected lowercase SHA-256");
    }
    const auto field = field_name(request);
    const auto& group = request.group;
    if ((group == "meta" || group == "field") && request.action != "set" && request.action != "clear" &&
        !(group == "field" && request.action == "propagate"))
      return invalid("Unknown field action");
    auto& library = catalog_.library();
    if (library.mode() != library::Mode::read_write)
      return Error::make(Errc::read_only, "Library is read-only").id("am.library.storage_read_only");
    repository::AssetRef ref{library.config().library_id, request.id};
    if (first && first->ref() != ref) return invalid("Snapshot identity mismatch");
    const bool retry = !request.expected_rev && (request.action == "add" || request.action == "remove");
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
      auto result = edit_result(catalog_, "asset", request.id, false);
      FieldEdit edit;
      std::optional<Error> precondition_error;
      if (group == "field" && request.action == "propagate") {
        const auto& definition = request.args.at("definition");
        if (definition.at("id") != field) return invalid("Definition ID mismatch");
        if (find_id(member(doc, "field_definitions"), "id", field))
          edit.ops.emplace_back(repository::SetFieldDefinition{definition});
      } else if (group == "field") {
        edit = custom_edit(request, field, doc, take(lookup_definition(catalog_, field)), result);
      } else if (group == "meta") {
        std::optional<Json> value;
        if (request.action == "set") value = request.args.at("value");
        edit.ops.emplace_back(repository::SetMetadata{"asset", field, std::move(value), true});
      } else {
        edit.ops.emplace_back(list_edit(request, metadata, field, result, precondition_error));
      }
      repository::ChangeRequest change;
      change.ref = ref;
      change.stop = request.stop;
      change.cpu_slots = request.cpu_slots;
      if (request.drop_supporting_claims && request.action != "propagate")
        drop_support(change.ops, metadata, field, group == "field", request.args);
      if (change.ops.empty())
        change.ops = std::move(edit.ops);
      else
        change.ops.insert(change.ops.end(), edit.ops.begin(), edit.ops.end());
      change.op_id = op_id;
      change.expected_rev = request.expected_rev.value_or(snapshot.revision());
      change.expected_manifest_sha256 = request.expected_manifest_sha256;
      if (!change.expected_manifest_sha256 && change.expected_rev == snapshot.revision())
        change.expected_manifest_sha256 = snapshot.base().manifest_sha256;
      auto changed = catalog_.change(change);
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
      result["asset_id"] = request.id;
      result["revision"] = changed->change.revision;
      result["no_op"] = changed->change.no_op;
      for (const auto& w : changed->warnings) warn(result, w.message_id);
      if (changed->change.verification.v3 == repository::CheckStatus::partial ||
          (!changed->change.no_op &&
           changed->change.verification.container_verification == repository::ContainerVerification::partial))
        warn(result, "metadata.validation_partial");
      if (!changed->change.no_op) {
#ifdef AM_T094
    { t094::Scope track(t094::journal);
#endif
        log_edit(catalog_, result, group + "." + request.action, changed->change.op_id);
#ifdef AM_T094
    }
#endif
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
}  // namespace am::metadata
