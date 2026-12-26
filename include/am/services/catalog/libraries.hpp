#pragma once
#include <filesystem>
#include <string>

namespace am::catalog::query {
struct LibraryRef {
  std::string library_id;  // Empty only for an explicit path without a saved identity.
  std::filesystem::path path;
  std::string name;
};
}  // namespace am::catalog::query
