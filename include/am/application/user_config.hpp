#pragma once
#include "am/foundation/result.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <vector>
#include <optional>

namespace am::application {
enum class ConfigSource { explicit_dir, portable, system };
struct ConfigLocation {
  std::filesystem::path directory, executable_dir;
  ConfigSource source = ConfigSource::system;
};
Result<ConfigLocation> user_config_dir(const std::filesystem::path& executable_dir,
                                       const std::filesystem::path& override_dir = {});
// Empty executable directory selects the running process. No directories are created.
Result<std::filesystem::path> default_state_dir(const std::filesystem::path& executable_dir = {},
                                                const std::filesystem::path& config_dir = {});
Result<std::filesystem::path> default_log_dir(const std::filesystem::path& executable_dir = {},
                                              const std::filesystem::path& config_dir = {});
// A portable path is relative to the executable, never the process working directory.
Result<std::filesystem::path> stored_library_path(const ConfigLocation&, const std::filesystem::path&);

enum class ConfigFile { ui, libraries, workspaces, keybindings, applications };
struct Program {
  std::string id, name, path;
  bool operator==(const Program&) const = default;
};
struct Applications {
  std::vector<Program> programs;
  std::map<std::string, std::vector<std::string>> assignments;
  bool operator==(const Applications&) const = default;
};
std::string application_type(std::string_view extension);
inline constexpr int config_version = 1;
using ThumbnailSizes = std::array<int, 3>;
inline constexpr ThumbnailSizes default_thumbnail_sizes{128, 192, 288};
inline constexpr int min_thumbnail = 96, max_thumbnail = 384;
constexpr bool valid_sizes(const ThumbnailSizes& s) {
  return min_thumbnail <= s[0] && s[0] < s[1] && s[1] < s[2] && s[2] <= max_thumbnail;
}
struct CardFields {
  bool operator==(const CardFields&) const = default;
  bool title = true, formats = true, file_count = true, size = false, tooltips = true;
};
inline constexpr std::array table_heights{32, 64, 96};
using RowHeights = std::array<int, 3>;
// Lower bound of a table row: one line of text at the default font (hypothesis, not measured).
inline constexpr int min_row_height = 24;
constexpr bool valid_heights(const RowHeights& h) {
  return min_row_height <= h[0] && h[0] < h[1] && h[1] < h[2] && h[2] <= max_thumbnail;
}
int workspace_height(std::int64_t pixels, const RowHeights& heights);
struct Workspace {
  std::string state, catalog_view = "cards";
  bool toolbar = true;
  int thumbnail_size = default_thumbnail_sizes[1];
  std::string sort_key = "added", sort_dir = "desc", table_header{};
  bool show_tags_on_cards = false;
  // Retain unknown v1 fields even if a workspace is renamed.
  std::string extensions{};
  bool adjusted = false;
  bool facets_visible = true;
  std::vector<std::string> navigation_expanded{};
  CardFields cards{};
  // Missing in pre-Thumbnail layouts until the GUI captures a new header.
  std::optional<bool> table_thumbnail{};
  std::string preview_background = "theme";
  bool preview_fit = true;
  std::vector<std::string> details_collapsed{};
  int table_row_height = table_heights.front();
  bool automatic_docks = false;
  int active_jobs_height = 0;
};
inline constexpr std::array<std::string_view, 6> source_kinds{
    "telegram_channel", "website", "marketplace", "person", "local_collection", "unknown"};
struct UserConfig {
  Applications applications{};
  std::string last_source_kind = "telegram_channel";
  std::string language = "en";
  std::string viewer_split, separate_viewer_split;
  std::string theme = "system", active = "Default", last_id, window_geometry, viewer_geometry, editor_geometry, job_geometry, help_geometry;
  std::optional<Workspace> last_layout;
  bool invalid_layout = false;
  std::string library_id;
  std::string startup_library;  // Empty: last current. "start": start page. Otherwise a connected ID.
  std::map<std::string, std::string> selected_assets;  // Library ID -> Asset ID.
  std::filesystem::path library_path;
  std::map<std::string, Workspace> spaces;
  std::map<std::string, std::string> keys;
  ThumbnailSizes thumbnail_sizes = default_thumbnail_sizes;
  bool invalid_sizes = false;
  bool blur_sensitive = false;
  std::vector<std::string> sensitive_tags{"nsfw"};
  bool show_tooltips = true;
  bool ask_before_trash = true;
  std::string write_changes = "on_leave";
  bool navigation_to_bottom = false, side_panels_to_bottom = true;
  RowHeights table_row_heights = table_heights;
  bool invalid_heights = false;
  std::string backup_folder;
  int job_history_days = 30;  // Zero means keep all.
  bool logging_enabled = true, logging_detailed = false;
};
// Only the selected file's fields are replaced, after complete validation.
Result<void> parse_config(ConfigFile, std::string_view, UserConfig&, bool safe = false);
Result<std::string> format_config(ConfigFile, const UserConfig&, std::string_view previous = {});
}  // namespace am::application
