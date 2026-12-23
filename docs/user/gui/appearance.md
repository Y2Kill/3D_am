# Appearance

Open **File → Settings… → Appearance**. Choose **System** to follow the system theme or select **Light** or **Dark**.

Use **Show tooltips** to enable hints. [Card tooltips](catalog-settings.md) also have their own switch. Press **Tab** to move to **Apply** and **Space** to preview the change without closing Settings. **Cancel** discards only unapplied changes.

## Language

Choose a language by its native name. **Built-in** languages ship with am-gui. An **external** translation in the settings folder takes precedence over the built-in translation for the same language. Use only files from authors you trust.

Select **OK** or **Apply**, then restart am-gui. Missing strings and help pages appear in English. If the selected translation cannot be loaded, the status bar shows a warning and the window opens in English.

To remove a translation, close am-gui and remove its `am_gui_<language>.qm` and optional `qtbase_<language>.qm` from the `translations` subfolder next to `ui.toml`. Start with `--safe-mode` to use built-in English and ignore external translations without changing settings.

## Layout

Choose how much space [Jobs](jobs.md) takes along the bottom of the window.

- **Navigation extends to bottom** gives the lower left corner to Navigation. It starts off.
- **Side panels extend to bottom** gives the lower right corner to Preview, Files and Details. It starts on.

Clear both boxes for a full-width Jobs panel. Select both to keep Jobs under the catalog. **Apply** updates all workspaces immediately.

## Write changes

Choose **When leaving the asset** to start writing drafts as you move between Assets. Choose **Manually** to collect changes until you use **Edit → Write Changes**. See [Write or discard](details.md#write-or-discard).
