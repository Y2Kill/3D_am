#include "am/application/library_list.hpp"

#include <algorithm>
#include <sstream>
#include <fstream>
#include <toml++/toml.hpp>
#include "am/foundation/uuid.hpp"
#include "am/storage/library/library.hpp"

namespace am::application {
namespace {
namespace fs = std::filesystem;
using catalog::query::LibraryRef;

std::string utf8(const fs::path& path) {
  auto bytes = path.generic_u8string();
  return {bytes.begin(), bytes.end()};
}
Error invalid() {
  return Error::make(Errc::corrupt_data, "Invalid library list").id("am.corrupt_data");
}
Result<void> insert(LibraryList& list, LibraryRef entry, bool move) {
  auto found = list.entries.end();
  for (auto it = list.entries.begin(); it != list.entries.end(); ++it) {
    if (it->library_id == entry.library_id) {
      if (!move && it->path != entry.path)
        return Error::make(Errc::conflict, "Duplicate library", utf8(it->path) + " | " + utf8(entry.path))
            .id("am.query.duplicate_library").for_library(entry.library_id);
      found = it;
    } else if (it->path == entry.path) {
      return Error::make(Errc::conflict, "Wrong library", utf8(entry.path))
          .id("am.query.wrong_library").for_library(it->library_id);
    }
  }
  if (found != list.entries.end()) *found = std::move(entry);
  else if (move) return Error::make(Errc::not_found, "Unknown library").id("am.library.not_found");
  else list.entries.push_back(std::move(entry));
  return {};
}
}  // namespace

Result<void> LibraryList::connect(const library::Library& lib) {
  try {
    return insert(*this, {lib.config().library_id, fs::absolute(lib.root()).lexically_normal(), lib.config().name}, false);
  } catch (...) { return invalid(); }
}
Result<void> LibraryList::relocate(std::string_view expected, const library::Library& lib) {
  try {
    if (expected != lib.config().library_id)
      return Error::make(Errc::conflict, "Wrong library", utf8(lib.root()))
          .id("am.query.wrong_library").for_library(std::string(expected));
    return insert(*this, {std::string(expected), fs::absolute(lib.root()).lexically_normal(), lib.config().name}, true);
  } catch (...) { return invalid(); }
}
bool LibraryList::disconnect(std::string_view id) {
  auto it = std::ranges::find(entries, id, &LibraryRef::library_id);
  if (it == entries.end()) return false;
  entries.erase(it);
  return true;
}

Result<LibraryList> load_libraries(const fs::path& config_dir) {
  try {
    auto loc = user_config_dir({}, config_dir);
    if (!loc) return loc.error();
    const auto file = loc->directory / "libraries.toml";
    if (!fs::exists(file)) return LibraryList{};
    std::ifstream input(file, std::ios::binary);
    if (!input) return Error::make(Errc::io_error, "Cannot read library list").id("am.io_error");
    return parse_libraries(*loc, std::string(std::istreambuf_iterator<char>(input), {}));
  } catch (...) { return Error::make(Errc::io_error, "Cannot load library list").id("am.io_error"); }
}

Result<LibraryList> parse_libraries(const ConfigLocation& loc, std::string_view text) {
  try {
    UserConfig current;
    auto parsed = parse_config(ConfigFile::libraries, text, current);
    if (!parsed) return parsed.error();
    auto resolve = [&](const fs::path& path) { return (loc.executable_dir / path).lexically_normal(); };
    LibraryList list;
    list.entries.push_back({current.library_id, resolve(current.library_path), {}});
    auto doc = toml::parse(text);
    auto warn = [&](std::size_t index) {
      list.warnings.push_back(Error::make(Errc::corrupt_data, "Invalid connected entry", std::to_string(index))
          .id("am.query.invalid_connection").with_severity(Severity::warning));
    };
    if (auto array = doc["connected"].as_array()) {
      std::size_t index = 0;
      for (const auto& node : *array) {
        ++index;
        const auto* table = node.as_table();
        if (!table) { warn(index); continue; }
        const auto id = (*table)["library_id"].value_or(std::string{});
        const auto uuid = Uuid::parse_canonical(id);
        const auto name = (*table)["name"].value<std::string>();
        const auto path = (*table)["path"].value_or(std::string{});
        if (!uuid || uuid->version() != 7 || (uuid->bytes()[8] & 0xc0) != 0x80 || !name ||
            path.empty() || path.find('\0') != path.npos) {
          warn(index);
          continue;
        }
        auto added = insert(list, {id, resolve(std::u8string(path.begin(), path.end())), *name}, false);
        if (!added) {
          auto error = added.error();
          error.severity = Severity::warning;
          list.warnings.push_back(std::move(error));
        }
      }
    } else if (doc.contains("connected")) warn(0);
    return list;
  } catch (...) { return invalid(); }
}

Result<std::string> format_libraries(const ConfigLocation& loc, const LibraryList& list, std::string_view previous) {
  try {
    if (list.entries.empty()) return std::string{};
    UserConfig current;
    current.library_id = list.entries.front().library_id;
    auto path = stored_library_path(loc, list.entries.front().path);
    if (!path) return path.error();
    current.library_path = *path;
    auto text = format_config(ConfigFile::libraries, current, previous);
    if (!text) return text.error();
    auto doc = toml::parse(*text);
    toml::array connected;
    for (std::size_t i = 1; i < list.entries.size(); ++i) {
      const auto& ref = list.entries[i];
      path = stored_library_path(loc, ref.path);
      if (!path) return path.error();
      toml::table entry;
      if (const auto* old = doc["connected"].as_array()) {
        for (const auto& node : *old)
          if (node.is_table() && (*node.as_table())["library_id"] == ref.library_id) { entry = *node.as_table(); break; }
      }
      entry.is_inline(false);
      entry.insert_or_assign("library_id", ref.library_id);
      entry.insert_or_assign("path", utf8(*path));
      entry.insert_or_assign("name", ref.name);
      connected.push_back(std::move(entry));
    }
    doc.erase("connected");
    if (!connected.empty()) doc.insert("connected", std::move(connected));
    std::ostringstream result;
    result << doc << '\n';
    return result.str();
  } catch (...) { return invalid(); }
}
}  // namespace am::application
