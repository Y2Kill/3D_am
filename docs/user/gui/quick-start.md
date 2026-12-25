# Quick start

Follow one model from a source file to a [Saved Search](#save-the-search). The examples use the `am` command in a terminal. Run them from the same folder throughout.

To recover a library, choose [Restore…](backup.md#restore) on the start page. You can check the backup before creating a new library.

## Running on Linux

On an x86-64 Ubuntu desktop, open a terminal in the folder containing the archive. Replace `0.1.0` with the version you downloaded.

```sh
tar xzf am-linux-0.1.0.tar.gz
./am-linux/bin/am-gui
```

Keep the extracted folder together when you move it. For the terminal examples below, use `./am-linux/bin/am` in place of `am`.

Qt and ICU are included. On Ubuntu 24.04, Wayland uses `libwayland-client0` and `libwayland-cursor0`. For X11 or XWayland, check that `libxcb-cursor0`, `libxcb-icccm4`, `libxcb-image0`, `libxcb-keysyms1`, `libxcb-render-util0`, `libxcb-shape0`, `libxcb-util1`, `libxcb-xkb1` and `libxkbcommon-x11-0` are installed. To try XWayland, run `./am-linux/bin/am-gui -platform xcb`.

## Open a Library

When no Library is open, choose **Open Library…** in the center of the window.

Choose **File → Open Library…** (Ctrl+O), select the Library directory and click **Open**. To create a Library first, use a new or empty directory:

```text
am library init Models --name Models
```

## Updating the Library index

When an index is missing, out of date or marked for rebuilding, the window updates it in the background. **Updating the library index…** shows how many Assets have been checked. Asset files stay unchanged. The catalog opens automatically when the update finishes.

- To stop the update, close the window or open another Library. The update starts over the next time you open this Library.
- If the Library is locked, close the other writer. If it is read-only, restore write access. Choose **Retry** after fixing the problem.
- In Safe mode, reopen the Library in normal mode to allow the update. If the index was created by a newer application, use that version or a later one.

Press **F1** on the update screen to return to this section. **Message History** shows when the update started and how long it took.

## Import a model

Import is available only from the command line. Close the catalog before writing to the Library. Put a model named `gear.stl` in an `Inbox` folder outside `Models`. Scan it to create a plan:

```text
am import scan Inbox/gear.stl --library Models --plan gear.json
```

Check the source and proposed action in `gear.json`. Scanning leaves the source alone. To apply the plan, run:

```text
am import run --plan gear.json --library Models
```

## Find the Asset

Reopen **Models**. Press **Ctrl+F**, enter `gear` and press **Enter**. Open **Filters** and choose **Format** to narrow the results. In [Navigation](navigation.md), select **Library** to start over or expand **Formats** and choose a format.

![A sample Library with Navigation, search and Asset cards](images/quick-start.png)

## Add a Tag

Select the Asset. In [Details](details.md), expand **Properties** and copy the **ID**. Close the catalog, replace `ASSET_ID` below with that ID and run:

```text
am tag add Models ASSET_ID workshop
```

## Save the search

Reopen the Library and search for `tag:workshop`. Choose **Search → Save Search…**, enter a name and confirm. Select the name under **Saved searches** in Navigation to run the query again.

See the [command-line reference](../cli.md#edit-metadata-and-organize-a-library) for more ways to organize a Library.
