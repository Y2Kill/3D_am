#include "am/domain/file_types.hpp"
#include "am/services/match/image_features.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace am::match {
namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
Error error(Errc code, const char* id) { return Error::make(code, "Feature operation failed").id(id); }
void cancel(std::stop_token stop) {
  if (stop.stop_requested()) throw error(Errc::cancelled, "am.match.cancelled");
}
std::filesystem::path cache_path(const library::Library& library) {
  return library.root() / ".am/cache/features.sqlite";
}
std::string digest(const asset_zip::Sha256Digest& value) {
  std::string s;
  constexpr char h[] = "0123456789abcdef";
  for (auto b : value) {
    auto n = std::to_integer<unsigned>(b);
    s += h[n >> 4];
    s += h[n & 15];
  }
  return s;
}
struct InventoryAsset {
  std::string id, manifest_sha256;
  bool newer_minor;
};
struct InventoryFile {
  std::string ref, path, sha;
  bool image_type = false, projected = false;
};

// Open a single generation lazily. The name views are owned by that generation.
class AssetInput {
  std::optional<repository::AssetSnapshot> snapshot_;
  std::unordered_map<std::string_view, std::size_t> entries_;
  asset_zip::ReadBudget budget_{UINT64_MAX};
  bool unavailable_ = false;

 public:
  bool open(library::Library& library, const InventoryAsset& asset, bool build) {
    if (snapshot_) return true;
    if (unavailable_) return false;
    auto opened = library.assets().snapshot({library.config().library_id, asset.id});
    if (!opened) {
      if (build) throw opened.error();
      unavailable_ = true;
      return false;
    }
    snapshot_.emplace(std::move(*opened));
    if (snapshot_->base().manifest_sha256 != asset.manifest_sha256)
      throw error(Errc::conflict, "am.conflict").for_asset(asset.id);
    const auto& entries = snapshot_->archive().entries();
    entries_.reserve(entries.size());
    for (const auto& entry : entries) entries_.emplace(entry.utf8_name, entry.index);
    return true;
  }
  std::vector<InventoryFile> snapshot_files() const {
    std::vector<InventoryFile> files;
    for (const auto& file : snapshot_->manifest().known().at("files"))
      files.push_back({file.at("id").get<std::string>(), file.at("storage_path").get<std::string>(),
                       file.at("sha256").get<std::string>()});
    return files;
  }
  // For status only distinguish an image header from a negative probe. Build
  // drains even unrecognized payloads before making a result reusable by SHA.
  db::ImageFeature read(const InventoryFile& file, const FeatureOptions& options, bool build) {
    const auto entry = entries_.find(file.path);
    if (entry == entries_.end()) throw error(Errc::corrupt_data, "am.features.source_changed");
    auto stream = take(snapshot_->archive().open_entry(entry->second, budget_, build));
    std::array<std::byte, 65536> bytes;
    auto header = std::span(bytes).first(128);
    std::size_t used = 0;
    while (used < header.size()) {
      const auto n = take(stream.read(header.subspan(used)));
      if (!n) break;
      used += n;
    }
    const bool recognized = image::recognizes(header.first(used));
    if (!build) return {file.sha, recognized ? "" : "not_image"};
    image::Stream collector(options.limits);
    if (recognized) take(collector.write(header.first(used)));
    while (used == header.size()) {
      cancel(options.stop);
      const auto n = take(stream.read(bytes));
      if (!n) break;
      if (recognized) take(collector.write(std::span(bytes).first(n)));
    }
    const auto verification = stream.verification();
    if (!verification || !verification->sha256 || digest(*verification->sha256) != file.sha)
      throw error(Errc::corrupt_data, "am.features.source_changed");
    if (!recognized) return {file.sha, "not_image"};
    if (options.on_decode) options.on_decode();
    const auto features = take(collector.finish());
    return {file.sha, features.status, features.w, features.h, features.phash, features.dhash};
  }
};

Result<Json> inventory(library::Library& library, const FeatureOptions& options, catalog::Catalog* catalog) {
  try {
    if (take(library.index_requires_rebuild())) return error(Errc::incomplete, "am.catalog.rebuild_required");
    if (catalog && !image::available()) return error(Errc::unsupported, "am.features.unsupported_build");
    auto db = db::Connection::borrow(library.database(library::DatabaseKind::index));
    std::vector<InventoryAsset> assets;
    {
      std::set<std::string> selected(options.assets.begin(), options.assets.end());
      auto q = take(db.prepare("SELECT asset_id,manifest_sha256,health_detail='am.catalog.newer_minor' "
                               "FROM assets WHERE in_trash=0 AND health IN ('ok','warn') ORDER BY asset_id"));
      while (take(q.step()) == db::Step::row) {
        const auto id = take(q.text(0));
        if (options.assets.empty() || selected.erase(id)) assets.push_back({id, take(q.text(1)), q.integer(2) != 0});
      }
      if (!selected.empty()) return error(Errc::not_found, "am.match.asset_not_found");
    }
    auto indexed = take(db.prepare(
        "SELECT f.file_id,f.storage_path,f.sha256,f.type_id,i.ref IS NOT NULL FROM files f "
        "LEFT JOIN image_hashes i ON i.asset_id=f.asset_id AND i.ref=f.file_id AND i.sha256=f.sha256 AND i.algo_ver=1 "
        "WHERE f.asset_id=? ORDER BY f.file_id"));
    std::optional<db::FeatureCache> cache;
    if (catalog || std::filesystem::exists(cache_path(library))) {
      auto opened = db::FeatureCache::open(cache_path(library), catalog != nullptr);
      if (opened)
        cache.emplace(std::move(*opened));
      else if (catalog)
        return opened.error();
    }
    Json out{{"assets", assets.size()}, {"images", 0},      {"with_features", 0},
             {"without_features", 0},   {"unsupported", 0}, {"corrupt", 0},
             {"limit_exceeded", 0},     {"decoded", 0},     {"cache_hits", 0}};
    auto count = [&](const std::string& key) { out[key] = out[key].get<std::uint64_t>() + 1; };
    std::vector<db::ImageFeature> pending;
    std::unordered_map<std::string, std::size_t> positions;
    std::set<std::string> attempted;
    auto flush = [&] {
      if (!pending.empty()) {
        take(cache->put(pending));
        positions.clear();
        pending.clear();
      }
    };
    std::uint64_t done = 0;
    for (const auto& asset : assets) {
      cancel(options.stop);
      AssetInput input;
      std::vector<InventoryFile> files;
      if (asset.newer_minor) {
        if (input.open(library, asset, catalog != nullptr)) files = input.snapshot_files();
      } else {
        // Finish the index read before opening an archive or calling the decoder.
        take(indexed.reset());
        take(indexed.bind(1, asset.id));
        while (take(indexed.step()) == db::Step::row) {
          cancel(options.stop);
          files.push_back({take(indexed.text(0)), take(indexed.text(1)), take(indexed.text(2)),
                           !indexed.is_null(3) && file_types::group(take(indexed.text(3))) == file_types::Class::image,
                           indexed.integer(4) != 0});
        }
      }
      std::vector<db::IndexedImage> projection;
      for (const auto& file : files) {
        cancel(options.stop);
        std::optional<db::ImageFeature> value;
        if (auto it = positions.find(file.sha); it != positions.end())
          value = pending[it->second];
        else if (cache) {
          auto found = cache->get(file.sha);
          if (found)
            value = std::move(*found);
          else if (catalog)
            return found.error();
        }
        if (value && value->status == "not_image") continue;
        const bool retry = catalog && options.retry_failed && value && value->status != "ok" &&
                           !attempted.contains(file.sha);
        if (!value || retry) {
          if (!input.open(library, asset, catalog != nullptr)) {
            // As before, an unknown SHA in an offline ZIP can only be estimated by type.
            if (file.image_type) {
              count("images");
              count("without_features");
            }
            continue;
          }
          value = input.read(file, options, catalog != nullptr);
          if (catalog) {
            positions.emplace(file.sha, pending.size());
            pending.push_back(*value);
            // Hypothesis: 128 results per batch, at most 256 rows.
            if (pending.size() >= 128) flush();
            if (value->status != "not_image") {
              count("decoded");
              if (options.retry_failed && value->status != "ok") attempted.insert(file.sha);
            }
          }
          if (value->status == "not_image") continue;
        } else if (catalog) {
          count("cache_hits");
        }
        count("images");
        if (!catalog) {
          // Only the current index projection is searchable, even on a cache hit.
          if (file.projected)
            value->status = "ok";
          else if (value->status == "ok")
            value->status.clear();
          if (!value->status.empty()) count("cache_hits");
        } else if (value->status == "ok" && !asset.newer_minor) {
          projection.push_back({file.ref, file.sha, std::bit_cast<std::int64_t>(value->phash),
                                std::bit_cast<std::int64_t>(value->dhash), value->w, value->h, 1});
        }
        count(value->status == "ok" ? "with_features" : "without_features");
        if (!value->status.empty() && value->status != "ok") count(value->status);
      }
      if (catalog) {
        flush();
        if (!asset.newer_minor) take(catalog->project_images(asset.id, asset.manifest_sha256, std::move(projection)));
      }
      if (options.progress) options.progress(++done, assets.size());
    }
    cancel(options.stop);
    return out;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error(Errc::resource_exhausted, "am.features.failed");
  } catch (...) {
    return error(Errc::io_error, "am.features.failed");
  }
}
class FeatureJob final : public jobs::JobHandler {
  catalog::Catalog& catalog_;
  std::string device_;

 public:
  FeatureJob(catalog::Catalog& catalog, std::string device) : catalog_(catalog), device_(std::move(device)) {}
  jobs::JobOutcome run(jobs::JobContext& context) override {
    try {
      const auto p = Json::parse(context.record().params_json);
      FeatureOptions options;
      options.assets = p.value("assets", std::vector<std::string>{});
      options.retry_failed = p.value("retry_failed", false);
      options.limits.max_bytes = p.value("max_image_bytes", options.limits.max_bytes);
      options.limits.max_pixels = p.value("max_image_pixels", options.limits.max_pixels);
      options.stop = context.stop();
      options.progress = [&](auto d, auto t) { context.report({d, t, "assets", "features"}); };
      const std::array<jobs::ResourceRequest, 2> requests{
          {{jobs::ResourceKind::read, device_}, {jobs::ResourceKind::cpu, {}}}};
      auto lease = context.acquire(requests);
      if (!lease)
        return lease.error().code == Errc::cancelled ? jobs::JobOutcome::interrupted()
                                                     : jobs::JobOutcome::failure(lease.error());
      auto result = build_features(catalog_, options);
      if (!result)
        return result.error().code == Errc::cancelled ? jobs::JobOutcome::interrupted()
                                                      : jobs::JobOutcome::failure(result.error());
      return jobs::JobOutcome::success(result->dump());
    } catch (const Error& e) {
      return jobs::JobOutcome::failure(e);
    } catch (...) {
      return jobs::JobOutcome::failure(error(Errc::invalid_argument, "am.jobs.params_invalid"));
    }
  }
};
}  // namespace
Json image_value(const image::Features& f) {
  if (!f.recognized) return Json::object();
  return {{"status", f.status}, {"phash", f.phash}, {"dhash", f.dhash}, {"w", f.w}, {"h", f.h}};
}
Result<Json> build_features(catalog::Catalog& catalog, const FeatureOptions& options) {
  return inventory(catalog.library(), options, &catalog);
}
Result<Json> feature_status(library::Library& library) { return inventory(library, {}, nullptr); }
Result<void> register_feature_job(jobs::HandlerRegistry& registry, catalog::Catalog& catalog, std::string device) {
  return registry.add("features.build", [&catalog, device = std::move(device)](const auto&) {
    return std::make_unique<FeatureJob>(catalog, device);
  });
}
Result<FeatureSnapshot> load_feature_snapshot(const std::filesystem::path& root) {
  const auto path = root / ".am/cache/features.sqlite";
  std::error_code ec;
  const bool exists = std::filesystem::exists(path, ec);
  if (ec) return Error::make(Errc::io_error, "Cannot inspect feature cache", ec.message()).id("am.features.cache_invalid");
  if (!exists) return FeatureSnapshot{};
  auto cache = db::FeatureCache::open(path);
  if (!cache) return cache.error();
  auto rows = cache->ok_rows();
  if (!rows) return rows.error();
  FeatureSnapshot out;
  for (auto& row : *rows) {
    auto sha = row.sha256;
    out.ok.emplace(std::move(sha), std::move(row));
  }
  return out;
}
std::vector<db::IndexedImage> cached_images(const FeatureSnapshot& snapshot,
                                            const std::vector<db::IndexedFile>& files) {
  std::vector<db::IndexedImage> out;
  for (const auto& f : files) {
    const auto found = snapshot.ok.find(f.sha256);
    if (found == snapshot.ok.end()) continue;
    const auto& v = found->second;
    out.push_back(
        {f.id, f.sha256, std::bit_cast<std::int64_t>(v.phash), std::bit_cast<std::int64_t>(v.dhash), v.w, v.h, 1});
  }
  return out;
}
std::vector<db::IndexedImage> cached_images(const std::filesystem::path& root,
                                            const std::vector<db::IndexedFile>& files) {
  std::vector<db::IndexedImage> out;
  const auto path = root / ".am/cache/features.sqlite";
  if (!std::filesystem::exists(path)) return out;
  auto cache = db::FeatureCache::open(path);
  if (!cache) return out;
  for (const auto& f : files) {
    auto cached = cache->get(f.sha256);
    if (!cached || !*cached || (**cached).status != "ok") continue;
    const auto& v = **cached;
    out.push_back(
        {f.id, f.sha256, std::bit_cast<std::int64_t>(v.phash), std::bit_cast<std::int64_t>(v.dhash), v.w, v.h, 1});
  }
  return out;
}
}  // namespace am::match
