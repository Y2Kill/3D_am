#pragma once
#include <map>
#include <unordered_map>

#include "am/jobs/executor.hpp"
#include "am/processing/image/image.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/match/match.hpp"
#include "am/storage/db/feature_cache.hpp"

namespace am::match {
struct FeatureOptions {
  std::vector<std::string> assets;
  image::Limits limits;
  bool retry_failed = false;
  std::stop_token stop;
  std::function<void(std::uint64_t, std::uint64_t)> progress;
  // Request-local observation; tests verify that cache hits never decode.
  std::function<void()> on_decode;
};
Result<Json> build_features(catalog::Catalog&, const FeatureOptions& = {});
Result<Json> feature_status(library::Library&);
Result<void> register_feature_job(jobs::HandlerRegistry&, catalog::Catalog&, std::string device);
Json image_value(const image::Features&);
// Successful cached features read once per indexer pass (rebuild/sync) instead of per asset.
struct FeatureSnapshot {
  std::unordered_map<std::string, db::ImageFeature> ok;
};
// nullopt when the cache is absent or unreadable; the projection is then empty, as before.
std::optional<FeatureSnapshot> load_feature_snapshot(const std::filesystem::path& root);
std::vector<db::IndexedImage> cached_images(const FeatureSnapshot&, const std::vector<db::IndexedFile>&);
std::vector<db::IndexedImage> cached_images(const std::filesystem::path&, const std::vector<db::IndexedFile>&);
Result<std::map<std::string, Json>> visual_matches(sqlite3*, const std::vector<std::pair<std::string, std::uint64_t>>&,
                                                   const Options&, std::string_view source_asset = {},
                                                   bool external = false);
}  // namespace am::match
