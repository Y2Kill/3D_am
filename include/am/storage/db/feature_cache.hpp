#pragma once
#include <vector>

#include "am/storage/db/sqlite.hpp"

namespace am::db {
struct ImageFeature {
  std::string sha256, status;
  std::int64_t w = 0, h = 0;
  std::uint64_t phash = 0, dhash = 0;
};
class FeatureCache {
 public:
  static Result<FeatureCache> open(const std::filesystem::path&, bool writable = false);
  Result<std::optional<ImageFeature>> get(std::string_view) const;
  // Every complete successful v1 row pair, for one-pass projections.
  Result<std::vector<ImageFeature>> ok_rows() const;
  Result<void> put(const std::vector<ImageFeature>&);

 private:
  Connection db_;
  explicit FeatureCache(Connection&& db) : db_(std::move(db)) {}
};
}  // namespace am::db
