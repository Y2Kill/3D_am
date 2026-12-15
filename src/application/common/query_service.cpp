#include "am/application/query_service.hpp"

namespace am::application {
Result<catalog::query::Json> find_library(const std::filesystem::path& root, const FindOptions& o,
                                          std::stop_token stop) {
  namespace query = catalog::query;
  using Json = query::Json;
  try {
    auto q = o.structure ? query::normalize(*o.structure) : query::parse(o.text);
    if (!q) return q.error();
    if (!o.sort.empty()) {
      auto pos = o.sort.find(':');
      auto key = o.sort.substr(0, pos);
      auto dir = pos == o.sort.npos ? (key == "title" ? "asc" : "desc") : o.sort.substr(pos + 1);
      (*q)["sort"] = {{"key", key}, {"dir", dir}};
      q = query::normalize(*q);
      if (!q) return q.error();
    }
    if (o.print) return query::print(*q);
    if (q->at("scope") != "library")
      return Error::make(Errc::unsupported, "Library scope unavailable").id("am.query.scope_unsupported");
    auto service = query::Service::open(root);
    if (!service) return service.error();
    query::Execution execution{stop, {}};
    if (!o.count && o.facets.empty()) return service->page(*q, o.limit, o.after, execution);
    if (!o.after.empty())
      return Error::make(Errc::invalid_argument, "Cursor used with totals").id("am.query.invalid_value");
    Json summary;
    if (o.count) {
      auto count = service->count(*q, execution);
      if (!count) return count.error();
      summary = std::move(*count);
    }
    if (!o.facets.empty()) {
      auto facets = service->facets(*q, o.facets, 50, execution);
      if (!facets) return facets.error();
      if (summary.is_null())
        summary = std::move(*facets);
      else {
        if (summary.at("index_generation") != facets->at("index_generation"))
          return Error::make(Errc::conflict, "Index changed between totals").id("am.query.cursor_stale");
        summary["facets"] = std::move(facets->at("facets"));
      }
    }
    summary["next_cursor"] = nullptr;
    return summary;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Find allocation failed").id("am.db.out_of_memory");
  } catch (const std::exception&) {
    return Error::make(Errc::internal, "Find failed").id("am.catalog.error");
  }
}
}  // namespace am::application
