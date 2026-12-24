#pragma once
#include "am/services/metadata/bulk.hpp"
#include "result.hpp"
#include "userdata_internal.hpp"

namespace am::metadata {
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
Json select(catalog::Catalog&, const std::string&);
bool project_suggestion(Json&, const Request&);
void validate_selection(const Json& live, const Json& snapshot, const std::string& id);
bool stage_suggestion(catalog::Catalog&, const Request&, const Json& doc, Json& state,
                      repository::ChangeRequest&, Json& imports, Json& result);
void finish_suggestion(catalog::Catalog&, const Request&);
Json apply_selected(catalog::Catalog&, const Json& params, const Json& item, Json& pending,
                    const std::function<void()>& save, const std::function<void()>& committed, std::uint64_t recovered,
                    std::stop_token stop, unsigned cpu_slots, bool preview = false);
}  // namespace am::metadata::bulk
