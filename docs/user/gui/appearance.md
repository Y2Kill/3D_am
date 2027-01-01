# Appearance

Toolbar, menu and panel icons follow the active theme. The commands and their shortcuts stay the same when you switch themes.

Open **File → Settings… → Appearance**. Choose **System** to follow the system theme or select **Light** or **Dark**.

Under **Hints**, use **Show tooltips** to enable hints. [Card tooltips](catalog-settings.md) also have their own switch. Press **Tab** to move to **Apply** and **Space** to preview the change without closing Settings. **Cancel** discards only unapplied changes.

## Language

Choose a language by its native name. **Built-in** languages ship with am-gui. An **external** translation in the settings folder takes precedence over the built-in translation for the same language. Use only files from authors you trust.

Select **OK** or **Apply**, then restart the program. Missing strings and help pages appear in English. If the selected translation cannot be loaded, the status bar shows a warning and the window opens in English.

To remove a translation, close am-gui and remove its `am_gui_<language>.qm` and optional `qtbase_<language>.qm` from the `translations` subfolder next to `ui.toml`. Start with `--safe-mode` to use built-in English and ignore external translations without changing settings.

## Layout

Under **Panels → Use the full height for**, choose how much space [Jobs](jobs.md) takes along the bottom of the window.

- **Navigation** gives the lower left corner to Navigation. It starts off.
- **Side panels** gives the lower right corner to Preview, Files and Details. It starts on.

Clear both boxes for a full-width Jobs panel. Select both to keep Jobs under the catalog. **Apply** updates all workspaces immediately.

## Write changes

See [Write changes in General](diagnostics.md#write-changes).

## Workspaces

Use **View → Panels** to show or hide a panel. **View → Toolbar** controls the toolbar. Drag a panel by its title to move it, or double-click the title to detach or dock it. Drop a panel on the middle of another to stack them as tabs. Drag the tab out to separate them again. Once you drag a border between panels, their sizes stay as you set them.

Choose **Workspace → Save Workspace As…** to name the current layout. Use **Save Workspace** to replace that saved layout. The Default workspace cannot be overwritten. Press **Ctrl+Shift+W**, choose a different workspace and select **Switch**. The current workspace is selected initially.

**Undo Layout Changes** reloads the current saved layout. **Use Default Layout** switches to the default layout. Older layouts keep their saved panel sizes. Use **Workspace → Use Default Layout** for the new automatic sizing. Save changes you want to keep first. **Rename Workspace…** selects the existing name. Enter a unique name or leave it unchanged. **Default** is reserved. **Delete Workspace…** removes the current saved layout after confirmation and returns you to Default. Your library and saved searches remain available.

Windows reserve space for controls and list rows at the current font size. If the screen is too small, use the scroll bars or press **Tab** to reach controls in the form.
