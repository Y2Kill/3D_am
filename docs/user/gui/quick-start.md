# Quick start

## Start on Windows

Extract the full Windows ZIP and open **am-gui.exe**. Keep the files together. To use the optional commands below in PowerShell, open a terminal in the extracted folder and use `.\am.exe` in place of `am`.

Follow one model from a source file to a [Saved Search](#save-the-search). The catalog can create a library and import your first model. The optional terminal examples use the `am` command.

To recover a library, choose [Restore…](backup.md#restore) on the start page. You can check the backup before creating a new library.

## Open a Library

The start page lists known **Libraries** in their configured order. Each entry shows the name and folder. Select a library and choose **Open**, press **Enter** or double-click the entry. An unavailable library stays on the list with an explanation. The side panels and Jobs return to their workspace positions when the library opens.

To search several libraries together, [connect them](libraries.md).

Choose **New Library…** on the start page or under **File**. Name it **Models** and enter the full path to a new or empty directory outside other libraries. Choose **Create Library**. See [Create a library](import.md#create-a-library) for storage requirements.

For an existing library, choose **Open Library…** on the start page or **File → Open Library…** (Ctrl+O). Choose the folder containing **am-library.toml**. On Windows, the folder picker starts at the current library when it is available.

To create a library from a terminal, run this command from the folder where you want to keep Models.

```text
am library init Models --name Models
```

## Checking and updating the Library index

If the application stopped unexpectedly while writing, the next time you open the Library for writing you may see **Checking the library after an interruption…** The application recovers pending changes, compares file sizes and modification times with the index and opens the catalog. The check leaves Asset files unchanged. If you close the window or switch Libraries during the check, it starts again the next time you open this Library for writing.

You can search the catalog while a [queued rebuild](jobs.md#close-and-continue) resumes. Opening may take longer while the application reclaims disk space. Read-only mode skips this cleanup.

If the index is missing, damaged, out of date or marked for rebuilding, or the check cannot bring it up to date, the application rebuilds it. **Updating the library index…** shows how many Assets have been checked. The catalog opens automatically when the update finishes.

- To stop the update, close the window or open another Library. The update starts over the next time you open this Library.
- If the Library is locked, close the other writer. If it is read-only, restore write access. Choose **Retry** after fixing the problem.
- In Safe mode, reopen the Library in normal mode to allow the update. If the index was created by a newer application, use that version or a later one.

Press **F1** during a check or update to return to this section. **Message History** shows how long it took.

## Import a model

Place gear.stl in an Inbox folder outside Models. Drop the file on the catalog or choose **File → Import…** and **Add Files…**. Choose **Scan** and review the file in **Contents**. If **Action** shows a question, answer it beside the tree. Choose **Import 1 Asset**, then **Show Imported** when the job finishes.

See [Import](import.md) for folders, duplicate matches and importing in batches.

For the same example from a terminal, scan the file once and review the plan before running it.

```text
am import scan Inbox/gear.stl --library Models --plan gear.json
```

Check the source and proposed action in `gear.json`. Scanning leaves the source alone. To apply the plan, run:

```text
am import run --plan gear.json --library Models
```

## Find the Asset

In **Models**, choose **Show Imported** or open the catalog. Press **Ctrl+F**, enter `gear` and press **Enter**. Open **Filters** and choose **Format** to narrow the results. In [Navigation](navigation.md), select **Library** to start over or expand **Formats** and choose a format.

![A sample Library with Navigation, search and Asset cards](images/quick-start.png)

## Add a Tag

Select the Asset. In [Details](details.md), expand **Properties** and choose **Copy ID**. Close the catalog, replace `ASSET_ID` below with that ID and run:

```text
am tag add Models ASSET_ID workshop
```

## Save the search

Reopen the Library and search for `tag:workshop`. Choose **Search → Save Search…**, enter a name and confirm. Select the name under **Saved searches** in Navigation to run the query again.

See the [command-line reference](../cli.md#edit-metadata-and-organize-a-library) for more ways to organize a Library.

## Opening errors and closing the catalog

If a library fails to open, check the path. Choose **Open Another…** (Enter) to pick a different folder, **Details…** to inspect the error, or **Close** (Esc) to return. On the start page, **Error Details…** remains available after closing the question. **Copy** copies the displayed error and details, including any personal folder path. Review the text before sharing it. If opening fails at startup, the message appears directly on that page. Check the folder and the message before trying again. **Help → About…** shows which settings folder is in use. In safe mode, changes to settings and library data are disabled.

The app normally remembers the library when it opens. To save it explicitly, open the [Command Palette](palette.md) and choose **Remember Current Library**. Check [startup settings](libraries.md#startup-and-order) to see which library will open next time.

Choose **File → Exit** or press **Ctrl+Q**. Review [unwritten drafts](details.md#write-or-discard) and [active jobs](jobs.md#close-and-continue) before leaving.

## About AM

Choose **Help → About…** to check the AM and Qt versions, the program license
and the active settings folder. Choose **Copy** to share only the program name, version, Qt version and operating system. **Third-Party Licenses** shows notices for bundled components.
The path uses `~` for your home folder or `<exe-dir>` for the application folder.

Choose **Third-party licenses** to show or hide the bundled notices.
In the Windows ZIP, the full texts are in `licenses` beside the program.
A development build may have no bundled notices.

## Running on Linux

The first beta is for Windows only. If you built a separate Linux archive, open a terminal in its folder on an x86-64 Ubuntu desktop. Replace `0.1.0` with your build version.

```sh
tar xzf am-linux-0.1.0.tar.gz
./am-linux/bin/am-gui
```

On Linux the program currently opens libraries for reading only. Creating and changing them requires Windows and a fixed local NTFS drive.

Keep the extracted folder together when you move it. For the terminal examples above, use `./am-linux/bin/am` in place of `am`.

Qt and ICU are included. On Ubuntu 24.04, Wayland uses `libwayland-client0` and `libwayland-cursor0`. For X11 or XWayland, check that `libxcb-cursor0`, `libxcb-icccm4`, `libxcb-image0`, `libxcb-keysyms1`, `libxcb-render-util0`, `libxcb-shape0`, `libxcb-util1`, `libxcb-xkb1` and `libxkbcommon-x11-0` are installed. To try XWayland, run `./am-linux/bin/am-gui -platform xcb`.
