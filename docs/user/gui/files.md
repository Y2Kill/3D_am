# Files

Click **Size** to sort files by byte count. Sizes use B below 1,000 bytes, then KB, MB and GB. Hover over a size for the exact byte count. Dates use your regional settings and local time. Hover for the full date and time with seconds.

The panel shows file names and sizes. Both [viewer windows](viewer.md) also show **Type**. The filter counts files in each group. Choose **Models**, **Images** or **Other** to narrow the list. Empty groups disappear. Choose **All** to see every file again.

**Cover** beside a name marks the current cover, including an automatically chosen picture. The label follows your [draft](preview.md#set-as-cover). A model thumbnail or [picture saved in a project](preview.md#project-pictures) on a card does not count as a cover.

Use **Up** and **Down** to select a file. Selecting a picture opens it in 2D. Selecting an STL, PLY, OBJ or 3MF opens the [3D view](preview.md#view-a-model). The **Models** filter also lists the names and sizes of files without a built-in viewer, such as FBX.

## Select and drag files

Click a file to select it. Hold **Ctrl** to toggle individual files or **Shift** to select a range. **Ctrl+A** selects all visible files while the list has focus. Preview follows the current row. A filter removes hidden files from the selection. Commands for a single file, including **Delete**, require one selected current file.

Drag from any selected row to a slicer, a folder or another program. AM offers copies only. Dragging back into this instance of AM does nothing. You can also use [Open or Open With](#file-menu) for one file or choose **Asset → Export Selected Assets…**.

While AM prepares the [working copies](#working-copies), keep holding the mouse button. **Esc** or **Cancel** stops preparation. If you release early, nothing is sent. Wait for the ready message and drag the same selection again. If any selected file fails, the whole selection stays here. Copies already prepared can remain in Applications.

A working copy includes any edits saved in it. Save over that same file and return to AM to review your changes. If you edit a separate copy in a destination folder, use **Add Files…** or **Replace File…** to bring it back. An OBJ can use materials and textures next to its working copy. Only selected files are passed to the destination, so copying just the OBJ elsewhere can leave its materials behind. Files with matching names have separate source paths. The destination decides how to handle name conflicts.

Dragging is available from read-only libraries and Trash. Safe mode disables dragging. AM blocks executable and script files, including files with a detected executable header. A quick retry can miss changes that preserve file identity, size and modification time. Use **Check Now** to compare contents.

## New Asset

Choose **Asset → New Asset…** or right-click an empty area in the catalog. Enter a **Title**. Tags, categories and files are optional. Use **Choose…** to select categories. Drop files on the list or choose **Add Files…**. Click **×** beside a file or select files and press **Delete** to remove them from the list. The originals stay on disk.

![New Asset with two files and a tag](images/new-asset.png)

Choose **Create** to queue the new Asset in the current library. The catalog selects it when ready unless you have selected something else. If the current search hides it, choose **Show** to clear the filters and select it. Closing a filled form offers **Keep Editing** and **Discard**.

## Add files

Select one Asset and choose **Asset → Add Files…**, click **+** in the Files panel header or beside the filter in either viewer or drop files on the visible Files panel. Check the title in the drop area before releasing. An empty Asset also has **Add Files…** in Preview and Files. Use [Import](import.md) for folders or to make separate Assets.

If two incoming files have the same name, rename one or add them separately. An existing name can be used again. Adding a file leaves the old copy in place. When content matches, choose **Skip Duplicates** to include only new content or **Keep All** to include every copy. See how adding files affects the [cover](preview.md#set-as-cover).

Follow or cancel work in [Jobs](jobs.md). While a file change is pending you can still edit details. To change files in another library, use **Make Library Current and Edit**. Restore an Asset from Trash first. File changes require a writable library and are disabled in safe mode.

## Original names

Files shows original names in the order recorded in the Asset. Hover over a name to see the full source path. This distinguishes files with the same name in different folders. If several paths refer to one file, the first supplies the name and the tooltip lists all of them. An expanded archive such as `models/kit.zip` appears as `models/kit/` in these paths.

Control and direction-changing characters appear as codes such as `U+000A`. Copying preserves the exact characters. If no source entry exists, Files uses the available file name.

A dimmed name with an external link icon means the file has no built-in viewer. Select it to see **Open**, or double-click it to open a working copy. Safe mode disables external opening. Blocked file types cannot be launched. Hover over the name for details.

Use **2D**, **3D** or **Text** to return to an available view. A file that fails to load keeps its viewer. For example, a damaged JPEG stays in the picture list.

## File menu

With focus in the Files list, press **Delete** to choose **Remove from Asset…** for a single selected current file. Check its name before confirming. **Cancel** is the default. This also works in the full viewer and the separate viewer.

Choose **Open** or press **Ctrl+Shift+O** to edit a working copy in the main application for this file type. If you have not assigned one, Open uses the system default. If the program is missing or settings are damaged, check [Applications](applications.md) or use **Open With**.

**Open With** lists the main program first. Choose **Default Application** to use the system association or **Choose Application…** to select a program once. To remember it, check **Always use this application**. Double-click a file without a built-in viewer to open it externally. Lychee (.lys), Blender (.blend and .blend1) and G-code (.gcode) files have a built-in picture viewer even when the file contains no picture. Use **Open** to launch another application. A double-click on a supported picture, project, model or [text file](preview.md#read-text) stays in the viewer.

Opening scripts and executable file types is blocked. If a document appears to contain executable code, only a program you selected can receive it, after a warning. Opening is disabled in safe mode.

## Working copies

Opening a file again reuses the working copy, including saved edits. When you open an OBJ in another application, the working copy also includes available materials and textures from the Asset. Missing references can affect the model's appearance. Network references prevent opening.

Save your work, then return to the window. **Edited copy** marks a saved change. To check the entire Asset, choose **Check Now** from the Files header menu or press **Ctrl+F5**. The viewer has this menu next to the file filter.

A program that saves in place and restores the original file time can change a file without changing its size or timestamp. A quick check can miss this edit. **Check Now** compares file contents. Make sure the other application has finished saving.

Working copies, like exports, do not carry the original archive’s Internet zone information. Open only files you trust.

- **Replace in Asset…** updates the original. The previous version will be lost. If the original changed or was removed, use **Add as New File…**.
- **Add as New File…** keeps both files. Use this for edited materials and files saved alongside the copy. For files saved elsewhere, choose **Add Files…**. Skipping a duplicate leaves the working file intact.
- **Discard Changes…** permanently deletes the indicated working file after confirmation.
- **Not Now** hides the notice until another edit, Check Now or restart. The mark remains. Closing the window keeps your work.

To return a file, open the library with write access. Restore the Asset from Trash or choose **Make Library Current and Edit** if necessary. Follow the return in [Jobs](jobs.md). If you see **Return status unknown**, check whether the file is already in the Asset before confirming **Clear Pending Return…** for that job. Choose **Details** to copy the Job ID. Your edit stays in place. The job is neither cancelled nor repeated.

[Applications](applications.md#temporary-copies) shows disk usage and unverified folders. At startup, old verified copies can be removed when they have no pending return and their content has already been saved in the Asset.

## Replace or remove a stored file

Choose **Replace File…** to update the contents while keeping the name, or **Remove from Asset…** to delete the stored file. Check the file and Asset names before confirming. These changes cannot be undone. **Cancel** is the default. Removal also takes the file out of its groups. If a field such as License links to the file, change the field first and write the edit.

Right-click a file and choose **Copy Name** for the original file name or **Copy Path** for the first full source path. **Copy SHA-256** copies the file digest.

Right-click an image and choose **Set as Cover** to add it to the [draft](details.md#write-or-discard). You can also select it and use the button in Preview or Details.
