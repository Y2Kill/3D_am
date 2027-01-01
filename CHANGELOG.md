# Changelog

## 0.1.0-beta.2

### Before you update

This version upgrades each library when you first open it for writing. Afterwards **v0.1.0-beta.1 can no longer search or change that library**. If you may need the older version, make a backup with it first.

### New

- **[PLY, OBJ and 3MF models](docs/user/gui/preview.md)** open in the 3D viewer and get catalog thumbnails. A 3MF file shows all its build plates together. Colors, materials and textures are not shown.
- **[Edit files in your own programs](docs/user/gui/files.md).** Open a file in your slicer or editor, save it there, and choose whether to replace the file in the asset, add the edit as a new file, or discard it. Choose programs for each file type in **Settings → Applications**.
- **[Mark assets for attention](docs/user/gui/catalog.md#mark-for-attention)** with **Ctrl+M**, add a short note, and find them later with **State → Review**.
- **[A clearer main window](docs/user/gui/catalog.md).** Switch between cards and a table next to the search box, with filters, sorting and size right below. Menus are regrouped, and icons mark the main commands and panels.
- **[Easier bulk edits](docs/user/gui/bulk-edit.md).** **Edit N Assets** uses ordinary fields, with no JSON. Review Changes lists problems first, and **Retry Failed** repeats the edit for the assets that did not change.
- **[Simpler import](docs/user/gui/import.md).** Questions appear next to the selected asset with the answers beside them, and you can follow the result of every asset in the same window.
- **[Tags, categories and fields](docs/user/gui/manage-tags.md)** keep changes to the library apart from changes that rewrite asset files.
- **[A better viewer](docs/user/gui/viewer.md).** See your position in the results, move to the next asset without leaving, and make out walls and inner parts in the new light.
- **[Jobs](docs/user/gui/jobs.md) and [backups](docs/user/gui/backup.md).** Each job has one clear state, with its question and answers together. Back Up Library shows the last backup and when the next one is due. Restoring takes four steps.
- **Safer questions.** Every confirmation names what it affects. AM asks before moving assets to Trash, and you can turn that question off.
- **Settings** are grouped into sections. Find a shortcut by command or key, and see what already uses it.
- **[Diagnostics without surprises](docs/user/gui/diagnostics.md).** See exactly what the ZIP will contain before you save it, or copy just a few lines.

### Fixes

- Pressing **Delete** in Files or another panel no longer moves the whole asset to Trash.
- Changes to an asset no longer fail when antivirus software briefly holds the temporary file.
- **Move Up** and **Move Down** reorder jobs, and backup intervals keep their minutes.
- **Build Query** no longer drops a condition you typed but did not add.
- Check boxes and radio buttons have a visible outline in the dark theme.
- Other fixes and improvements throughout the program.

## 0.1.0-beta.1

The first Windows beta brings your models, pictures and project files together in a local library.

- [Import](docs/user/gui/import.md) folders and archives. Check for duplicates, adjust the plan and follow the work in [Jobs](docs/user/gui/jobs.md).
- [Browse cards or a table](docs/user/gui/catalog.md), connect several libraries and [save searches](docs/user/gui/quick-start.md#save-the-search). Cards can show an STL thumbnail when an asset has no picture.
- [View an STL](docs/user/gui/viewer.md#browse-models), check its size and [choose which way is up](docs/user/gui/preview.md#choose-the-up-axis). Saving the orientation leaves the model file unchanged.
- [Create assets](docs/user/gui/files.md#new-asset), add or replace files and keep track of [sources](docs/user/gui/details.md#sources). Apply [bulk edits](docs/user/gui/bulk-edit.md) to a selection.
- Export assets or selected files. Recover deleted assets from [Trash](docs/user/gui/trash.md) and [back up or restore a library](docs/user/gui/backup.md).
- Press **F1** to read the guide offline. Use the [feedback commands](docs/user/gui/diagnostics.md#feedback) in the Help menu to report a bug or suggest a feature.

The ZIP includes [command-line tools](docs/user/cli.md) for validating asset ZIPs,
checking external files against a library, reviewing duplicates and restoring
selected assets from a backup.
