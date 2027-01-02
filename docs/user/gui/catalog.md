# Catalog

The toolbar shows icons beside command names. The eye opens an Asset for viewing. The window icon opens a separate window. On a file, the arrow pointing out of a square opens an external application.

The toolbar offers **Import…**, **New Asset…**, **Switch Workspace…** and **Command Palette…**. To start with just a title, choose [New Asset](files.md#new-asset) in the Asset menu or right-click an empty area.

Right-click a card or row for actions on the selection. Select two or more live Assets for **Edit N Assets…**. In Trash, use **Restore** or **Delete Permanently…**.

In [All Libraries](libraries.md#search-across-libraries), the card and the Library column show where each asset belongs.

Each card or row represents one Asset. The highlighted **Cards** or **Table** button beside the search box shows the current view. Tab to the pair, then use the arrow keys or Space. Press **Ctrl+Shift+T** to switch between **View → Cards** and **View → Table**. Select an Asset to see its [Details](details.md), [Preview](preview.md) and [Files](files.md).

![Table view with an Asset selected](images/catalog.png)

## Thumbnails

Use **Size** next to **Sort** to choose Small, Medium or Large. A custom size appears in pixels. In Table, **Row Height** changes the row size and shows the Thumbnail column. Each view keeps its own size.

The thumbnail size sets the minimum image width. Cards share spare space across each row. If a single card cannot fit, its picture shrinks without changing the saved size.

The catalog tries the Asset's images first. If none can be shown, it looks for a [picture saved in a project](preview.md#project-pictures) in up to eight of the largest supported files. Only visible cards and rows request these pictures. A 3MF card can show a slicer's picture even if the catalog previously rendered that model.

If it finds no usable picture within the preview limits, the catalog looks for STL files first, then PLY, then OBJ and finally 3MF. It renders the largest file of the first format it finds. Safe mode skips rendering. If that model cannot be shown, the catalog skips the thumbnail. You can still select another model in [Files](files.md). A **3D** badge on a card identifies a model thumbnail. The same image appears in the optional Thumbnail column in Table. Hover over **i** on a card for details, including why a damaged or oversized model was skipped.

Model thumbnails use the [saved up axis](preview.md#choose-the-up-axis), or Z if none is saved. Changing the view in Preview affects the thumbnail only when you save the orientation. A thumbnail leaves the Asset and its Cover unchanged.

The catalog draws models as their cards or rows come into view. It keeps thumbnails in memory for read-only Libraries. Safe mode skips model thumbnails. If 3D is unavailable, the catalog can still show previously cached thumbnails.

## Resume a selection

When you close the window or switch Libraries, the catalog remembers the current selected Asset for that Library. On your next visit it selects the Asset and scrolls to it if it appears on the first page of results. Each Library has its own selection.

If the Asset is in Trash, missing, filtered out or on a later page, the catalog leaves the selection empty. Safe mode skips this step. Selecting an Asset and leaving it without edits does not change its revision.

## Empty results

If no Assets match your search or filters, choose **Clear Filters** to clear the search and filters in the current view. In Trash this shows all deleted Assets. An empty Library needs its [first import](quick-start.md#import-a-model).

Without a selection, Preview, Details and Files each show a prompt. Preview also has a **Press F1 for help.** link. Focus any of the three panels and press **F1** to open its guide.

## Mark for Attention

Select one or more Assets in the current library and press **Ctrl+M**. You can also choose **Edit → Mark for Attention** or by right-clicking a card or row. A flag appears on the card and beside the title in the table. Hover over the flag to read the [attention note](details.md#attention-note).

Use [State → Review → Marked for attention](filters.md#state) to return to these Assets. Editing an Asset or moving it to Trash keeps its mark. Choose **Clear Attention Mark** or press **Ctrl+Shift+M** to remove both the flag and the note. A mixed selection offers both commands. Marking it keeps existing notes. **Cancel Attention Changes** in the status bar cancels the entire selection before it is saved.

Marks belong to this library. They leave the Asset ZIP and revision unchanged. Exported Assets and independent copies do not carry them. To change a mark, open the library for writing outside safe mode.

If you used a tag for this purpose, switch to the current library and follow these steps.

1. Filter by that tag, select all results with **Ctrl+A** and press **Ctrl+M**. Check the flags.
2. Use [Bulk edit](bulk-edit.md) to remove the tag from the selection. Removing the tag changes the Assets and creates revisions.

## Asset menu

Right-click a card or table row to open its context menu. The main menu groups these actions under **Asset** and **Edit**. Commands that cannot be used with the current selection are disabled.

- Choose **Open** or **Open in New Window** to browse the [selected Assets](viewer.md).
- Choose **Edit Details…** for [one Asset](details.md#edit-details). Select two or more to use [Edit N Assets…](bulk-edit.md). The command shows the selection size.
- Hover over the optional ID column to see an Asset ID. Choose **Edit → Copy ID** to copy one ID per selected Asset, one per line.
- The last group contains **Move to Trash**, **Restore** and **Delete Permanently…**. Use **Library → Show Trash** to [restore or permanently delete Assets](trash.md).

## Compare Assets

By default, Title fills the space left by the other columns, which fit their headings and visible values. Resize or move a column to keep a custom layout. Click a column heading to sort the table. Use **View → Sort By** in either view. Hold **Ctrl** to select individual Assets or **Shift** to select a range. Press **Enter** to open the [Asset viewer](viewer.md).

In Cards, use **View → Card Fields** to choose what appears below each image, including **Tags**. Use **View → Thumbnail Size** to resize the images. In Table, use **View → Row Height** to adjust the rows. Select an Asset and choose **View → Columns…** to change the visible columns. Use **Workspace → Save Workspace As…** to keep a layout under a new name.

Cards mark [drafts](details.md#write-or-discard) in the top left. An asterisk means unsaved changes, an ellipsis means writing or waiting, and a cross means the write failed. Hover over a mark for its meaning. In Table, enable the **Changes** column for the same status.

## Sensitive assets

[Blur sensitive assets](catalog-settings.md#sensitive-assets) applies to cards and the Thumbnail column, including pictures saved in projects and rendered models. A picture may appear blurred while the tags load. Titles and tags remain visible. To exclude matching assets from the results, use a [filter](filters.md) such as -tag:nsfw.
