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
Result<Json> inventory(library::Library& library, const FeatureOptions& options, catalog::Catalog* catalog) {
  try {
    if (catalog && !image::available()) return error(Errc::unsupported, "am.features.unsupported_build");
    auto db = db::Connection::borrow(library.database(library::DatabaseKind::index));
    std::vector<std::string> assets;
    {
      auto q = take(
          db.prepare("SELECT asset_id FROM assets WHERE in_trash=0 AND health IN ('ok','warn') ORDER BY asset_id"));
      while (take(q.step()) == db::Step::row) {
        const auto id = take(q.text(0));
        if (options.assets.empty() ||
            std::find(options.assets.begin(), options.assets.end(), id) != options.assets.end())
          assets.push_back(id);
      }
    }
    for (const auto& selected : options.assets)
      if (std::find(assets.begin(), assets.end(), selected) == assets.end())
        return error(Errc::not_found, "am.match.asset_not_found");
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
    std::vector<db::ImageFeature> pending;
    std::set<std::string> attempted;
    auto flush = [&] {
      if (!pending.empty()) {
        take(cache->put(pending));
        pending.clear();
      }
    };
    std::uint64_t done = 0;
    for (const auto& id : assets) {
      cancel(options.stop);
      {
        auto opened_snapshot = library.assets().snapshot({library.config().library_id, id});
        if (!opened_snapshot) {
          if (catalog) return opened_snapshot.error();
          auto missing = take(db.prepare("SELECT count(*) FROM files WHERE asset_id=? AND type_id LIKE 'image.%'"));
          take(missing.bind(1, id));
          take(missing.step());
          const auto n = static_cast<std::uint64_t>(missing.integer(0));
          out["images"] = out["images"].get<std::uint64_t>() + n;
          out["without_features"] = out["without_features"].get<std::uint64_t>() + n;
          continue;
        }
        auto snapshot = std::move(*opened_snapshot);
        const auto manifest = Json::parse(snapshot.manifest_text());
        asset_zip::ReadBudget budget(UINT64_MAX);
        for (const auto& file : manifest.at("files")) {
          cancel(options.stop);
          const auto path = file.at("storage_path").get<std::string>(), sha = file.at("sha256").get<std::string>();
          const auto& entries = snapshot.archive().entries();
          const auto entry =
              std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.utf8_name == path; });
          if (entry == entries.end()) continue;
          auto stream = take(snapshot.archive().open_entry(entry->index, budget, catalog != nullptr));
          std::array<std::byte, 65536> bytes{};
          const auto first = take(stream.read(std::span(bytes).first(128)));
          if (!image::recognizes(std::span(bytes).first(first))) continue;
          out["images"] = out["images"].get<std::uint64_t>() + 1;
          std::optional<db::ImageFeature> value;
          for (const auto& row : pending)
            if (row.sha256 == sha) value = row;
          if (!value && cache) {
            auto found = cache->get(sha);
            if (found)
              value = std::move(*found);
            else if (catalog)
              return found.error();
          }
          if (!catalog) {
            auto indexed = take(db.prepare(
                "SELECT phash,dhash,w,h FROM image_hashes WHERE asset_id=? AND ref=? AND sha256=? AND algo_ver=1"));
            take(indexed.bind(1, id));
            take(indexed.bind(2, file.at("id").get<std::string>()));
            take(indexed.bind(3, sha));
            if (take(indexed.step()) == db::Step::row)
              value = db::ImageFeature{sha,
                                       "ok",
                                       indexed.integer(2),
                                       indexed.integer(3),
                                       std::bit_cast<std::uint64_t>(indexed.integer(0)),
                                       std::bit_cast<std::uint64_t>(indexed.integer(1))};
            else if (value && value->status == "ok")
              value.reset();
          }
          if (value && (!catalog || value->status == "ok" || !options.retry_failed || attempted.contains(sha)))
            out["cache_hits"] = out["cache_hits"].get<std::uint64_t>() + 1;
          else if (catalog) {
            attempted.insert(sha);
            image::Stream collector(options.limits);
            take(collector.write(std::span(bytes).first(first)));
            for (;;) {
              cancel(options.stop);
              const auto n = take(stream.read(bytes));
              if (!n) break;
              take(collector.write(std::span(bytes).first(n)));
            }
            // Even a negative cache entry must be keyed by verified content. The collector
            // stops retaining input at the byte limit while the stream still verifies SHA/CRC.
            const auto verification = stream.verification();
            if (!verification || !verification->sha256 || digest(*verification->sha256) != sha)
              return error(Errc::corrupt_data, "am.features.source_changed");
            if (options.on_decode) options.on_decode();
            const auto features = take(collector.finish());
            value = db::ImageFeature{sha, features.status, features.w, features.h, features.phash, features.dhash};
            pending.push_back(*value);
            out["decoded"] = out["decoded"].get<std::uint64_t>() + 1;
            // 128 images = at most 256 rows, a hypothesis rather than a normative batch limit.
            if (pending.size() >= 128) flush();
          }
          const auto key = value && value->status == "ok" ? "with_features" : "without_features";
          out[key] = out[key].get<std::uint64_t>() + 1;
          if (value && value->status != "ok") out[value->status] = out[value->status].get<std::uint64_t>() + 1;
        }
      }
      if (catalog) {
        flush();
        take(catalog->refresh(id));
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
