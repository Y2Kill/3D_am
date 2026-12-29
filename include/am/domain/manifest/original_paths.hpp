#pragma once

#include <unordered_map>
#include "am/domain/manifest/codec.hpp"

namespace am::manifest {
// Source spellings are untrusted. Only '/' separates logical components.
struct OriginalPath {
  std::string path;
  std::vector<std::string> alternatives;
  bool has_entry = false;

  std::string_view name() const {
    return std::string_view(path).substr(path.rfind('/') + 1);
  }
  std::vector<std::string_view> components() const;
};
using OriginalPaths = std::unordered_map<std::string, OriginalPath>;
// Indexed by current FileID. No normalization or filesystem interpretation.
Result<OriginalPaths> original_paths(const ManifestDocument&);
}  // namespace am::manifest
