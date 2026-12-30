#include "am/application/catalog_session.hpp"
#include "am/services/metadata/bulk.hpp"
#include "am/domain/file_types.hpp"
#include "am/domain/manifest/original_paths.hpp"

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
Result<Document> CatalogSession::page(const Document& q, int limit, std::string_view after, std::stop_token stop,
                                      bool include_attention) {
  catalog::query::Execution exec{stop, {}};
  exec.include_attention = include_attention;
  return reader_.page(q, limit, after, exec);
}
Result<Document> CatalogSession::count(const Document& q, std::stop_token stop) { return reader_.count(q, {stop, {}}); }
Result<Document> CatalogSession::facets(const Document& q, const std::vector<std::string>& fields, int limit,
                                        std::stop_token stop) {
  return reader_.facets(q, fields, limit, {stop, {}, {}, true});
}
Result<Document> CatalogSession::info(std::stop_token stop) { return reader_.info({stop, {}}); }
Result<Document> CatalogSession::view(const std::vector<std::string>& ids, std::stop_token stop) {
  return reader_.view(ids, {stop, {}});
}
Result<Document> CatalogSession::details(const std::string& id, std::stop_token stop) {
  try {
    auto rows = view({id}, stop);
    if (!rows) return rows.error();
    auto& row = rows->at("rows").at(0);
    auto sources = reader_.preview_sources(id, {stop, {}}, catalog::query::PreviewSelection::manifest_only);
    if (!sources) return sources.error();
    auto snap = library_.assets().snapshot({library_id(), id}, true);
    if (!snap) return snap.error();
    const auto conflict = [&] { return Error::make(Errc::conflict, "Asset changed").id("am.conflict").for_asset(id); };
    if (row.at("type") != "asset" || row.at("revision") != snap->revision() ||
        snap->base().manifest_sha256 != sources->manifest_sha256) return conflict();
    row["manifest_sha256"] = snap->base().manifest_sha256;
    row["in_trash"] = snap->in_trash();
    const auto& doc = snap->manifest().known();
    for (auto name : {"asset", "files", "field_definitions", "origin", "previews", "inputs"})
      if (doc.contains(name)) row[name] = doc.at(name);
    if (doc.contains("groups"))
      for (const auto& group : doc.at("groups"))
        row["file_groups"].push_back({{"id", group.at("id")}, {"name", group.at("name")},
                                      {"file_refs", group.value("file_refs", Document::array())}});
    if (doc.contains("previews")) {
      const auto& previews = doc.at("previews");
      for (const auto& item : previews.at("items"))
        if (item.at("id") == previews.value("primary_id", "")) row["primary_preview"] = item.at("file_id");
    }
    auto originals = manifest::original_paths(snap->manifest());
    if (!originals) return originals.error();
    for (auto& file : row["files"]) {
      const auto& original = originals->at(file.at("id").get_ref<const std::string&>());
      file["original_path"] = original.path;
      file["original_name"] = std::string(original.name());
      if (!original.alternatives.empty()) file["other_paths"] = original.alternatives;
      const auto path = file.at("storage_path").get<std::string>();
      std::string type;
      if (file.contains("type")) type = file.at("type").at("id").get<std::string>();
      else if (path.starts_with("content/")) type = file_types::from_path(path);
      const auto group = file_types::group(type);
      file["display_type"] = type;
      file["kind"] = group == file_types::Class::image ? "image" :
          group == file_types::Class::mesh || group == file_types::Class::cad ? "model" : "other";
    }
    if (stop.stop_requested()) return Error::make(Errc::cancelled, "Cancelled").id("am.cancelled");
    library::OpenOptions options;
    options.mode = library::Mode::read_only;
    auto cat = catalog::Catalog::open(library_.root(), options);
    if (!cat) return cat.error();
    auto proposals = metadata::draft_suggestions(*cat, *snap);
    if (!proposals) return proposals.error();
    if (proposals->at("library_id") != library_id()) return conflict();
    auto check = view({id}, stop);
    if (!check) return check.error();
    if (check->at("index_generation") != rows->at("index_generation")) return conflict();
    row["suggestions"] = Document::array();
    for (const auto& item : proposals->at("items"))
      if (item.at("state") == "open") row["suggestions"].push_back(Document(item));
    return std::move(row);
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Allocation failed").id("am.catalog.out_of_memory");
  } catch (...) {
    return Error::make(Errc::internal, "Asset read failed").id("am.catalog.error");
  }
}
}  // namespace am::application
