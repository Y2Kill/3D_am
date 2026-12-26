#pragma once
#include "am/services/catalog/libraries.hpp"

namespace am::application {
struct FindOptions {
  std::optional<catalog::query::Json> structure;
  std::string text, sort, after;
  int limit = 100;
  bool print = false, count = false;
  std::vector<std::string> facets;
  std::optional<std::vector<catalog::query::LibraryRef>> libraries;
};
Result<catalog::query::Json> find_library(const std::filesystem::path&, const FindOptions&, std::stop_token = {});
}  // namespace am::application
