#include "am/domain/manifest/original_paths.hpp"

#include <stdexcept>

namespace am::manifest {
namespace {
using Json = nlohmann::ordered_json;
const std::string& text(const Json& item, const char* key) {
  return item.at(key).get_ref<const std::string&>();
}
std::string fallback(const Json& file) {
  const auto& path = text(file, "storage_path");
  if (path.starts_with("content/")) {
    const auto slash = path.find('/', 8);
    if (slash != std::string::npos) return path.substr(slash + 1);
  }
  return path;
}
// Mirror append_zip_execution before mapping: sub/pack.tar.zip -> sub/pack.tar/.
std::string directory(std::string path) {
  const auto dot = path.rfind('.');
  if (dot != std::string::npos && dot >= path.rfind('/') + 1) path.resize(dot);
  return path + '/';
}

void collect(const Json& input, OriginalPaths& paths) {
  const auto& entries = input.at("entries");
  const auto& objects = input.at("objects");
  std::unordered_map<std::string, const Json*> parents;
  std::unordered_map<std::string, std::string> prefixes;
  std::size_t roots = 0;
  for (const auto& object : objects) {
    if (object.contains("parent_entry_id"))
      parents.emplace(text(object, "parent_entry_id"), nullptr);
    else
      ++roots;
  }
  if (!parents.empty())
    for (const auto& entry : entries)
      if (auto it = parents.find(text(entry, "id")); it != parents.end()) it->second = &entry;

  struct Link { std::string parent, folder; };
  std::unordered_map<std::string, Link> links;
  for (const auto& object : objects) {
    const auto& id = text(object, "id");
    if (object.contains("parent_entry_id")) {
      const auto* entry = parents.at(text(object, "parent_entry_id"));
      if (!entry) throw std::out_of_range("Missing parent entry");
      links.emplace(id, Link{text(object, "parent_object_id"), directory(text(*entry, "path"))});
    } else if (roots > 1 && (object.at("kind") == "archive" || object.at("kind") == "multivolume_archive")) {
      auto path = object.value("relative_path", text(object, "name"));
      if (object.at("kind") == "multivolume_archive") {
        path.replace(path.rfind('/') + 1, std::string::npos, text(object, "name"));
        if (!path.ends_with(".rar") && !path.ends_with(".7z") && !path.ends_with(".zip")) {
          prefixes[id] = path + '/';
          continue;
        }
      }
      prefixes[id] = directory(std::move(path));
    }
  }
  for (const auto& entry : entries) {
    if (!entry.contains("file_id") || (entry.at("result") != "included" && entry.at("result") != "included_renamed"))
      continue;
    auto it = paths.find(text(entry, "file_id"));
    if (it == paths.end()) continue;  // Historical FileID.
    const auto& object = text(entry, "object_id");
    if (!prefixes.contains(object)) {
      std::vector<const Link*> chain;
      auto current = object;
      while (links.contains(current)) {
        if (chain.size() >= links.size()) throw std::out_of_range("Input cycle");
        const auto& link = links.at(current);
        chain.push_back(&link);
        current = link.parent;
      }
      std::string prefix = prefixes[current];
      for (auto i = chain.rbegin(); i != chain.rend(); ++i) prefix += (*i)->folder;
      prefixes[object] = std::move(prefix);
    }
    auto path = prefixes.at(object) + text(entry, "path");
    auto& result = it->second;
    if (result.has_entry) result.alternatives.push_back(std::move(path));
    else {
      result.path = std::move(path);
      result.has_entry = true;
    }
  }
}
}  // namespace

std::vector<std::string_view> OriginalPath::components() const {
  std::vector<std::string_view> parts;
  std::string_view rest(path);
  for (;;) {
    const auto slash = rest.find('/');
    parts.push_back(rest.substr(0, slash));
    if (slash == rest.npos) return parts;
    rest.remove_prefix(slash + 1);
  }
}

Result<OriginalPaths> original_paths(const ManifestDocument& document) {
  try {
    const auto& doc = document.known();
    OriginalPaths result;
    const auto& files = doc.at("files");
    result.reserve(files.size());
    for (const auto& file : files) result.try_emplace(text(file, "id"));
    if (doc.contains("inputs"))
      for (const auto& input : doc.at("inputs")) collect(input, result);
    for (const auto& file : files) {
      auto& value = result.at(text(file, "id"));
      if (!value.has_entry) value.path = fallback(file);
    }
    return result;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Original path allocation failed").id("am.manifest.out_of_memory");
  } catch (const std::exception& e) {
    return Error::make(Errc::corrupt_data, "Invalid input references", e.what()).id("am.manifest.input_nesting");
  }
}
}  // namespace am::manifest
