#include "am/application/user_config.hpp"
#include "am/domain/file_types.hpp"
#include "am/foundation/uuid.hpp"
#include "am/foundation/tag_key.hpp"
#include <set>
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <toml++/toml.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace am::application {
namespace fs = std::filesystem;
namespace {
Error invalid() {
  return Error::make(Errc::corrupt_data, "Invalid configuration").id("am.corrupt_data");
}
Error io_error() {
  return Error::make(Errc::io_error, "Configuration path unavailable").id("am.io_error");
}
Result<fs::path> executable_directory(const fs::path& dir) {
  if (!dir.empty()) return fs::absolute(dir).lexically_normal();
#ifdef _WIN32
  std::wstring file(32768, L'\0');
  const auto length = GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size()));
  if (!length || length >= file.size()) return io_error();
  file.resize(length);
  return fs::path(file).parent_path();
#else
  return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}
bool same_volume(const fs::path& a, const fs::path& b) {
#ifdef _WIN32
  if (_wcsicmp(a.root_name().c_str(), b.root_name().c_str()) != 0) return false;
  std::wstring left(32768, L'\0'), right(32768, L'\0');
  return GetVolumePathNameW(a.c_str(), left.data(), static_cast<DWORD>(left.size())) &&
         GetVolumePathNameW(b.c_str(), right.data(), static_cast<DWORD>(right.size())) &&
         _wcsicmp(left.c_str(), right.c_str()) == 0;
#else
  struct stat left{}, right{};
  return stat(a.c_str(), &left) == 0 && stat(b.c_str(), &right) == 0 && left.st_dev == right.st_dev;
#endif
}
}  // namespace

Result<ConfigLocation> user_config_dir(const fs::path& exe, const fs::path& requested) {
  try {
    ConfigLocation loc;
    auto dir = executable_directory(exe);
    if (!dir) return dir.error();
    loc.executable_dir = *dir;
    if (!requested.empty()) {
      loc.source = ConfigSource::explicit_dir;
      loc.directory = fs::absolute(requested).lexically_normal();
    } else if (fs::is_regular_file(loc.executable_dir / "portable.flag")) {
      loc.source = ConfigSource::portable;
      loc.directory = loc.executable_dir / "data";
    } else {
#ifdef _WIN32
      std::wstring root(32768, L'\0');
      const auto size = GetEnvironmentVariableW(L"APPDATA", root.data(), static_cast<DWORD>(root.size()));
      if (!size || size >= root.size()) return io_error();
      root.resize(size);
      if (!fs::path(root).is_absolute()) return io_error();
      loc.directory = fs::path(root) / "AM" / "config";
#else
      const auto* xdg = std::getenv("XDG_CONFIG_HOME");
      const auto* home = std::getenv("HOME");
      if (xdg && fs::path(xdg).is_absolute()) loc.directory = fs::path(xdg) / "am";
      else if (home && fs::path(home).is_absolute()) loc.directory = fs::path(home) / ".config" / "am";
      else return io_error();
#endif
    }
    return loc;
  } catch (...) { return io_error(); }
}

Result<fs::path> default_state_dir(const fs::path& executable_dir, const fs::path& config_dir) {
  try {
    if (!config_dir.empty()) return fs::absolute(config_dir).lexically_normal();
    auto dir = executable_directory(executable_dir);
    if (!dir) return dir.error();
    const auto& exe = *dir;
    if (fs::is_regular_file(exe / "portable.flag")) return exe / "data";
#ifdef _WIN32
    std::wstring root(32768, L'\0');
    const auto size = GetEnvironmentVariableW(L"LOCALAPPDATA", root.data(), static_cast<DWORD>(root.size()));
    if (!size || size >= root.size()) return io_error();
    root.resize(size);
    if (fs::path(root).is_absolute()) return fs::path(root) / "AM";
#else
    const auto* state = std::getenv("XDG_STATE_HOME");
    if (state && fs::path(state).is_absolute()) return fs::path(state) / "am";
    const auto* home = std::getenv("HOME");
    if (home && fs::path(home).is_absolute()) return fs::path(home) / ".local/state/am";
#endif
    return io_error();
  } catch (...) { return io_error(); }
}

Result<fs::path> default_log_dir(const fs::path& executable_dir, const fs::path& config_dir) {
  try {
    auto state = default_state_dir(executable_dir, config_dir);
    if (!state) return state.error();
    return *state / "logs";
  } catch (...) { return io_error(); }
}

Result<fs::path> stored_library_path(const ConfigLocation& loc, const fs::path& path) {
  try {
    auto absolute = fs::absolute(path).lexically_normal();
    if (loc.source == ConfigSource::portable && same_volume(loc.executable_dir, absolute)) {
#ifdef _WIN32
      absolute = loc.executable_dir.root_path() / absolute.relative_path();
#endif
      const auto relative = absolute.lexically_relative(loc.executable_dir);
      if (!relative.empty()) return relative;
    }
    return absolute;
  } catch (...) { return io_error(); }
}

int workspace_height(std::int64_t pixels, const RowHeights& heights) {
  if (std::find(table_heights.begin(), table_heights.end(), pixels) != table_heights.end())
    return static_cast<int>(pixels);
  // Midpoints avoid overflow even for extreme TOML integers. Ties go lower.
  if (pixels <= (heights[0] + heights[1]) / 2) return heights[0];
  if (pixels <= (heights[1] + heights[2]) / 2) return heights[1];
  return heights[2];
}

namespace {
void read_catalog(const toml::table& node, Workspace& space) {
  if (node.contains("thumbnail_size")) {
    const auto size = node["thumbnail_size"].value_exact<int64_t>();
    space.thumbnail_size = static_cast<int>(std::clamp<int64_t>(size.value_or(default_thumbnail_sizes[1]), min_thumbnail, max_thumbnail));
    space.adjusted = !size || *size != space.thumbnail_size;
  }
  const auto choice = [&](const char* field, std::string& result, std::initializer_list<std::string_view> values) {
    if (!node.contains(field)) return;
    auto value = node[field].value<std::string>();
    if (value && std::find(values.begin(), values.end(), *value) != values.end()) result = *value;
    else space.adjusted = true;
  };
  choice("sort_key", space.sort_key, {"title", "size", "files", "added", "modified"});
  choice("sort_dir", space.sort_dir, {"asc", "desc"});
  auto header = node["table_header"].value<std::string>();
  auto facets = node["facets_visible"].value_exact<bool>();
  space.facets_visible = facets.value_or(true);
  space.adjusted |= node.contains("facets_visible") && !facets;
  if (node.contains("navigation_expanded")) {
    auto keys = node["navigation_expanded"].as_array();
    if (!keys) space.adjusted = true;
    else for (const auto& entry : *keys) {
      if (auto key = entry.value<std::string>()) space.navigation_expanded.push_back(*key);
      else space.adjusted = true;
    }
  }
  const auto flag = [&](const char* key, bool& field) {
    if (!node.contains(key)) return;
    if (auto value = node[key].value_exact<bool>()) field = *value;
    else space.adjusted = true;
  };
  flag("show_title_on_cards", space.cards.title);
  flag("show_formats_on_cards", space.cards.formats);
  flag("show_file_count_on_cards", space.cards.file_count);
  flag("show_size_on_cards", space.cards.size);
  choice("preview_background", space.preview_background, {"theme", "dark", "light", "checkerboard"});
  flag("preview_fit", space.preview_fit);
  flag("automatic_docks", space.automatic_docks);
  if (node.contains("active_jobs_height")) {
    auto height = node["active_jobs_height"].value_exact<int64_t>();
    if (height && *height > 0 && *height <= 0xffffff) space.active_jobs_height = static_cast<int>(*height);
    else space.adjusted = true;
  }
  if (node.contains("details_collapsed")) {
    if (auto keys = node["details_collapsed"].as_array()) {
      for (const auto& entry : *keys) {
        if (auto key = entry.value<std::string>()) space.details_collapsed.push_back(*key);
        else space.adjusted = true;
      }
    } else space.adjusted = true;
  }
  flag("card_tooltips", space.cards.tooltips);
  space.table_thumbnail = node["table_thumbnail"].value_exact<bool>();
  space.adjusted |= node.contains("table_thumbnail") && !space.table_thumbnail.has_value();
  auto tags = node["show_tags_on_cards"].value_exact<bool>();
  space.table_header = header.value_or("");
  space.show_tags_on_cards = tags.value_or(false);
  space.adjusted |= (node.contains("table_header") && !header) || (node.contains("show_tags_on_cards") && !tags);
}

void read_height(const toml::table& node, Workspace& space, const RowHeights& heights) {
  if (!node.contains("table_row_height")) return;
  const auto pixels = node["table_row_height"].value_exact<int64_t>();
  if (pixels) space.table_row_height = workspace_height(*pixels, heights);
  space.adjusted |= !pixels || *pixels != space.table_row_height;
}

toml::table layout_table(const Workspace& space) {
  toml::array expanded;
  for (const auto& key : space.navigation_expanded) expanded.push_back(key);
  toml::table layout{{"facets_visible", space.facets_visible}, {"navigation_expanded", std::move(expanded)},
                    {"state", space.state}, {"catalog_view", space.catalog_view},
                    {"thumbnail_size", space.thumbnail_size}, {"sort_key", space.sort_key},
                    {"sort_dir", space.sort_dir}, {"table_header", space.table_header},
                    {"show_title_on_cards", space.cards.title}, {"show_formats_on_cards", space.cards.formats},
                    {"show_file_count_on_cards", space.cards.file_count}, {"show_size_on_cards", space.cards.size},
                    {"card_tooltips", space.cards.tooltips},
                    {"table_row_height", space.table_row_height}, {"show_tags_on_cards", space.show_tags_on_cards}};
  if (space.table_thumbnail.has_value()) layout.insert("table_thumbnail", *space.table_thumbnail);
  layout.insert("preview_background", space.preview_background);
  layout.insert("preview_fit", space.preview_fit);
  layout.insert("automatic_docks", space.automatic_docks);
  if (space.active_jobs_height) layout.insert("active_jobs_height", space.active_jobs_height);
  toml::array collapsed;
  for (const auto& key : space.details_collapsed) collapsed.push_back(key);
  layout.insert("details_collapsed", std::move(collapsed));
  return layout;
}

void read_last_layout(const toml::table& doc, UserConfig& target) {
  const auto* node = doc["last_layout"].as_table();
  target.invalid_layout = true;
  if (!node) return;
  const auto name = (*node)["workspace"].value<std::string>();
  const auto state = (*node)["state"].value<std::string>();
  const auto view = (*node)["catalog_view"].value<std::string>();
  if (!name || name->empty() || !state || state->empty() || !view || (*view != "cards" && *view != "table"))
    return;
  for (auto field : {"thumbnail_size", "sort_key", "sort_dir", "table_header", "show_tags_on_cards"})
    if (!node->contains(field)) return;
  Workspace layout{*state, *view};
  read_catalog(*node, layout);
  if (layout.adjusted) return;
  read_height(*node, layout, target.table_row_heights);
  target.invalid_layout = false;
  if (*name == target.active) target.last_layout = std::move(layout);
}
}  // namespace

std::string application_type(std::string_view extension) {
  if (extension.starts_with('.')) extension.remove_prefix(1);
  std::string key(extension);
  for (char& c : key) {
    if (static_cast<unsigned char>(c) <= 32 || std::string_view("./\\:*?\"<>|").find(c) != std::string_view::npos)
      return {};
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
  }
  if (auto* known = file_types::lookup(key)) return std::string(known->id);
  return key;
}

Result<void> parse_config(ConfigFile file, std::string_view text, UserConfig& target, bool safe) {
  try {
    const auto doc = toml::parse(text);
    auto version = doc["version"].value_exact<int64_t>();
    if (!version || *version < 1) return invalid();
    if (*version > config_version)
      return Error::make(Errc::unsupported, "Newer configuration version").id("am.unsupported");
    if (file == ConfigFile::ui) {
      auto theme = doc["theme"].value<std::string>();
      auto active = doc["workspace"].value<std::string>();
      auto id = doc["library_id"].value<std::string>();
      auto geometry = doc["window_geometry"].value<std::string>();
      if (doc.contains("window_geometry") && !geometry) return invalid();
      if (!theme || (*theme != "system" && *theme != "light" && *theme != "dark") ||
          !active || active->empty() || !id) return invalid();
      const auto presets = [&](const char* key, auto& result, const auto& defaults, auto valid) {
        result = defaults;
        if (!doc.contains(key)) return true;
        const auto* sizes = doc[key].as_array();
        if (!sizes || sizes->size() != defaults.size()) return false;
        auto parsed = defaults;
        for (size_t i = 0; i < parsed.size(); ++i) {
          const auto value = (*sizes)[i].value_exact<int64_t>();
          if (!value || *value < 0 || *value > max_thumbnail) return false;
          parsed[i] = static_cast<int>(*value);
        }
        if (!valid(parsed)) return false;
        result = parsed;
        return true;
      };
      const auto mode = doc["write_changes"].value<std::string>();
      if (doc.contains("write_changes") && (!mode || (*mode != "manual" && *mode != "on_leave"))) return invalid();
      target.ask_before_trash = doc["ask_before_trash"].value_or(true);
      target.write_changes = mode.value_or("on_leave");
      const auto kind = doc["last_source_kind"].value_or(std::string{});
      target.last_source_kind = std::find(source_kinds.begin(), source_kinds.end(), kind) != source_kinds.end()
                                    ? kind : "telegram_channel";
      target.invalid_sizes = !presets("thumbnail_sizes", target.thumbnail_sizes, default_thumbnail_sizes, valid_sizes);
      target.invalid_heights = !presets("table_row_heights", target.table_row_heights, table_heights, valid_heights);
      target.navigation_to_bottom = doc["navigation_to_bottom"].value_exact<bool>().value_or(false);
      target.side_panels_to_bottom = doc["side_panels_to_bottom"].value_exact<bool>().value_or(true);
      const auto language = doc["language"].value<std::string>();
      target.language = safe || !language || language->empty() ? "en" : *language;
      target.logging_enabled = doc["logging"]["enabled"].value_exact<bool>().value_or(true);
      target.logging_detailed = doc["logging"]["detailed"].value_exact<bool>().value_or(false);
      target.theme = *theme;
      const auto sensitive = doc["sensitive_assets"];
      target.blur_sensitive = sensitive["blur"].value_exact<bool>().value_or(false);
      target.sensitive_tags = {"nsfw"};
      if (const auto* list = sensitive["tags"].as_array()) {
        std::vector<std::string> names;
        std::set<std::string> keys;
        bool valid = true;
        for (const auto& entry : *list) {
          auto name = entry.value_exact<std::string>();
          if (!name) { valid = false; break; }
          auto key = unicode::tag_search_key(*name);
          if (!key) { valid = false; break; }
          if (!key->empty() && keys.insert(*key).second) names.push_back(*name);
        }
        if (valid) target.sensitive_tags = std::move(names);
      }
      target.show_tooltips = doc["show_tooltips"].value_exact<bool>().value_or(true);
      target.active = *active;
      target.last_id = *id;
      target.startup_library = doc["startup_library"].value_or(std::string{});
      target.selected_assets.clear();
      if (const auto* selections = doc["selected_assets"].as_table(); !safe && selections) {
        for (const auto& [library, entry] : *selections) {
          auto asset = entry.value<std::string>();
          if (!library.str().empty() && asset && !asset->empty())
            target.selected_assets.emplace(library.str(), *asset);
        }
      }
      target.help_geometry = doc["help_geometry"].value_or(std::string{});
      target.viewer_split = safe ? std::string{} : doc["viewer_split"].value_or(std::string{});
      target.separate_viewer_split = safe ? std::string{} : doc["separate_viewer_split"].value_or(std::string{});
      target.backup_folder = safe ? std::string{} : doc["backup_folder"].value_or(std::string{});
      target.job_history_days = doc["job_history_days"].value_or(30);
      if (target.job_history_days < 0) target.job_history_days = 30;
      target.job_geometry = safe ? std::string{} : doc["job_geometry"].value_or(std::string{});
      target.editor_geometry = safe ? std::string{} : doc["editor_geometry"].value_or(std::string{});
      target.viewer_geometry = doc["viewer_geometry"].value_or(std::string{});
      target.window_geometry = geometry.value_or("");
      target.last_layout.reset();
      target.invalid_layout = false;
      if (!safe && doc.contains("last_layout")) read_last_layout(doc, target);
    } else if (file == ConfigFile::libraries) {
      auto path = doc["path"].value<std::string>();
      auto id = doc["library_id"].value<std::string>();
      if (!path || path->empty() || path->find('\0') != std::string::npos || !id || id->empty()) return invalid();
      target.library_path = fs::path(std::u8string(path->begin(), path->end()));
      target.library_id = *id;
    } else if (file == ConfigFile::applications) {
      const auto* programs = doc["applications"].as_array();
      const auto* assignments = doc["assignments"].as_table();
      if (!programs || !assignments) return invalid();
      Applications parsed;
      std::set<std::string> ids;
      for (const auto& row : *programs) {
        const auto* table = row.as_table();
        if (!table) return invalid();
        auto id = (*table)["id"].value<std::string>();
        auto name = (*table)["name"].value<std::string>();
        auto path = (*table)["path"].value<std::string>();
        if (!id || !Uuid::parse_canonical(*id) || !ids.insert(*id).second ||
            !name || name->find_first_not_of(" \t\r\n") == name->npos || name->find('\0') != name->npos ||
            !path || path->find('\0') != path->npos || !fs::path(std::u8string(path->begin(),path->end())).is_absolute())
          return invalid();
        parsed.programs.push_back({*id,*name,*path});
      }
      for (const auto& [key, values] : *assignments) {
        const auto type = application_type(key.str());
        if (type.empty() || type != key.str() || !values.is_array() || values.as_array()->empty()) return invalid();
        auto& ordered = parsed.assignments[type];
        for (const auto& item : *values.as_array()) {
          auto id = item.value<std::string>();
          if (!id || !ids.contains(*id) || std::find(ordered.begin(),ordered.end(),*id) != ordered.end()) return invalid();
          ordered.push_back(*id);
        }
      }
      target.applications = std::move(parsed);
    } else if (file == ConfigFile::keybindings) {
      auto keys = doc["bindings"].as_table();
      if (!keys) return invalid();
      decltype(target.keys) parsed;
      for (const auto& [key, node] : *keys) {
        auto value = node.value<std::string>();
        if (!value || key.str().empty()) return invalid();
        parsed.emplace(key.str(), *value);
      }
      target.keys = std::move(parsed);
    } else {
      auto spaces = doc["workspaces"].as_table();
      if (!spaces) return invalid();
      decltype(target.spaces) parsed;
      for (const auto& [key, entry] : *spaces) {
        if (!entry.is_table()) return invalid();
        const auto& node = *entry.as_table();
        auto state = node["state"].value<std::string>();
        auto view = node["catalog_view"].value<std::string>();
        auto toolbar = node["toolbar"].value_exact<bool>();
        if (key.str().empty() || key.str() == "Default" || !state || state->empty() ||
            !view || (*view != "cards" && *view != "table") ||
            !toolbar) return invalid();
        Workspace space{*state, *view, *toolbar};
        read_catalog(node, space);
        read_height(node, space, target.table_row_heights);
        auto extra = node;
        for (const auto* field : {"state", "catalog_view", "toolbar", "geometry", "thumbnail_size", "sort_key",
                                  "sort_dir", "table_header", "show_tags_on_cards", "facets_visible", "navigation_expanded",
                                  "show_title_on_cards", "show_formats_on_cards", "show_file_count_on_cards",
                                  "show_size_on_cards", "card_tooltips", "table_thumbnail", "table_row_height",
                                  "automatic_docks", "active_jobs_height", "preview_fit", "preview_background", "details_collapsed"})
          extra.erase(field);
        if (!extra.empty()) {
          std::ostringstream encoded;
          encoded << extra;
          space.extensions = encoded.str();
        }
        parsed.emplace(key.str(), std::move(space));
      }
      target.spaces = std::move(parsed);
    }
    return {};
  } catch (...) { return invalid(); }
}

Result<std::string> format_config(ConfigFile file, const UserConfig& config, std::string_view previous) {
  try {
    toml::table doc{{"version", config_version}};
    if (file == ConfigFile::ui) {
      const auto& sizes = config.thumbnail_sizes;
      doc.insert("thumbnail_sizes", toml::array{sizes[0], sizes[1], sizes[2]});
      const auto& heights = config.table_row_heights;
      doc.insert("table_row_heights", toml::array{heights[0], heights[1], heights[2]});
      doc.insert("navigation_to_bottom", config.navigation_to_bottom);
      doc.insert("side_panels_to_bottom", config.side_panels_to_bottom);
      doc.insert("theme", config.theme);
      doc.insert("language", config.language);
      doc.insert("logging", toml::table{{"enabled", config.logging_enabled}, {"detailed", config.logging_detailed}});
      doc.insert("ask_before_trash", config.ask_before_trash);
      doc.insert("write_changes", config.write_changes);
      if (std::find(source_kinds.begin(), source_kinds.end(), config.last_source_kind) != source_kinds.end())
        doc.insert("last_source_kind", config.last_source_kind);
      toml::array sensitiveTags;
      for (const auto& name : config.sensitive_tags) sensitiveTags.push_back(name);
      doc.insert("sensitive_assets", toml::table{{"blur", config.blur_sensitive}, {"tags", std::move(sensitiveTags)}});
      doc.insert("show_tooltips", config.show_tooltips);
      doc.insert("workspace", config.active);
      doc.insert("library_id", config.last_id);
      if (!config.startup_library.empty()) doc.insert("startup_library", config.startup_library);
      if (!config.selected_assets.empty()) {
        toml::table selections;
        selections.is_inline(true);
        for (const auto& [library, asset] : config.selected_assets) selections.insert(library, asset);
        doc.insert("selected_assets", std::move(selections));
      }
      doc.insert("help_geometry", config.help_geometry);
      if (!config.viewer_split.empty()) doc.insert("viewer_split", config.viewer_split);
      if (!config.separate_viewer_split.empty()) doc.insert("separate_viewer_split", config.separate_viewer_split);
      if (!config.backup_folder.empty()) doc.insert("backup_folder", config.backup_folder);
      doc.insert("job_history_days", config.job_history_days);
      if (!config.job_geometry.empty()) doc.insert("job_geometry", config.job_geometry);
      if (!config.editor_geometry.empty()) doc.insert("editor_geometry", config.editor_geometry);
      doc.insert("viewer_geometry", config.viewer_geometry);
      doc.insert("window_geometry", config.window_geometry);
      if (config.last_layout) {
        auto layout = layout_table(*config.last_layout);
        layout.insert("workspace", config.active);
        doc.insert("last_layout", std::move(layout));
      }
    } else if (file == ConfigFile::libraries) {
      auto bytes = config.library_path.generic_u8string();
      doc.insert("path", std::string(bytes.begin(), bytes.end()));
      doc.insert("library_id", config.library_id);
    } else if (file == ConfigFile::keybindings) {
      toml::table keys;
      for (const auto& [key, value] : config.keys) keys.insert(key, value);
      doc.insert("bindings", std::move(keys));
    } else if (file == ConfigFile::applications) {
      toml::array programs;
      for (const auto& entry : config.applications.programs)
        programs.push_back(toml::table{{"id",entry.id},{"name",entry.name},{"path",entry.path}});
      toml::table assignments;
      for (const auto& [type, ids] : config.applications.assignments) {
        toml::array ordered;
        for (const auto& id : ids) ordered.push_back(id);
        assignments.insert(type,std::move(ordered));
      }
      doc.insert("applications",std::move(programs));
      doc.insert("assignments",std::move(assignments));
    } else {
      toml::table spaces;
      for (const auto& [name, space] : config.spaces) {
        auto entry = layout_table(space);
        entry.insert("toolbar", space.toolbar);
        if (!space.extensions.empty()) {
          const auto extra = toml::parse(space.extensions);
          for (const auto& [key, value] : extra) entry.insert(key.str(), value);
        }
        spaces.insert(name, std::move(entry));
      }
      doc.insert("workspaces", std::move(spaces));
    }
    // Preserve extensions of the same version, but never reintroduce deleted
    // workspaces or shortcuts that the user reset.
    if (!previous.empty()) {
      const auto original = toml::parse(previous);
      if (original["version"].value_exact<int64_t>() != config_version) return invalid();
      for (const auto& [key, value] : original) {
        if (file == ConfigFile::ui && (key.str() == "last_catalog_view" || key.str() == "last_layout" ||
                                       key.str() == "selected_assets" || key.str() == "startup_library")) continue;
        if (!doc.contains(key.str())) doc.insert(key.str(), value);
      }
      if (file == ConfigFile::ui) {
        if (const auto* old = original["sensitive_assets"].as_table())
          for (const auto& [key, value] : *old) doc["sensitive_assets"].as_table()->insert(key.str(), value);
        if (const auto* old = original["logging"].as_table())
          for (const auto& [key, value] : *old) doc["logging"].as_table()->insert(key.str(), value);
      }
      if (file == ConfigFile::workspaces) {
        for (auto& [name, entry] : *doc["workspaces"].as_table()) {
          if (const auto* old = original["workspaces"][name.str()].as_table())
            for (const auto& [key, value] : *old)
              if (key.str() != "geometry") entry.as_table()->insert(key.str(), value);
        }
      }
    }
    std::ostringstream data;
    data << doc << '\n';
    if (file == ConfigFile::applications) {
      UserConfig checked;
      if (!parse_config(file,data.str(),checked)) return invalid();
    }
    return data.str();
  } catch (...) { return invalid(); }
}
}  // namespace am::application
