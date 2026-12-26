# Catalog

In [All Libraries](libraries.md#search-across-libraries), the card and the Library column show where each asset belongs.

Each card or row represents one Asset. Press **Ctrl+Shift+T** to switch between **View → Cards** and **View → Table**. Select an Asset to see its [Details](details.md), [Preview](preview.md) and [Files](files.md).

![Table view with an Asset selected](images/catalog.png)

## Resume a selection

When you close the window or switch Libraries, the catalog remembers the current selected Asset for that Library. On your next visit it selects the Asset and scrolls to it if it appears on the first page of results. Each Library has its own selection.

If the Asset is in Trash, missing, filtered out or on a later page, the catalog leaves the selection empty. Safe mode skips this step. Selecting an Asset and leaving it without edits does not change its revision.

## Empty results

If no Assets match your search or filters, choose **Clear Filters** to clear the search and filters in the current view. In Trash this shows all deleted Assets. An empty Library needs its [first import](quick-start.md#import-a-model).

Without a selection, Preview, Details and Files each show a prompt. Click **Press F1 for help.** or focus the prompt and press **F1** to open that panel’s guide.

## Asset menu

Right-click in the catalog to open the **Asset** menu. Commands that cannot be used with the current selection are disabled.

- Choose **Open** or **Open in New Window** to browse the [selected Assets](viewer.md).
- Choose **Edit Details…** for [one Asset](details.md#edit-details). Select two or more to use [Edit N Assets…](bulk-edit.md). The command shows the selection size.
- Choose **Copy ID** to copy one ID per selected Asset, one per line.
- The last group contains **Move to Trash**, **Restore** and **Delete Permanently…**. Use **Library → Show Trash** to [restore or permanently delete Assets](trash.md).

## Compare Assets

Click a column heading to sort the table. Use **View → Sort By** in either view. Hold **Ctrl** to select individual Assets or **Shift** to select a range. Press **Enter** to open the [Asset viewer](viewer.md).

In Cards, use **View → Card Fields** to choose what appears below each image. Use **Workspace → Save Workspace As…** to keep a layout under a new name.

Cards mark [drafts](details.md#write-or-discard) in the top left. An asterisk means unsaved changes, an ellipsis means writing or waiting, and a cross means the write failed. Hover over a mark for its meaning. In Table, enable the **Changes** column for the same status.
