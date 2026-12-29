#pragma once
#include "am/services/metadata/bulk.hpp"
#include "result.hpp"
#include "userdata_internal.hpp"

namespace am::metadata {
std::vector<repository::ChangeOperation> source_operations(const Json& args, const Json& doc);
Result<Json> run_edit(catalog::Catalog&, const Request&, std::optional<repository::AssetSnapshot>, Json*, bool preview);
}
namespace am::metadata::bulk {
using namespace userdata;
template <class T, class F>
Result<T> guard(F f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception& e) {
    return Error::make(Errc::invalid_argument, "Invalid bulk data", e.what()).id("am.metadata.invalid_argument");
  }
}
inline Json row(const Json& id) {
  return {{"asset_id", id}, {"type", "asset"}, {"outcome", "no_op"}, {"warnings", Json::array()}};
}
inline void problem(Json& r, const std::string& code) {
  r["message_id"] = code;
  r["outcome"] = code == "am.repo.revision_conflict" || code == "am.suggestion.changed" ? "conflict"
                 : code == "am.metadata.value_not_found" || code == "am.metadata.in_trash" || code == "am.repo.not_found" ||
                         code == "am.repo.write_unsupported_version" || code == "am.suggestion.not_found" ||
                         code == "am.suggestion.unsupported_target" || code == "am.suggestion.unit_required"
                     ? "skipped"
                     : "failed";
}
inline Result<catalog::CatalogChange> apply_change(catalog::Catalog& cat, const repository::ChangeRequest& request,
                                                   bool preview) {
  if (!preview) return cat.change(request);
  auto result = cat.library().assets().check_metadata(request);
  if (!result) return result.error();
  return catalog::CatalogChange{std::move(*result), {}};
}
// Window-only projection of the very operations handed to check_metadata.
// No second implementation of tag matching, branch moves or custom edits.
inline Json preview_values(const Json& doc, const repository::ChangeRequest& request) {
  const auto metadata = doc.at("asset").value("metadata", Json::object());
  Json result = Json::array();
  Json projection;
  auto add = [&](std::string field, const Json& before, const Json& after) {
    if (before != after)
      result.push_back({{"field", std::move(field)}, {"before", before}, {"after", after}});
  };
  for (const auto& op : request.ops) {
    if (const auto* source = std::get_if<repository::EditSource>(&op)) {
      if (projection.is_null()) projection["origin"] = doc.value("origin", Json::object());
      auto applied = repository::project_source(projection, *source);
      if (!applied) throw applied.error();
    } else if (const auto* set = std::get_if<repository::SetMetadata>(&op)) {
      if (set->scope == "asset") add(set->field, metadata.value(set->field, Json()), set->value.value_or(Json()));
    } else if (const auto* custom = std::get_if<repository::SetCustomValue>(&op)) {
      Json old;
      for (const auto& item : metadata.value("custom_values", Json::array()))
        if (item.at("field_id") == custom->field_id) old = item;
      std::string label;
      for (const auto& def : doc.value("field_definitions", Json::array()))
        if (def.at("id") == custom->field_id) label = def.value("name", "");
      for (const auto& other : request.ops)
        if (const auto* def = std::get_if<repository::SetFieldDefinition>(&other);
            def && def->definition.at("id") == custom->field_id)
          label = def->definition.value("name", "");
      add(label.empty() ? "custom_field" : label, old, custom->value.value_or(Json()));
    }
  }
  if (!projection.is_null())
    add("sources", doc.value("origin", Json::object()).value("sources", Json::array()),
        projection.at("origin").value("sources", Json::array()));
  return result;
}
Json select(catalog::Catalog&, const std::string&);
bool project_suggestion(Json&, const Request&);
void validate_selection(const Json& live, const Json& snapshot, const std::string& id);
bool stage_suggestion(catalog::Catalog&, const Request&, const Json& doc, Json& state,
                      repository::ChangeRequest&, Json& imports, Json& result);
void finish_suggestion(catalog::Catalog&, const Request&);
Json apply_selected(catalog::Catalog&, const Json& params, const Json& item, Json& pending,
                    const std::function<void()>& save, const std::function<void()>& committed, std::uint64_t recovered,
                    std::stop_token stop, unsigned cpu_slots, bool preview = false, Json* values = nullptr);
}  // namespace am::metadata::bulk
