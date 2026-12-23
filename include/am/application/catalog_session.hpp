#pragma once

#include <list>
#include <map>

#include "am/application/asset_service.hpp"
#include "am/processing/image/thumbnail.hpp"
#include "am/services/catalog/query.hpp"
#include "am/storage/library/library.hpp"

namespace am::application {
struct CatalogOptions {
  image::Limits limits{};
  bool disk_cache = true;
  // Execution hypotheses, pending profile support (ADR-0045).
  std::uint64_t disk_bytes = 512ULL * 1024 * 1024;
  std::uint64_t memory_bytes = 16ULL * 1024 * 1024;
};
struct Thumbnail {
  std::string file_id, reason, key;
  bool cache_hit = false;
  image::Raster pixels;
  std::vector<std::byte> webp;
};

// Single caller at a time. A thumbnail pool opens one session per worker.
// Each method takes a fresh read snapshot. No transaction spans GUI idle time.
class CatalogSession {
 public:
  using Document = catalog::query::Json;
  static Result<CatalogSession> open(const std::filesystem::path&, CatalogOptions = {}, std::stop_token = {});
  Result<Document> page(const Document&, int limit = 100, std::string_view after = {}, std::stop_token = {});
  Result<Document> count(const Document&, std::stop_token = {});
  Result<Document> facets(const Document&, const std::vector<std::string>& fields, int limit = 50,
                          std::stop_token = {});
  Result<Document> info(std::stop_token = {});
  Result<Document> editor_selection(const std::vector<std::string>& ids, std::stop_token stop) {
    return reader_.editor_selection(ids, {stop, {}});
  }
  Result<Document> view(const std::vector<std::string>& ids, std::stop_token = {});
  Result<Thumbnail> thumbnail(std::string_view asset_id, int size, std::stop_token = {});
  Result<Document> details(const std::string& id, std::stop_token = {});
  Result<Thumbnail> file_thumbnail(std::string_view id, std::string_view file, std::stop_token = {});
  Result<Thumbnail> image_file(std::string_view id, std::string_view file, int longest, std::stop_token = {});
  const std::string& library_id() const noexcept { return library_.config().library_id; }

 private:
  Result<Thumbnail> read_image(std::string_view, std::string_view, int, bool, std::stop_token);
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
