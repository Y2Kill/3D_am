#pragma once
#include <stop_token>
#include <optional>
#include <unordered_map>
#include "am/domain/file_types.hpp"
#include "am/domain/manifest/original_paths.hpp"
#include "am/processing/image/project.hpp"

namespace am::application::detail {
using ProjectFiles = std::unordered_map<std::string_view,image::Project>;
inline Result<ProjectFiles> project_files(const manifest::ManifestDocument& doc, std::stop_token stop) {
  ProjectFiles result;
  std::optional<manifest::OriginalPaths> originals;
  for (const auto& file : doc.known().at("files")) {
    if (stop.stop_requested()) return Error::make(Errc::cancelled,"Cancelled").id("am.cancelled");
    const auto& id = file.at("id").get_ref<const std::string&>();
    const auto& path = file.at("storage_path").get_ref<const std::string&>();
    std::string_view type;
    if (file.contains("type")) type = file.at("type").at("id").get_ref<const std::string&>();
    else {
      if (path.starts_with("content/")) type = file_types::from_path(path);
      if (type.empty()) {
        if (!originals) {
          auto names = manifest::original_paths(doc);
          if (!names) return names.error();
          originals = std::move(*names);
        }
        type = file_types::from_path(originals->at(id).name());
        if (type == "3mf" && !path.starts_with("content/")) continue;
      }
    }
    auto kind = image::project_type(type);
#ifndef AM_WITH_RENDER3D
    if (kind == image::Project::three_mf) continue;
#endif
    if (kind != image::Project::none) result.emplace(id,kind);
  }
  return result;
}
}  // namespace am::application::detail
