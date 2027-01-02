#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>
#include <map>

#include "am/application/asset_service.hpp"
#ifdef AM_WITH_RENDER3D
#include "am/processing/geometry/model.hpp"
#endif
#include "am/processing/image/project.hpp"
#include "am/services/catalog/query.hpp"
#include "am/storage/library/library.hpp"

namespace am::application {
struct CatalogOptions {
  image::Limits limits{};
  bool disk_cache = true;
  // Execution hypotheses, pending profile support (ADR-0045).
  std::uint64_t disk_bytes = 512ULL * 1024 * 1024;
  std::uint64_t memory_bytes = 16ULL * 1024 * 1024;
#ifdef AM_WITH_RENDER3D
  geometry::ModelLimits model_limits{};
#endif
};
struct TextPreview {
  std::optional<std::string> utf8;
  bool partial = false;
};
struct Thumbnail {
  std::string file_id, reason, key;
  bool cache_hit = false;
  image::Raster pixels;
  std::vector<std::byte> webp;
  // Identity used when continuing the search after exhausting image candidates.
  std::string manifest_sha256;
  bool has_projects = false;
};

class ProjectCache;
std::shared_ptr<ProjectCache> make_project_cache();

#ifdef AM_WITH_RENDER3D
struct ModelThumbnail {
  repository::AssetRef ref;
  catalog::query::ModelSource file;
  std::string manifest_sha256;
  int edge;
  Thumbnail cached;
};
#endif

// Single caller at a time. A thumbnail pool opens one session per worker.
// Each method takes a fresh read snapshot. No transaction spans GUI idle time.
class CatalogSession {
 public:
  using Document = catalog::query::Json;
  static Result<CatalogSession> open(const std::filesystem::path&, CatalogOptions = {}, std::stop_token = {});
  Result<Document> page(const Document&, int limit = 100, std::string_view after = {}, std::stop_token = {},
                        bool include_attention = false);
  Result<Document> count(const Document&, std::stop_token = {});
  Result<Document> facets(const Document&, const std::vector<std::string>& fields, int limit = 50,
                          std::stop_token = {});
  Result<Document> info(std::stop_token = {});
  Result<Document> editor_selection(const std::vector<std::string>& ids, std::stop_token stop) {
    return reader_.editor_selection(ids, {stop, {}});
  }
  Result<std::set<std::string>> tag_keys(const std::vector<std::string>& tags, std::stop_token stop) {
    return reader_.tag_keys(tags, {stop, {}});
  }
  Result<Document> view(const std::vector<std::string>& ids, std::stop_token = {});
  Result<Thumbnail> thumbnail(std::string_view asset_id, int size, std::stop_token = {});
  Result<Thumbnail> gui_thumbnail(std::string_view id, int edge, std::stop_token stop) {
    return read_image(id,{},edge,true,stop,true);
  }
#ifdef AM_PROJECT_PICTURES
  // Empty file selects the bounded automatic search for one visible card.
  Result<Thumbnail> project_picture(const repository::AssetRef&, std::string_view file,
      std::string_view manifest, int edge, ProjectCache&, std::stop_token = {});
#endif
  Result<Document> details(const std::string& id, std::stop_token = {});
  Result<catalog::query::ModelSources> model_sources(std::string_view id, std::stop_token stop = {}) {
    return reader_.model_sources(id, {stop, {}});
  }
  Result<TextPreview> text_file(const repository::AssetRef&, std::string_view file,
                               std::string_view manifest, std::stop_token stop = {});
  Result<Thumbnail> file_thumbnail(std::string_view id, std::string_view file, std::stop_token = {});
  Result<Thumbnail> image_file(std::string_view id, std::string_view file, int longest, std::stop_token = {});
#ifdef AM_WITH_RENDER3D
  using ModelProgress = std::function<void(std::uint64_t bytes, std::uint64_t total)>;
  static constexpr bool supports_model(std::string_view type) noexcept {
    return model_axis::supports(type);
  }
  Result<geometry::Mesh> model_file(const repository::AssetRef&, std::string_view file, std::stop_token = {},
                                    const ModelProgress& progress = {}, std::string_view expected_sha256 = {},
                                    std::string_view expected_manifest = {},
                                    std::optional<geometry::ModelLimits> limits = {});
  // Only the catalog continues beyond an unsuccessful image search.
  Result<std::optional<ModelThumbnail>> model_thumbnail(std::string_view id, std::string_view manifest,
                                                        int edge, std::stop_token = {});
  Result<Thumbnail> store_model_thumbnail(const ModelThumbnail&, const image::Raster&, std::stop_token = {});
#endif
  const std::string& library_id() const noexcept { return library_.config().library_id; }

 private:
  bool load_cached(Thumbnail&, int, std::stop_token);
  void encode_and_cache(Thumbnail&, const image::Raster&, int, std::stop_token);
  static std::string picture_key(image::Project, const std::string& sha, int edge);
  Result<Thumbnail> read_image(std::string_view, std::string_view, int, bool, std::stop_token, bool gui = false);
  CatalogSession(library::Library lib, catalog::query::Service reader, CatalogOptions options)
      : library_(std::move(lib)), reader_(std::move(reader)), options_(options) {}
  library::Library library_;
  catalog::query::Service reader_;
  CatalogOptions options_;
  // Recount only shards whose directory entries changed since the last insertion.
  std::map<std::string, std::pair<std::filesystem::file_time_type, std::uintmax_t>> shard_sizes_;
  std::list<std::pair<std::string, std::vector<std::byte>>> memory_;
  std::uint64_t memory_used_ = 0;
};
Result<AssetOutcome> thumbnail_library(const std::filesystem::path& root, const std::string& asset_id, int size,
                                       const std::filesystem::path& out, std::stop_token = {});
}  // namespace am::application
