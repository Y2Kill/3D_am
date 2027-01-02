# Preview

Select an Asset to see its cover. The model stays unloaded until you choose it. The default picture area follows the panel width at a 4:3 ratio. Hover over the name for the full file name. The list below the preview shows the file name and position, for example **side.png — 2 of 3**. Open the list to see the names without numbers. Pick a picture from the list or select an image in [Files](files.md). A message appears if the image cannot be shown.

Right-click the preview to switch **Fit / 1:1** or change the **Background**. Try **Checkerboard** to see transparent areas. Use **Preview options → Preview Settings…** for [defaults](preview-settings.md).

Double-click the image or model, or press **Enter** in the catalog, to open the [Asset viewer](viewer.md).

## Browse images

Use **Previous image** and **Next image** below the picture, or press **Left** and **Right** with focus in Preview. The buttons follow the order in [Files](files.md), skip other file types and stop at the first and last images. Pick an [original file name](files.md#original-names) in the list to jump directly to an image. These controls reset the Files filter to **All** and select the same file.

## Project pictures

Select a Lychee (.lys), Blender (.blend or .blend1) or G-code (.gcode) file in **Files** to see the picture saved by its creator, if available. For 3MF, select the file and switch from **3D** to **2D** to see the slicer's picture. If the 3MF has no usable picture and the Asset has regular images, **2D** returns to the last image you viewed or the first available image.

The caption **Picture saved in** identifies the project. The list adds the selected project after the regular images and removes it when you select a different file. For 3MF, use **3D** to return to the model. A saved picture may show just one plate or an earlier state. It stays in the thumbnail cache at up to 512 pixels on the long edge. **Set as Cover** is unavailable for this picture.

Some projects have no picture. Others use unsupported formats, including Blender 5 headers and Zstandard compression. For large projects, reading the entire file can take time. Select another file to cancel. When a picture cannot be shown, use **Open** to try the project in another application. Safe mode disables external opening.

## Read text

Choose **Text** or select a text file in [Files](files.md). Preview reads TXT, Markdown and files named README, LICENSE or COPYING without an extension. When you first select an Asset with no regular images or viewable models, Preview tries the first supported project in file order. If there is no such project, the first text opens automatically. Use the arrows or list below the text to switch files.

Text wraps to fit the panel. Select text with the mouse or **Shift** and the arrow keys. Press **Ctrl+A** to select all and **Ctrl+C** to copy. The viewer is read-only. It shows Markdown and HTML as plain text and does not follow links.

Preview reads UTF-8, UTF-16 with a byte order mark and recognizable Windows-1251 text. For files larger than 1 MiB, you see the beginning and a notice. If the encoding is unclear or the file contains binary data, choose **Open** to try another application.

## View a model

Choose **3D**, or **Show 3D** when models are the only available view. Preview looks for STL first, followed by PLY, OBJ and 3MF. It opens the first file of the preferred format in file order. You can also select a specific model in [Files](files.md). For a slow load, a progress bar and **Cancel** appear. Selecting another file or closing Preview also cancels the load.

You can view ASCII and binary PLY 1.0 surfaces and polygon faces in OBJ files. The viewer draws the surface in gray, ignoring stored colors, normals and textures. It skips empty and degenerate faces. Complex or self-intersecting polygons and concave faces with more than 512 vertices may look different from the original. Point clouds and triangle strips cannot be displayed.

For OBJ, Preview shows all groups together. It opens the model without looking for MTL files or textures. If the file mixes polygon faces with curves or curved surfaces, only the polygon faces appear.

For **3MF**, Preview shows all build plates together as arranged in the project. The dimensions cover the entire layout, including gaps between plates. Preview converts each part to millimeters. If a part omits the unit, 3MF defines it as millimeters.

The viewer shows the 3MF mesh in gray. It skips support objects marked as `support` and ignores paint, materials and slicer settings. Slicer modifiers and negative volumes may appear as ordinary solid objects. A sliced `.gcode.3mf` file may contain no model to display. If the project requires an unsupported extension, Preview stops to avoid showing an incomplete model.

Drag with the left mouse button to rotate around the model. Drag with the middle or right button to move it. Roll the wheel to zoom toward the pointer. Choose **Fit** to bring the whole model back into view at the current angle. Right-click without dragging to choose **Front**, **Side**, **Top** or **Isometric**. For [keyboard controls](keyboard.md#3d-view), click the model or press **Tab** until it has focus.

Below the model, read its X × Y × Z dimensions and triangle count. **mm (assumed)** means the file does not specify units. Check the intended units before using these dimensions.

The model and its catalog thumbnail use the same lighting. The saved up axis determines the thumbnail view.

Choose a model from the list below the view or use **Previous model** and **Next model**. The list follows the original file order and skips other formats. Each new model starts fitted to the view. Switch to **2D** for pictures and **Set as Cover**. Returning to **3D** within the same Asset restores the model and camera.

The 3D view requires OpenGL 3.3 and is off in safe mode. If the view is unavailable, you can still browse files and images.

## Choose the up axis

OBJ files do not specify an up axis, so if a model exported with Y up appears sideways, switch from the default **Z Up** to **Y Up**.

If a model looks sideways, open **Up: Z** beside **Fit** above the model, or right-click the model and open the same menu. Choose **Z Up**, **Y Up** or **X Up** to point the positive file axis upward. **Upside Down** reverses the chosen axis. For example, **Up: -Y** points the negative Y axis upward. Each choice fits the whole model in an isometric view. You can rotate it freely from there. The dimensions still follow the file's X, Y and Z axes.

The choice follows this file in Preview and the viewer until you exit. **Save for This Model** saves immediately. **Save for All Models in Asset…** asks for confirmation and counts any different saved orientations it will replace. Choose **Save** to apply the orientation or **Cancel** to keep the saved values. This includes STL, PLY, OBJ and 3MF files. Watch progress in [Jobs](jobs.md). You can keep browsing while the job runs. Your Edit details draft stays open.

Saving changes Asset metadata and leaves the model files untouched. Saving **Z Up** removes the saved value. A replacement file keeps its saved orientation. In Trash, a read-only library or another connected library, you can try an orientation and see why saving is disabled in the menu. An unknown saved value displays Z with a warning. An incompatible field definition also blocks saving.

## Set as Cover

Choose **Set as Cover** above the picture to use the selected image on the catalog card. You can also right-click an image in [Files](files.md#file-menu) or run **Set as Cover** from the [Command Palette](palette.md). The button is disabled for the chosen cover, non-images, items in Trash and read-only editing. See [Write or discard](details.md#write-or-discard).

With **Cover** set to *automatic*, the catalog tries images in order of file size, largest first. **Set as Cover** is disabled for the current cover, including an automatic one. Choose a different image to change it.

When you [add files](files.md#add-files), the current automatic image is saved as the cover in the same change. A larger addition will then leave the cover in place. If the image has an unrecognized file type and cannot be saved as a cover, a warning lets you decide whether to continue. An Asset without a picture gets an automatic cover when an image becomes available. An unsaved cover choice stays in your draft.

## Sensitive pictures

With [blurring enabled](catalog-settings.md#sensitive-assets), select **Show** on a blurred picture to see this asset until you change the selection. This includes its other pictures and 3D views. **Show 3D** starts the model first. Select **Show** on its rendered frame to reveal it.

While the app checks tags, pictures stay blurred. If it cannot check the tags, you can still choose **Show**. Cards, table thumbnails and the Edit Details cover stay blurred. The setting and the files stay unchanged.
