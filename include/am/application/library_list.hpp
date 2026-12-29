#pragma once
#include "am/application/user_config.hpp"
#include "am/services/catalog/libraries.hpp"

namespace am::library {
class Library;
}
namespace am::application {
// The first entry is current. Paths in memory are absolute. Only the settings
// writer persists changes, using the same atomic replacement as other settings.
struct LibraryList {
  std::vector<catalog::query::LibraryRef> entries;
  std::vector<Error> warnings;

  Result<void> connect(const library::Library&);
  Result<void> relocate(std::string_view expected_id, const library::Library&);
  bool disconnect(std::string_view id);
};
Result<LibraryList> load_libraries(const std::filesystem::path& config_dir = {});
Result<LibraryList> parse_libraries(const ConfigLocation&, std::string_view text);
// An empty result means that the last entry was disconnected. Remove the file.
Result<std::string> format_libraries(const ConfigLocation&, const LibraryList&, std::string_view previous = {});
}  // namespace am::application
