#include "catalog_package.hpp"

namespace am::application {
Result<geometry::Mesh> CatalogSession::model_file(const repository::AssetRef& ref, std::string_view file,
                                                  std::stop_token stop, const ModelProgress& progress,
                                                  std::string_view expected_sha256, std::string_view expected_manifest,
                                                  std::optional<geometry::ModelLimits> limits) {
  try {
    const auto cancelled = [] { return Error::make(Errc::cancelled, "Model load cancelled").id("am.cancelled"); };
    const auto conflict = [&] {
      return Error::make(Errc::conflict, "Model selection changed").id("am.conflict").for_asset(ref.asset_id);
    };
    const auto damaged = [] {
      return Error::make(Errc::corrupt_data, "Model verification failed").id("am.model.source_changed");
    };
    if (stop.stop_requested()) return cancelled();
    if (ref.library_id != library_id()) return conflict();
    auto sources = reader_.preview_sources(ref.asset_id, {stop, {}}, catalog::query::PreviewSelection::manifest_only);
    if (!sources) return sources.error();
    if (!expected_manifest.empty() && sources->manifest_sha256 != expected_manifest) return conflict();
    if (stop.stop_requested()) return cancelled();
    auto snap = library_.assets().snapshot(ref, true);
    if (!snap) return snap.error();
    if (snap->base().manifest_sha256 != sources->manifest_sha256) return conflict();

    const auto& files = snap->manifest().known().at("files");
    const auto item = std::find_if(files.begin(), files.end(), [&](const auto& f) {
      return f.at("id").template get_ref<const std::string&>() == file;
    });
    if (item == files.end()) return Error::make(Errc::not_found, "Model file missing").id("am.not_found");
    const auto& path = item->at("storage_path").get_ref<const std::string&>();
    const auto& sha = item->at("sha256").get_ref<const std::string&>();
    if (!expected_sha256.empty() && expected_sha256 != sha) return conflict();
    const std::string_view type = item->contains("type") ? item->at("type").at("id").get_ref<const std::string&>()
                                                         : model_axis::inferred_type(path);
    if (!supports_model(type)) return Error::make(Errc::unsupported, "Unsupported model type").id("am.unsupported");

    const auto& entries = snap->archive().entries();
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.raw_name == path; });
    if (entry == entries.end()) return damaged();
    if (stop.stop_requested()) return cancelled();
    const auto bounds = limits.value_or(options_.model_limits);
    if (entry->uncompressed_size > bounds.source_bytes)
      return Error::make(Errc::resource_exhausted, "Model exceeds source limit")
          .op("model.limit").id("am.model.too_large");
    asset_zip::ReadBudget budget{UINT64_MAX};
    auto stream = snap->archive().open_entry(entry->index, budget, true);
    if (!stream) return stream.error();
    if (geometry::model_format(type) == geometry::ModelFormat::three_mf)
      return detail::read_package<geometry::Mesh>(*stream,entry->uncompressed_size,sha,bounds,stop,progress,
          [](const auto& open, const auto&, auto remaining, auto token) {
            return geometry::read_3mf(open,remaining,token);
          });
    std::uint64_t offset = 0;
    std::optional<Error> read_error;
    auto mesh = geometry::read_model(type, [&](std::span<std::uint8_t> out) {
      auto n = stream->read(std::as_writable_bytes(out));
      if (!n) {
        read_error = n.error();
        return std::size_t{0};
      }
      offset += *n;
      if (*n && progress) progress(offset, entry->uncompressed_size);
      return *n;
    }, entry->uncompressed_size, bounds, stop);
    if (read_error) return *read_error;
    if (!mesh) return mesh.error();
    const auto verification = stream->verification();
    if (!verification || !verification->sha256 || detail::hex(*verification->sha256) != sha) return damaged();
    if (stop.stop_requested()) return cancelled();
    return mesh;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Model allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::internal, "Model read failed").id("am.catalog.error");
  }
}
}  // namespace am::application
