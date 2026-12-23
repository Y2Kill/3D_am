#include "am/services/export/selection.hpp"

#include <set>
#include <unordered_map>
#include "am/domain/manifest/original_paths.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/services/export/names.hpp"

namespace am::exporting {
Result<std::vector<std::size_t>> select_files(const manifest::ManifestDocument& document,
                                             std::span<const Preset> presets,
                                             std::span<const std::string> file_ids) {
  try {
    const auto& manifest = document.known();
    const auto& files = manifest.at("files");
    std::set<std::string, std::less<>> current, requested(file_ids.begin(), file_ids.end()), previews;
    for (const auto& file : files) current.insert(file.at("id").get<std::string>());
    for (const auto& id : requested) if (!current.contains(id))
      return Error::make(Errc::invalid_argument, "Unknown current FileID", id)
          .in("services.export").id("am.export.file_unknown");
    if (manifest.contains("previews"))
      for (const auto& preview : manifest.at("previews").at("items"))
        previews.insert(preview.at("file_id").get<std::string>());
    std::vector<std::size_t> result;
    for (std::size_t index = 0; index < files.size(); ++index) {
      const auto& file = files[index];
      const auto& id = file.at("id").get_ref<const std::string&>();
      std::optional<std::string_view> type;
      if (file.contains("type")) type = file.at("type").at("id").get_ref<const std::string&>();
      const auto value = categories(type, file.at("storage_path").get_ref<const std::string&>());
      if (requested.contains(id) || selected(value, previews.contains(id), presets)) result.push_back(index);
    }
    if (result.empty())
      return Error::make(Errc::invalid_argument, "Export selection is empty")
          .in("services.export").id("am.export.selection_empty");
    return result;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Export selection allocation failed")
        .in("services.export").id("am.export.out_of_memory");
  } catch (const std::exception& exception) {
    return Error::make(Errc::corrupt_data, "Invalid source manifest", exception.what())
        .in("services.export").id("am.export.source_invalid");
  }
}

Result<std::vector<OutputPath>> output_paths(const manifest::ManifestDocument& document,
                                             std::span<const std::size_t> selection,
                                             bool write_manifest) {
  try {
    auto originals = manifest::original_paths(document);
    if (!originals) return originals.error();
    const auto& files = document.known().at("files");
    std::vector<OutputPath> result;
    result.reserve(selection.size());
    std::set<std::string> used;
    if (write_manifest) used.insert("manifest.json");
    // Reserve folders before leaves. Store just the deepest directory per path:
    // every prefix ending in '/' is also reserved, even for very deep inputs.
    std::set<std::string> directories;
    for (auto index : selection) {
      const auto& original = originals->at(files.at(index).at("id").get_ref<const std::string&>()).path;
      auto parts = paths::sanitized_components(original);
      std::string relative;
      for (std::size_t i = 0; i < parts.size(); ++i) {
        auto component = output_component(std::move(parts[i]));
        if (i == 0 && parts.size() > 1 && write_manifest && unicode::path_collision_key(component) == "manifest.json")
          component = output_component(component, 2);
        relative += component;
        if (i + 1 < parts.size()) relative += '/';
      }
      const auto slash = relative.rfind('/');
      if (slash != std::string::npos)
        directories.insert(unicode::path_collision_key(std::string_view(relative).substr(0, slash + 1)));
      const bool renamed = relative != original;
      result.push_back({std::move(relative), renamed});
    }
    const auto reserve_file = [&](const std::string& key) {
      const auto prefix = key + '/';
      const auto folder = directories.lower_bound(prefix);
      if (folder != directories.end() && folder->starts_with(prefix)) return false;
      return used.insert(key).second;
    };
    std::unordered_map<std::string, std::size_t> ordinals;
    for (auto& item : result) {
      auto& path = item.relative;
      const auto key = unicode::path_collision_key(path);
      if (!reserve_file(key)) {
        const auto start = path.rfind('/') + 1;
        const auto name = path.substr(start);
        auto& ordinal = ordinals[key];
        if (!ordinal) ordinal = 1;
        do {
          path.replace(start, std::string::npos, output_component(name, ++ordinal));
        } while (!reserve_file(unicode::path_collision_key(path)));
        item.renamed = true;
      }
      auto check = paths::check_container_path(path, paths::ContainerPathProfile::plain);
      if (!check) return check.error();
    }
    return result;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Output path allocation failed").id("am.export.out_of_memory");
  } catch (const std::exception& e) {
    return Error::make(Errc::corrupt_data, "Invalid source manifest", e.what()).id("am.export.source_invalid");
  }
}
}  // namespace am::exporting
