#include "am/application/catalog_session.hpp"

#include <algorithm>
#include <map>

#include "am/processing/geometry/three_mf.hpp"

#include "am/services/model_axis.hpp"
#include "preview_digest.hpp"

namespace am::application {
namespace {
using namespace asset_zip;

Error package_limit() {
  return Error::make(Errc::resource_exhausted,"3MF exceeds budget").op("model.limit").id("am.model.too_large");
}
Error invalid_package() {
  return Error::make(Errc::corrupt_data,"Invalid 3MF package").id("am.model.invalid_3mf");
}
Error package_error(const Error& error) {
  if (error.message_id == "am.zip.out_of_memory")
    return Error::make(Errc::resource_exhausted,"ZIP allocation failed").id("am.model.too_large");
  if (error.code == Errc::resource_exhausted) return package_limit();
  return invalid_package();
}

struct PartOrder {
  bool operator()(std::string_view a, std::string_view b) const {
    auto fold = [](unsigned char x) { return x >= 'A' && x <= 'Z' ? x + ('a'-'A') : int(x); };
    return std::lexicographical_compare(a.begin(),a.end(),b.begin(),b.end(),
        [&](auto x,auto y) { return fold(x) < fold(y); });
  }
};

Result<geometry::Mesh> read_package(EntryStream& stream, std::uint64_t size, std::string_view sha,
                                    geometry::ModelLimits limits, std::stop_token stop,
                                    const CatalogSession::ModelProgress& progress) {
  // Hypotheses: compressed package in memory and cumulative inflated parts.
  constexpr std::uint64_t package_bytes = 512ULL << 20, part_bytes = 2ULL << 30;
  if (size > package_bytes || size > limits.working_bytes) return package_limit();
  limits.working_bytes -= size;
  std::vector<std::byte> data(static_cast<std::size_t>(size));
  std::size_t offset = 0;
  std::byte eof{};
  auto cancelled = [] { return Error::make(Errc::cancelled,"3MF cancelled").id("am.cancelled"); };
  auto changed = [] { return Error::make(Errc::corrupt_data,"3MF digest mismatch").id("am.model.source_changed"); };
  for (;;) {
    if (stop.stop_requested()) return cancelled();
    auto n = stream.read(offset == size ? std::span(&eof,1) :
        std::span(data).subspan(offset,std::min<std::size_t>(size-offset,64*1024)));
    if (!n) return n.error();
    if (!*n) break;
    offset += *n;
    if (offset > size) return changed();
    if (progress) progress(offset,size);
  }
  const auto verified = stream.verification();
  if (offset != size || !verified || !verified->sha256 || am::application::detail::hex(*verified->sha256) != sha) return changed();
  auto source = memory_source(std::move(data));
  if (!source) return package_error(source.error());

  // Bound central directory copies, local extras and per-entry bookkeeping
  // before opening, then charge the retained metadata and lookup table.
  ZipLimits zip_limits;
  constexpr std::uint64_t record = sizeof(EntryInfo) + 128;
  zip_limits.max_entries = std::min(zip_limits.max_entries,limits.working_bytes/4/record);
  zip_limits.max_directory_bytes = std::min(zip_limits.max_directory_bytes,limits.working_bytes/8);
  auto zip = ZipArchive::open(*source,zip_limits,ZipReadProfile::input);
  if (!zip) return package_error(zip.error());
  std::map<std::string_view,std::size_t,PartOrder> index;
  for (const auto& e : zip->entries()) {
    if (stop.stop_requested()) return cancelled();
    const auto charge = record + e.raw_name.capacity() + e.utf8_name.capacity() +
        e.central_extra.capacity() + e.local_extra.capacity() + e.comment.capacity();
    if (charge > limits.working_bytes) return package_limit();
    limits.working_bytes -= charge;
    if (!index.emplace(e.raw_name,e.index).second) return invalid_package();
  }
  ReadBudget budget(part_bytes);
  return geometry::read_3mf([&](std::string_view name) -> Result<geometry::PartStream> {
    const auto at = index.find(name);
    if (at == index.end()) return Error::make(Errc::not_found,"No such 3MF part");
    if (zip->entries()[at->second].kind != EntryKind::regular) return invalid_package();
    auto part = zip->open_entry(at->second,budget);
    if (!part) return package_error(part.error());
    return geometry::PartStream([in = std::make_shared<EntryStream>(std::move(*part))]
        (std::span<std::uint8_t> block) -> Result<std::size_t> {
      auto n = in->read(std::as_writable_bytes(block));
      if (!n) return package_error(n.error());
      return *n;
    });
  },limits,stop);
}
}  // namespace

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
      return read_package(*stream,entry->uncompressed_size,sha,bounds,stop,progress);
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
