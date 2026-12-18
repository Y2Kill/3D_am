#pragma once
#include "am/foundation/result.hpp"
#include <filesystem>
#include <map>

namespace am::application {
enum class ConfigSource { explicit_dir, portable, system };
struct ConfigLocation {
  std::filesystem::path directory, executable_dir;
  ConfigSource source = ConfigSource::system;
};
Result<ConfigLocation> user_config_dir(const std::filesystem::path& executable_dir,
                                       const std::filesystem::path& override_dir = {});
// A portable path is relative to the executable, never the process working directory.
Result<std::filesystem::path> stored_library_path(const ConfigLocation&, const std::filesystem::path&);

enum class ConfigFile { ui, libraries, workspaces, keybindings };
inline constexpr int config_version = 1;
struct Workspace {
  std::string state, catalog_view = "cards";
  bool toolbar = true;
};
struct UserConfig {
  std::string theme = "system", active = "Default", last_id, window_geometry;
  std::string library_id;
  std::filesystem::path library_path;
  std::map<std::string, Workspace> spaces;
  std::map<std::string, std::string> keys;
};
// Only the selected file's fields are replaced, after complete validation.
Result<void> parse_config(ConfigFile, std::string_view, UserConfig&);
Result<std::string> format_config(ConfigFile, const UserConfig&, std::string_view previous = {});
}  // namespace am::application
