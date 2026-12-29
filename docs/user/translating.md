# Translate am-gui

Use Qt Linguist and the Qt tools `lupdate` and `lrelease`. You can install a translation without rebuilding am-gui.

## Start a catalog

From the matching source release, use `src/application/gui/i18n/am_gui_en.ts` as the English reference. Create a **new** catalog for your language outside the source directory. The following example uses `xx` as a placeholder for your language tag. Use the same tag in every file name.

```sh
lupdate src/application/gui -extensions cpp,hpp -locations none -source-language en -target-language xx -ts am_gui_xx.ts
```

Run the command again to update an existing catalog. Open it in Qt Linguist, translate each entry, complete every plural form and mark it as finished. Keep placeholders such as `%1`, `%n`, `{count}` and `{reason}`. You may reorder them. Preserve menu path separators and assign keyboard mnemonics with `&`.

In the **Messages** context the comment identifies the core message. Keep the identifier and source text unchanged. Leave format names, field names and literal command options intact. The command-line interface and logs stay in English.

## Check and compile

```sh
python tools/i18n/ts_status.py am_gui_xx.ts
lrelease -nounfinished am_gui_xx.ts -qm am_gui_xx.qm
```

The checker accepts multiple files. It lists unfinished entries and placeholder mismatches and exits with code 1 for an incomplete catalog. A built-in language needs 100% completion, matching placeholders and a clean `lupdate` check against current sources. For a partial external translation, leave missing entries unfinished so the compiled file falls back to English.

## Install and test

1. Create a `translations` folder next to `ui.toml`. For an isolated test, start `am-gui --config-dir <folder>` and use `<folder>/translations/`.
2. Put `am_gui_xx.qm` there. You can add `qtbase_xx.qm` for standard Qt dialogs. Use regular files from trusted sources. An external catalog overrides the built-in one for the same language.
3. Open **File → Settings… → Appearance → Language**, select the external entry, click **OK** and restart. Check menus, plural forms and error messages.
4. To recover from a broken translation, start with `--safe-mode`, close the application and remove the external files. Safe mode ignores them and leaves your settings unchanged.

## Offline help

Help pages ship with the application. Use `docs/user/<tag>/gui/` in the source tree with the same relative paths and anchors as the [English guide](gui/index.md). Keep links relative and run `python tools/docs/check_links.py`. Missing pages use the English guide. The translation folder next to `ui.toml` accepts catalogs only.
