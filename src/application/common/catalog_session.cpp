#include "am/application/catalog_session.hpp"

namespace am::application {
Result<CatalogSession> CatalogSession::open(const std::filesystem::path& root, CatalogOptions options,
                                            std::stop_token stop) {
  try {
    if (stop.stop_requested()) return Error::make(Errc::cancelled, "Open cancelled").id("am.cancelled");
    library::OpenOptions flags;
    flags.mode = library::Mode::read_only;
    auto lib = library::Library::open(root, flags);
    if (!lib) return lib.error();
    auto reader = catalog::query::Service::open(*lib);
    if (!reader) return reader.error();
    if (stop.stop_requested()) return Error::make(Errc::cancelled, "Open cancelled").id("am.cancelled");
    options.disk_cache = options.disk_cache && lib->capabilities().writable;
    return CatalogSession(std::move(*lib), std::move(*reader), options);
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Session allocation failed").id("am.db.out_of_memory");
  } catch (...) {
    return Error::make(Errc::internal, "Session open failed").id("am.catalog.error");
  }
}
using Document = CatalogSession::Document;
Result<Document> CatalogSession::page(const Document& q, int limit, std::string_view after, std::stop_token stop) {
  return reader_.page(q, limit, after, {stop, {}});
}
Result<Document> CatalogSession::count(const Document& q, std::stop_token stop) { return reader_.count(q, {stop, {}}); }
Result<Document> CatalogSession::facets(const Document& q, const std::vector<std::string>& fields, int limit,
                                        std::stop_token stop) {
  return reader_.facets(q, fields, limit, {stop, {}});
}
Result<Document> CatalogSession::info(std::stop_token stop) { return reader_.info({stop, {}}); }
Result<Document> CatalogSession::view(const std::vector<std::string>& ids, std::stop_token stop) {
  return reader_.view(ids, {stop, {}});
}
}  // namespace am::application
