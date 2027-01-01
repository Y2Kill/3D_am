# Libraries

Choose **Library → Connect Library…** and select the folder of an existing library. The first connection opens as the current library. To create a library, see [Create a library](import.md#create-a-library).

The **current** library appears in bold with “(current)” in [Navigation](navigation.md). Imports, edits, jobs, backups and Trash belong to this library. You can browse and search the other libraries while they stay open for reading.

## Library menu

Right-click a library name in Navigation. Choose **Make Current** to work in that library. The previous library stays connected. If asked about drafts or jobs, cancel to keep your current selection. Unfinished jobs wait for their library to become current again.

Use **Rename…** on the current library to change the displayed name. A matching name shows a warning. The folder and ID stay the same. Choose **Disconnect** in the confirmation window to remove the connection. Close other writers first. **Show in Folder** opens the library folder.

**Disconnect** removes the connection from this profile and leaves every file on disk. Disconnect a removable library before ejecting it.

## Library properties

Choose **Library → Properties** for the current library, or **Properties** on a connected library. Check the path, indexed asset count, size on disk, versions, file system and write access. Choose **Show in Folder** to open the folder. You can close Properties while the size is being calculated. **Copy** includes the available details but leaves out the library name and path. If the library is unavailable, check the reason shown under **Access**.

## Search across libraries

Next to the [search box](search.md), switch from **This Library** to **All Libraries**. Cards and the table identify the library for each result. Saved searches remember the scope. Select an asset to see its [details](details.md), [files](files.md) and preview.

Results appear as libraries become available. Check **Skipped** above the results for missing libraries and the reason for each omission. Choose **Refresh** to include a library that finished opening later. Until you refresh, your rows stay in place.

To change an asset in another library, check its library name and choose **Make Library Current and Edit**. If the library is busy or read-only, you can keep browsing. For a selection spanning libraries you can copy IDs or export to a folder outside the libraries. Select assets in the current library to edit them together.

## Reconnect a library

If a drive is missing, reconnect it and choose **Retry** on its library name. If its folder or drive letter changed, choose **Locate…** and select the new folder. The library ID must match. A copy with the same ID cannot be connected a second time. If pending changes require write access to the drive, make it writable before retrying.

## Startup and order

Open **File → Settings… → Libraries**. Choose **Last current library**, **Start page** or a library by name under **Open at startup**, then choose **Apply** or **OK**.

Select a connected library and use **Move Up** or **Move Down** to change the order. The current library stays first. Moving, connecting and disconnecting take effect immediately, even if you later cancel the Settings dialog.
