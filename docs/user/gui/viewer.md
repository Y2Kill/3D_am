# Asset viewer

After a [file change](files.md#file-menu), the viewer reloads the replacement. A replaced model opens fitted to the view. Removing the current file returns you to the cover or initial view. Removing the last file shows **No files yet**.

Drag the divider between the preview and the file list. The overlay and the separate window remember their own positions across restarts. Safe mode uses the default layout and leaves saved positions unchanged.


Press **Enter** on a selected Asset in the catalog or double-click a picture or model in Preview. Choose **← Back to Catalog** to return. Choose **Open in New Window** to keep the viewer beside the catalog. The separate window shows the current Asset name in its title bar. Use the window close button or **Esc** to close it.

Use **Previous asset** and **Next asset** at the top. **3 of 36** means the third Asset in the results, including results still to load. With multiple Assets selected, the counter and arrows follow the selection you opened. An ellipsis means the total is still being counted. If a page fails to load, choose **Next asset** again to retry.

- **Left** and **Right** move between Assets when the viewer itself has focus. With multiple Assets selected, they move through the selection.
- **Up** and **Down** move between visible files.
- **Esc** cancels [file dragging or preparation](files.md#select-and-drag-files) when active. Otherwise it closes the viewer.

Use the [Files](files.md) filter to limit the list before using **Up** and **Down**.

In either viewer, right-click a file for [Open and Open With](files.md#file-menu). Use **File options** beside the filter and choose **Check Now** to check [working copies](files.md#working-copies) for saved edits.

## Browse models

Select an STL, PLY, OBJ or 3MF in Files or use the [model controls](preview.md#view-a-model). When you open the viewer or choose **Open in New Window**, the new view starts with the same loaded model and camera. Changing the [up axis](preview.md#choose-the-up-axis) fits that model in all open views. You can then move each camera independently.

With focus on the model list, **Left** and **Right** switch models. Click the model or focus it with **Tab** to use the [camera keys](keyboard.md#3d-view). Press **Tab** to leave the model and resume browsing.

## Read text

Choose [Text](preview.md#read-text) to read and copy text in either viewer window. When the text itself has focus, the arrow keys move within the text. With focus on the text file list or its buttons, **Left** and **Right** switch text files. Press **Esc** to close the viewer.

## Browse images

Both viewer windows show [original names](files.md#original-names) in the file and image lists. Hover over a file to see its source path.

In the image pane, use **Previous image**, **Next image** or the list below the picture. With focus in this pane, **Left** and **Right** step through images of the current Asset. They skip other files and stop at either end. As in [Preview](preview.md#browse-images), choosing an image resets the Files filter and selects the file. These controls also work in a separate viewer window.

A [project picture](preview.md#project-pictures) has a caption below the image. For 3MF, use **2D** to see the saved plate picture and **3D** to return to the model. Both viewer windows keep the selected view when they open.

For a regular image, choose **Set as Cover** above the picture. With the default [write setting](diagnostics.md#write-changes), moving to another Asset or closing the viewer writes the draft in the background.

## Sensitive pictures

Select [Show](preview.md#sensitive-pictures) to reveal the current asset in this viewer. Opening a viewer from an already revealed preview carries that choice over. Each viewer then navigates independently. Moving to another asset and back restores the blur.
