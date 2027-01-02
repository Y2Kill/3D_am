# User configuration directory

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted.

Draft for T-070 review, based on ADR-0022, ADR-0044 items 7–9 and requirements v1.8 §3.7 and §14.7 item 2. These data belong to the user and stay outside the Asset library.

## Choosing the directory

1. `am-gui --config-dir <dir>` sets the directory explicitly. Resolve a relative argument against the working directory at startup.
2. If `portable.flag` exists beside the executable, use the `data` subdirectory there.
3. Otherwise use `%APPDATA%\AM\config` on Windows. On Linux use `$XDG_CONFIG_HOME/am` or fall back to `~/.config/am` if the variable is unset, empty or not an absolute path.

On write failure the window shows a warning and stops at the selected location. The selection method (`explicit`, `portable.flag`, `system`) and path (with `~` for the home directory or relative to the application directory) appear in About and `--selftest`.

## Version 1 files

Use UTF-8 TOML. Each file has its own integer `version = 1` field. All keys shown in the examples are required for their respective files unless explicitly marked optional. Missing files use initial values. The `[bindings]` and `[workspaces]` tables MAY be empty.

### ui.toml

```toml
version = 1
theme = "system"
workspace = "Default"
library_id = ""
window_geometry = ""
```

For compatibility with an early v1 draft, `window_geometry` is optional. It contains the Base64 output of `QWidget::saveGeometry()` for the main window. A missing or empty string keeps the initial geometry. Size, position and maximized state apply to all workspaces. The window saves them on close and applies them only at startup via `restoreGeometry()`. If the old position lies outside all available screens, the window opens on the primary screen. Safe mode neither applies nor updates the geometry.

The optional top-level boolean `ask_before_trash` controls the question shown before assets move to Trash. A missing or mistyped value defaults to `true`. Permanent deletion, emptying Trash and writing pending changes always ask, whatever its value.

The optional `[sensitive_assets]` table applies to all workspaces and libraries. Its boolean `blur` defaults to `false` and its array of strings `tags` defaults to `["nsfw"]`. Missing or mistyped fields use their respective defaults. Empty tag keys and duplicate search keys are ignored, keeping the first spelling. An explicit empty array matches nothing. Safe mode honors these settings without writing them. Older version 1 programs ignore this table and preserve it when rewriting the file. A temporary reveal is never saved.

The optional top-level boolean `show_tooltips` controls application-wide tooltips. A missing or mistyped value defaults to `true`. Setting it to `false` preserves accessibility names and descriptions and each workspace's card tooltip preference.

The optional top-level key `thumbnail_sizes = [128, 192, 288]` defines shared Small, Medium and Large sizes in logical pixels. Supply three integers with 96 ≤ Small < Medium < Large ≤ 384. An invalid value triggers a warning and restores all three defaults without resetting other settings. Changing the presets keeps the current layout's selected pixel count. Resetting to Default uses the configured Medium size.

`theme` accepts `system`, `light` or `dark`. `workspace` names the last active workspace. Safe mode uses the built-in layout and preserves user workspaces unchanged. An empty `library_id` disables automatic opening. Otherwise the ID MUST match both the entry in `libraries.toml` and the library read from disk. Unavailable media and ID mismatches leave the entry intact without opening a modal dialog.

The optional `[last_layout]` table captures the current window state when applying settings (Apply or OK) and on normal close. It requires `workspace` (name), `state` (Base64 dock and toolbar state), `catalog_view`, `thumbnail_size`, `sort_key`, `sort_dir`, `table_header` and `show_tags_on_cards`. Types and ranges follow `workspaces.toml`. At startup the window restores its geometry, appears and restores the named workspace. It applies the current state only after a successful restore with matching names. An invalid table triggers a warning and a fallback to the saved workspace.

Switching workspaces, Reset and Reset to Default discard the current state. Changes in Default also survive a restart while the built-in layout stays intact. Only Save and Save As write the current layout into a user workspace. Safe mode ignores `last_layout` and never writes it.

The optional `help_geometry` string stores the Help window geometry in `window_geometry` format. A missing or empty value uses the initial geometry. Safe mode neither applies nor updates it.

The optional `viewer_geometry` string stores the separate viewer window geometry with the same format and safe mode rules as `window_geometry`. A missing value uses the default geometry.

The optional `last_source_kind` string sets the initial source type across all libraries. The window remembers the type accepted into a draft or used to start a bulk addition. Allowed values are `telegram_channel`, `website`, `marketplace`, `person`, `local_collection` and `unknown`. A missing, mistyped or unknown value defaults to `telegram_channel`. This key leaves sources already stored in Assets unchanged.

### libraries.toml

```toml
version = 1
library_id = "01960000-0000-7000-8000-000000000001"
path = "../models"
```

One top-level entry describes the last library opened. For additional connected libraries, see the [version registry](versioning.md). In portable mode, store a path on the same volume relative to the **executable directory**, allowing `..`. On a different volume and in other modes, use an absolute path. Write `/` as the directory separator. A drive letter change leaves a relative reference intact.

### workspaces.toml

```toml
version = 1
[workspaces]
```

Each subtable in `workspaces` defines one layout. Keys MUST be unique nonempty names compared exactly. The built-in name `Default` is reserved. The table lists the layout fields.

| Key | Type and meaning |
|---|---|
| `state` | Base64 string from `QMainWindow::saveState(1)`. The version argument matches the file version. |
| `catalog_view` | Saved view, `cards` (default) or `table`. |
| `toolbar` | Boolean controlling main toolbar visibility. |
| `thumbnail_size` | Optional integer in logical pixels. The range 96…384 is a hypothesis. Initial value 192. A saved workspace without the key uses 192 regardless of presets. Intermediate values persist. |
| `sort_key` | Optional sort key `title`, `size`, `files`, `added` (default) or `modified`. |
| `sort_dir` | Optional direction `asc` or `desc` (default). |
| `table_header` | Optional Base64 string from `QHeaderView::saveState()`. The default empty string selects the standard columns, order and widths. |
| `show_tags_on_cards` | Optional boolean, default `false`. |
| `show_title_on_cards`, `show_formats_on_cards`, `show_file_count_on_cards` | Booleans, default `true`. Show the title, formats and file count on cards. |
| `show_size_on_cards` | Boolean, default `false`. Show content size on cards. |
| `card_tooltips` | Boolean, default `true`. Show card tooltips when `show_tooltips` is enabled. Disabling the global setting preserves this value. |
| `table_thumbnail` | Boolean, default `false`. Controls Thumbnail visibility independently of `table_header`. An older 11-column header retains the widths, visibility and order of existing columns. The new column starts first. |
| `table_row_height` | Integer in logical pixels, one of the three configured row heights. The initial heights are 32 (default), 64 and 96. Applies only when Thumbnail is visible. |
| `preview_background` | Preview background, one of `theme` (default), `dark`, `light` or `checkerboard`. |
| `preview_fit` | Fit the image by default (true), otherwise display at 1:1. |
| `details_collapsed` | Array of collapsed Details section names, empty by default. |
| `facets_visible` | Optional boolean controlling facet panel visibility, default `true`. |
| `navigation_expanded` | Optional string array, empty by default. Store the kind for a section, `collection/<ID>` for a collection and `category/` followed by a JSON array of path segments for a category. |

Keys for card fields, tooltips, thumbnail visibility, row height and navigation are optional in both named workspaces and `ui.toml [last_layout]`. Older version 1 layouts without them cause no warning. The exception is `show_tags_on_cards`, which `[last_layout]` requires. Configuration files exclude the query, counts and temporary relevance sort. When a library opens, the catalog shows all Assets outside the trash.

On read, clamp out-of-range sizes to the nearest bound. An unknown sort key or direction, a mistyped optional field or an unrestorable header state falls back to that field's default. Applying such a layout triggers a warning. Save Workspace replaces the active user layout including catalog settings. Save Workspace As… creates a new one. Renaming carries over extra fields. The built-in workspace and settings in safe mode are protected from overwriting.

The three Preview and Details keys are optional in named workspaces and [last_layout]. Stable Qt names are `preview`, `files`, `navigation`, `details`, `jobs` and `mainToolbar`. Restore floating docks via `restoreState()`. If layout restoration fails, the window shows a warning and returns to Default while keeping the saved entry. Reset reapplies saved values. Reset to Default activates the built-in workspace. Neither action nor switching workspaces changes main window geometry. Ignore the early draft's `geometry` field and remove it on the next write.

### keybindings.toml

```toml
version = 1
[bindings]
"file.open" = "Ctrl+O"
```

Each key is a command ID and its value is a `QKeySequence::PortableText` string. An empty string clears the binding. A missing key restores the default. Compare parsed sequences. One custom binding overrides all matching defaults. Multiple custom bindings for the same sequence disable all contenders. If only defaults collide, disable all matching commands. Keep original bindings for correction in the dialog.

### applications.toml

```toml
version = 1
[[applications]]
id = "01960000-0000-7000-8000-000000000002"
name = "Example Editor"
path = "C:/Tools/Example/Editor.exe"

[assignments]
stl = ["01960000-0000-7000-8000-000000000002"]
```

Each entry requires a unique canonical lower-case UUID, a nonblank display name and an absolute executable path on this machine. An empty list is written as `applications = []`. The required `assignments` table maps extensions to nonempty ordered arrays of distinct known program IDs. The first ID is the main application. Keys omit the dot, use ASCII lowercase and collapse [registered aliases](file_types.md) to the type ID. Unknown extensions are allowed. Empty assignments are omitted.

A missing file gives an empty list. Retain missing programs and their order. An invalid or newer file disables automatic selection, including automatic use of the system handler. Explicitly choosing the system handler is still possible. Program names and paths stay out of libraries, backups, logs and diagnostic exports.

## Writing and compatibility

Write each file separately through a temporary file in the same directory. Replace the original atomically. Never write directly to it. Corruption, an unknown required value or a read error triggers a warning and defaults for that file. Keep the original until an explicit save. Before replacing a damaged file, make a copy with suffix `.broken-<Unix milliseconds>`. A read or copy error cancels replacement.

Files newer than the supported version stay read-only even on explicit save. Changing required fields or their meaning requires a new version. Version 1 writes preserve extra top-level fields and fields of workspaces with unchanged names. Keep commands in `bindings` unknown to the current build. TOML comments and formatting MAY change.
