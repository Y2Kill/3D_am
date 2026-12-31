# Trash

Trash commands apply to the [current library](libraries.md) only.

[Manage Tags & Categories](manage-tags.md#review-file-changes) counts Assets in Trash separately and leaves them unchanged. Restore them before editing.

Select one or more Assets and press **Delete** in the catalog, or choose **Asset → Move to Trash**. The command also appears in the context menu and [Command Palette](palette.md). Delete edits text while an input field has focus.

Moving Assets needs no deletion confirmation. Pending drafts are [written first](bulk-edit.md). The status bar shows how many Assets moved. Choose **Undo** to restore that batch before the next Trash operation.

Choose **Library → Show Trash**, click **Trash** in [Navigation](navigation.md) or search for **in:trash**. Select Assets and choose **Asset → Restore** to return them to the library. Editing and setting a cover are unavailable in Trash. If an Asset moved there while it had a pending draft, restore it and choose **Retry** in Details.

The status bar shows **Trash · N assets** for the current results. **Trash is empty.** means there are no deleted Assets. If a search in Trash has no matches, **Clear Filters** shows all of Trash. If there are no deleted Assets, the view stays in Trash and shows **Trash is empty.**

## Delete permanently

In Trash, choose **Asset → Delete Permanently…** to delete the selected Assets. **Library → Empty Trash…** deletes everything in Trash, even when the search shows only some Assets.

Check the number of Assets, total ZIP size in bytes and number of unwritten drafts. Permanent deletion discards drafts for deleted Assets. **Cancel** is the default. To proceed, choose **Delete Permanently** or **Empty Trash**. Once deleted, an Asset cannot be restored with Undo.

[Progress and results](bulk-edit.md#progress-and-results) show which Assets were processed. Stopping a job leaves completed deletions in effect.

## Recover after permanent deletion

Check for a [backup](backup.md#restore-selected-assets) that still contains the Asset. A copy made after the deletion cannot recover it. If the Asset was already in Trash when the backup was made, the copy must include Trash. Review the library and Asset IDs before replacing any current version. To inspect the copy separately, [restore to a new library](backup.md#restore-to-a-new-library).
