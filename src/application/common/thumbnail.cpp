#include <algorithm>
#include <array>
#include <climits>
#include <span>
#include <utility>
#include <unordered_map>

#include "am/application/catalog_session.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/sink.hpp"
#include "am/storage/export/prepare.hpp"
#include "am/storage/fs/publish.hpp"
#include "preview_digest.hpp"
#ifdef AM_PROJECT_PICTURES
#include "project_files.hpp"
#endif

namespace am::application {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
Error failure(Errc code, const char* id) { return Error::make(code, "Thumbnail request failed").id(id); }
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw failure(Errc::cancelled, "am.cancelled");
}
using detail::hex;
std::string cache_key(const std::string& preimage) {
  auto digest = take(asset_zip::Sha256::create());
  take(digest.update(std::as_bytes(std::span(preimage))));
  return hex(take(digest.finish()));
}

Result<storage::fs::Published> publish(const fs::path& path, std::span<const std::byte> bytes) {
  const auto temp = path.parent_path() / (".thumb-" + Uuid::v7().to_string() + ".tmp");
  struct Temporary {
    std::shared_ptr<asset_zip::RandomAccessSink> file;
    ~Temporary() {
      if (file) (void)file->discard();
    }
  };
  auto sink = asset_zip::file_sink(temp);
  if (!sink) return sink.error();
  Temporary owned{std::move(*sink)};
  auto result = owned.file->write_at(0, bytes);
  if (result) result = owned.file->flush();
  if (result) result = owned.file->close();
  if (!result) return result.error();
  auto published = storage::fs::publish_no_replace(temp, path);
  if (published && !published->cleanup_warning) owned.file.reset();
  return published;
}
bool regular(const fs::path& path, paths::NodeKind kind) {
  auto n = paths::node_info(path);
  return n && n->kind == kind && !n->cloud_placeholder;
}
// Create one component at a time. A linked cache must not redirect writes or eviction.
bool prepare(const fs::path& root, const fs::path& shard) {
  if (!regular(root / ".am", paths::NodeKind::directory)) return false;
  for (const auto& path : {root / ".am/cache", root / ".am/cache/thumbs", shard}) {
    std::error_code ec;
    fs::create_directory(path, ec);
    if (ec || !regular(path, paths::NodeKind::directory)) return false;
  }
  return true;
}
bool hex_name(std::string_view name, std::size_t length) {
  return name.size() == length && name.find_first_not_of("0123456789abcdef") == name.npos;
}
void trim(const fs::path& folder, std::uint64_t limit, std::stop_token stop, auto& sizes) {
  struct File {
    fs::file_time_type used;
    fs::path path;
    std::uintmax_t size;
  };
  // Directory times track additions and removals. Read individual LRU times
  // only when over budget, since a hit need not change the directory time.
  const auto scan = [&](std::vector<File>* candidates) {
    std::uintmax_t total = 0;
    for (const auto& shard : fs::directory_iterator(folder)) {
      check(stop);
      const auto prefix = shard.path().filename().generic_string();
      if (!hex_name(prefix, 2) || !regular(shard.path(), paths::NodeKind::directory)) continue;
      const auto stamp = shard.last_write_time();
      auto known = sizes.find(prefix);
      if (!candidates && known != sizes.end() && known->second.first == stamp) {
        total += known->second.second;
        continue;
      }
      std::uintmax_t subtotal = 0;
      for (const auto& file : fs::directory_iterator(shard)) {
        check(stop);
        const auto name = file.path().filename().generic_string();
        if (name.size() != 69 || !name.starts_with(prefix) || !name.ends_with(".webp") ||
            !hex_name(std::string_view(name).substr(0, 64), 64) || !regular(file.path(), paths::NodeKind::file))
          continue;
        std::error_code ec;
        const auto bytes = file.file_size(ec);
        if (ec) continue;
        subtotal += bytes;
        if (candidates) {
          const auto used = file.last_write_time(ec);
          if (!ec) candidates->push_back({used, file.path(), bytes});
        }
      }
      sizes[prefix] = {stamp, subtotal};
      total += subtotal;
    }
    return total;
  };
  if (scan(nullptr) <= limit) return;
  std::vector<File> files;
  auto total = scan(&files);
  std::sort(files.begin(), files.end(),
            [](const File& a, const File& b) { return a.used == b.used ? a.path < b.path : a.used < b.used; });
  for (const auto& f : files) {
    if (total <= limit || stop.stop_requested()) break;
    std::error_code ec;
    if (regular(f.path.parent_path(), paths::NodeKind::directory) && regular(f.path, paths::NodeKind::file) &&
        fs::last_write_time(f.path, ec) == f.used && !ec && fs::remove(f.path, ec)) {
      total -= f.size;
      sizes.erase(f.path.parent_path().filename().generic_string());
    }
  }
}
bool hit(Thumbnail& out, Bytes bytes, int size) {
  auto decoded = image::read_thumbnail(bytes, size);
  if (!decoded) return false;
  out.pixels = std::move(*decoded);
  out.webp = std::move(bytes);
  out.cache_hit = true;
  return true;
}
bool disk_hit(Thumbnail& out, const fs::path& path, int size) {
  if (!regular(path, paths::NodeKind::file)) return false;
  std::error_code ec;
  if (fs::hard_link_count(path, ec) != 1 || ec) return false;
  auto file = paths::open_source(path);
  if (!file) return false;
  const auto length = (*file)->identity().size;
  // Cache input is untrusted. Bound the read before allocating (hypothesis).
  constexpr std::uint64_t max_encoded = 2 * 1024 * 1024;
  if (length && length <= max_encoded) {
    Bytes bytes(static_cast<std::size_t>(length));
    auto read = (*file)->read_at(0, bytes);
    if (!read || *read != bytes.size()) return false;
    if (hit(out, std::move(bytes), size)) {
      file->reset();
      fs::last_write_time(path, fs::file_time_type::clock::now(), ec);
      return true;
    }
  }
  file->reset();
  fs::remove(path, ec);
  return false;
}
}  // namespace

std::string CatalogSession::picture_key(image::Project type, const std::string& sha, int edge) {
  const char* format = type == image::Project::blender ? "blend" : type == image::Project::lychee ? "lys" :
                       type == image::Project::gcode ? "gcode" : "3mf";
  return cache_key(std::string("project-picture-v1:")+format+":"+sha+":"+std::to_string(edge));
}

bool CatalogSession::load_cached(Thumbnail& out, int size, std::stop_token stop) {
  const auto cached =
      std::find_if(memory_.begin(), memory_.end(), [&](const auto& item) { return item.first == out.key; });
  if (cached != memory_.end() && hit(out, cached->second, size)) {
    memory_.splice(memory_.begin(), memory_, cached);
    return true;
  }
  const auto folder = library_.root() / ".am/cache/thumbs";
  const auto path = folder / out.key.substr(0, 2) / (out.key + ".webp");
  const bool disk = options_.disk_cache && options_.disk_bytes && prepare(library_.root(), path.parent_path());
  if (disk && disk_hit(out, path, size)) {
    if (shard_sizes_.empty()) {
      try {
        trim(folder, options_.disk_bytes, stop, shard_sizes_);
      } catch (const fs::filesystem_error&) {
        // A concurrent eviction must not invalidate a completed read.
      }
    }
    check(stop);
    return true;
  }
  return false;
}

void CatalogSession::encode_and_cache(Thumbnail& out, const image::Raster& pixels, int size, std::stop_token stop) {
  out.webp = take(image::encode_thumbnail(pixels));
  // Return the same pixels on cache misses and hits, including lossy rounding.
  out.pixels = take(image::read_thumbnail(out.webp, size));
  check(stop);
  const auto folder = library_.root() / ".am/cache/thumbs";
  const auto path = folder / out.key.substr(0, 2) / (out.key + ".webp");
  const bool disk = options_.disk_cache && options_.disk_bytes && prepare(library_.root(), path.parent_path());
  bool stored = false;
  if (disk) {
    try {
      if (out.webp.size() <= options_.disk_bytes) {
        auto result = publish(path, out.webp);
        stored = result || (result.error().code == Errc::conflict && regular(path, paths::NodeKind::file));
      }
      shard_sizes_.erase(out.key.substr(0, 2));
      trim(folder, options_.disk_bytes, stop, shard_sizes_);
    } catch (const fs::filesystem_error&) {
      // A disappearing or inaccessible cache cannot invalidate the image.
    }
  }
  if (!stored && out.webp.size() <= options_.memory_bytes) {
    while (memory_used_ > options_.memory_bytes - out.webp.size()) {
      memory_used_ -= memory_.back().second.size();
      memory_.pop_back();
    }
    memory_.emplace_front(out.key, out.webp);
    memory_used_ += out.webp.size();
  }
  check(stop);
}

#ifdef AM_WITH_RENDER3D
namespace {
std::string model_key(const catalog::query::ModelSource& file, int edge) {
  return cache_key("model-thumb-v2:" + file.sha256 + ":" + file.axis.effective + ":" + std::to_string(edge));
}
}  // namespace

Result<std::optional<ModelThumbnail>> CatalogSession::model_thumbnail(
    std::string_view id, std::string_view manifest, int edge, std::stop_token stop) {
  try {
    check(stop);
    if (edge != 256 && edge != 512) return failure(Errc::invalid_argument, "am.query.invalid_value");
    auto sources = take(model_sources(id, stop));
    if (manifest != sources.manifest_sha256) return failure(Errc::conflict, "am.conflict");
    if (sources.files.empty()) return std::optional<ModelThumbnail>{};
    ModelThumbnail result{{library_id(), std::string(id)}, std::move(sources.files.front()),
                          std::move(sources.manifest_sha256), edge, {}};
    auto& out = result.cached;
    out.file_id = result.file.id;
    out.key = model_key(result.file, edge);
    load_cached(out, edge, stop);
    check(stop);
    return std::optional<ModelThumbnail>{std::move(result)};
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure(Errc::internal, "am.catalog.error");
  }
}

Result<Thumbnail> CatalogSession::store_model_thumbnail(const ModelThumbnail& request, const image::Raster& pixels,
                                                       std::stop_token stop) {
  try {
    check(stop);
    const auto size = request.edge;
    if ((size != 256 && size != 512) || pixels.width != size || pixels.height != size)
      return failure(Errc::invalid_argument, "am.query.invalid_value");
    if (request.ref.library_id != library_id()) return failure(Errc::conflict, "am.conflict");
    const auto sources = take(model_sources(request.ref.asset_id, stop));
    if (sources.manifest_sha256 != request.manifest_sha256 || sources.files.empty())
      return failure(Errc::conflict, "am.conflict");
    const auto& file = sources.files.front();
    if (file.id != request.file.id || file.sha256 != request.file.sha256 ||
        file.axis.effective != request.file.axis.effective)
      return failure(Errc::conflict, "am.conflict");
    Thumbnail out;
    out.file_id = file.id;
    out.key = model_key(file, size);
    check(stop);
    encode_and_cache(out, pixels, size, stop);
    return out;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure(Errc::internal, "am.catalog.error");
  }
}
#endif

Result<Thumbnail> CatalogSession::thumbnail(std::string_view id, int size, std::stop_token stop) {
  if (size != 256 && size != 512) return failure(Errc::invalid_argument, "am.query.invalid_value");
  return read_image(id, {}, size, true, stop);
}
Result<Thumbnail> CatalogSession::file_thumbnail(std::string_view id, std::string_view file, std::stop_token stop) {
  if (file.empty()) return failure(Errc::invalid_argument, "am.query.invalid_value");
  return read_image(id, file, 512, true, stop);
}
Result<Thumbnail> CatalogSession::image_file(std::string_view id, std::string_view file, int size, std::stop_token stop) {
  if (file.empty()) return failure(Errc::invalid_argument, "am.query.invalid_value");
  return read_image(id, file, size, false, stop);
}
Result<Thumbnail> CatalogSession::read_image(std::string_view id, std::string_view selected, int size,
                                             bool thumb, std::stop_token stop, bool gui) {
  try {
    check(stop);
    if (size < 1) return failure(Errc::invalid_argument, "am.query.invalid_value");
    if (!image::available()) return failure(Errc::unsupported, "am.features.unsupported_build");
    const auto sources = take(reader_.preview_sources(id, {stop, {}}));
    auto snapshot = take(library_.assets().snapshot(repository::AssetRef{library_id(), std::string(id)}, true));
    if (snapshot.base().manifest_sha256 != sources.manifest_sha256)
      return failure(Errc::conflict, "am.conflict").for_asset(std::string(id));
    std::unordered_map<std::string_view, const asset_zip::EntryInfo*> entries;
    for (const auto& entry : snapshot.archive().entries()) entries.emplace(entry.raw_name, &entry);
    asset_zip::ReadBudget budget{UINT64_MAX};
    Thumbnail out;
#ifdef AM_PROJECT_PICTURES
    const auto projects = gui ? take(detail::project_files(snapshot.manifest(),stop)) : detail::ProjectFiles{};
    out.has_projects = !projects.empty();
#else
    (void)gui;
#endif
    std::string first_key;
    bool unsupported = false, too_large = false, decode_failed = false;
    for (const auto& file : sources.files) {
      check(stop);
      if (!selected.empty() && file.id != selected) continue;
#ifdef AM_PROJECT_PICTURES
      if (projects.contains(file.id)) continue;
#endif
      auto it = entries.find(file.path);
      if (it == entries.end()) return failure(Errc::corrupt_data, "am.features.source_changed");
      const auto& entry = *it->second;
      auto stream = take(snapshot.archive().open_entry(entry.index, budget, true));
      std::array<std::byte, 128> header;
      std::size_t used = 0;
      while (used < header.size()) {
        const auto n = take(stream.read(std::span(header).subspan(used)));
        if (!n) break;
        used += n;
      }
      const auto signature = std::span(header).first(used);
      if (!image::supports_thumbnail(signature)) {
        unsupported |= image::recognizes(signature);
        continue;
      }
      out.file_id = file.id;
      if (thumb) {
        out.key = cache_key("thumb-v1:" + file.sha256 + ":" + std::to_string(size));
        if (first_key.empty()) first_key = out.key;
        if (load_cached(out, size, stop)) return out;
      }
      if (entry.uncompressed_size > options_.limits.max_bytes || entry.uncompressed_size > INT_MAX) {
        too_large = true;
        continue;
      }
      Bytes bytes(static_cast<std::size_t>(entry.uncompressed_size));
      if (used > bytes.size()) return failure(Errc::corrupt_data, "am.features.source_changed");
      std::copy(signature.begin(), signature.end(), bytes.begin());
      while (used < bytes.size()) {
        check(stop);
        const auto n =
            take(stream.read(std::span(bytes).subspan(used, std::min<std::size_t>(65536, bytes.size() - used))));
        if (!n) break;
        used += n;
      }
      if (used != bytes.size() || take(stream.read(header)) != 0)
        return failure(Errc::corrupt_data, "am.features.source_changed");
      const auto verification = stream.verification();
      if (!verification || !verification->sha256 || hex(*verification->sha256) != file.sha256)
        return failure(Errc::corrupt_data, "am.features.source_changed");
      if (!thumb) {
        auto full = take(image::raster(bytes, size, options_.limits, stop));
        check(stop);
        out.reason = std::move(full.reason);
        out.pixels = std::move(full.pixels);
        return out;
      }
      auto reduced = take(image::reduce(bytes, size, options_.limits, stop));
      if (reduced.reason == "unsupported") {
        unsupported = true;
        continue;
      }
      if (reduced.reason == "too_large" || reduced.reason == "decode_failed") {
        too_large |= reduced.reason == "too_large";
        decode_failed |= reduced.reason == "decode_failed";
        continue;
      }
      if (!reduced.reason.empty()) {
        out.reason = std::move(reduced.reason);
        return out;
      }
      check(stop);
      encode_and_cache(out, reduced.pixels, size, stop);
      return out;
    }
    out.manifest_sha256 = sources.manifest_sha256;
    out.file_id.clear();
    out.key = std::move(first_key);
    out.reason = decode_failed ? "decode_failed" : too_large ? "too_large" : unsupported ? "unsupported" : "no_image";
    return out;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return failure(Errc::resource_exhausted, "am.catalog.out_of_memory");
  } catch (...) {
    return failure(Errc::internal, "am.catalog.error");
  }
}

Result<AssetOutcome> thumbnail_library(const fs::path& root, const std::string& asset_id, int size, const fs::path& out,
                                       std::stop_token stop) {
  try {
    auto session = take(CatalogSession::open(root, {}, stop));
    auto result = take(session.thumbnail(asset_id, size, stop));
    AssetOutcome answer;
    if (!out.empty() && result.reason.empty()) {
      auto target = fs::absolute(out);
      take(storage::exporting::validate_target(fs::absolute(root), target.parent_path()));
      if (target.filename().empty() || target.filename() == "." || target.filename() == "..")
        return failure(Errc::invalid_argument, "am.commit.invalid_path");
      auto published = take(publish(target, result.webp));
      if (!published.durable) answer.diagnostics.push_back(storage::fs::publish_not_durable_warning(target));
      if (published.cleanup_warning) answer.diagnostics.push_back(*published.cleanup_warning);
    }
    answer.value = {{"asset_id", asset_id},
                    {"library_id", session.library_id()},
                    {"size", size},
                    {"file_id", result.reason.empty() ? Json(result.file_id) : Json(nullptr)},
                    {"reason", result.reason.empty() ? Json(nullptr) : Json(result.reason)},
                    {"key", result.key.empty() ? Json(nullptr) : Json(result.key)},
                    {"cache_hit", result.cache_hit}};
    return answer;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return failure(Errc::resource_exhausted, "am.catalog.out_of_memory");
  } catch (...) {
    return failure(Errc::io_error, "am.io_error");
  }
}
}  // namespace am::application
