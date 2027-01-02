# Keyboard

The first column in Keyboard uses the same command icons as the menus. A warning triangle in the conflict column identifies a shortcut conflict.

Use **Ctrl+N** for [New Asset](files.md#new-asset) and **Ctrl+Shift+A** for [Add Files](files.md#add-files).

Use **Ctrl+Shift+O** to [open the selected file](files.md#file-menu) in another application. **Ctrl+F5** [checks working copies](files.md#working-copies) for the current Asset.

Use **Ctrl+M** to [mark the selection for attention](catalog.md#mark-for-attention). **Ctrl+Shift+M** clears marks and notes.

The Command Palette and Keyboard list follow the main menu order. Commands outside the menus appear alphabetically at the end.

Open **Help → Keyboard Shortcuts…** or **File → Settings… → Keyboard**. Type part of a menu or command name, type a shortcut or press a key combination in the search box. **Changed** marks a custom assignment. An active shortcut shared with another command shows **Also used by**. A command marked **Not active** cannot use its assigned shortcut. A single custom assignment takes priority over defaults. If several commands have the same custom shortcut, reset or change the conflicting assignments.

The shortcut for **Move to Trash** applies only in the catalog cards or table. In Files, **Ctrl+A** selects all visible files and **Shift+Up** or **Shift+Down** extends the selection. **Delete** normally asks to remove a single selected current file. With several files selected it removes nothing. An explicit assignment of Delete to another command takes priority.

Select a command with the **arrow keys**. Move to the shortcut field, press the new key combination and choose **Assign**. Check the warning beside the shortcut before choosing **Apply**. **Reset** restores the selected command's default binding.

## Asset viewer

Press **Tab** to reach **Previous asset** or **Next asset**, then **Space** to activate it. **Left** and **Right** move between Assets with focus on the viewer or those buttons. With focus on the image, model or text file list they move between files of that kind. In the [text itself](preview.md#read-text), use the arrow keys to move the cursor and hold **Shift** to select. **Esc** cancels an active file drag or preparation. Otherwise it closes the [viewer](viewer.md).

## 3D view

Press **Tab** to reach the [up axis](preview.md#choose-the-up-axis) button next to **Fit**. Press **Space** to open its menu, use the arrow keys to select an orientation or save action, and press **Enter**. **Esc** closes the menu.

Click the [model](preview.md#view-a-model) or press **Tab** to focus it. Opening a file leaves the arrow keys available for browsing until the model has focus.

| Key | Action |
|---|---|
| Arrow keys | Rotate |
| **Shift** + arrow keys | Move the model across the view |
| **+** and **−** | Zoom in and out |
| **F** | Fit the model |
| **1**, **3**, **7**, **0** | Switch to front, side, top or isometric view |

These keys take priority over assigned shortcuts while the model has focus. Press **Tab** to move to the next control. **Esc** still closes the viewer.
