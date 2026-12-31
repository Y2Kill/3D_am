# Trash

Trash commands apply to the [current library](libraries.md) only.

[Manage Tags & Categories](manage-tags.md#review-file-changes) counts Assets in Trash separately and leaves them unchanged. Restore them before editing.

## Move to Trash

Select one or more Assets and press **Delete** in the catalog, or choose **Asset → Move to Trash**. The command also appears in the context menu and [Command Palette](palette.md). The shortcut only moves Assets when the cards or table have focus, even if you assign another shortcut. In the [Files list](files.md#file-menu), Delete asks to remove the current file. In a text field, Delete edits text.

Confirm with **Move to Trash** or press **Esc** to cancel. Select **Don't ask again** and confirm to skip future move prompts. Turn them back on in [General → Editing](diagnostics.md#write-changes). Permanent deletion always requires confirmation.

Pending drafts are [written first](bulk-edit.md). With manual writing, choose **Write and Move to Trash** or leave **Cancel** selected. If you disabled the move prompt, you still need to confirm writing. Assets with failed writes are skipped. The status bar shows how many Assets moved. Choose **Undo** to restore that batch before the next Trash operation.

In the main menu, **Move to Trash** gives way to **Restore** and **Delete Permanently…** for deleted Assets. A mixed selection shows all three disabled. To act on deleted Assets, switch to Trash first.

Choose **Library → Show Trash**, click **Trash** in [Navigation](navigation.md) or search for **in:trash**. Select Assets and choose **Asset → Restore** to return them to the library. Editing and setting a cover are unavailable in Trash. If an Asset moved there while it had a pending draft, restore it and choose **Retry** in Details.

The status bar shows **Trash · N assets** for the current results. **Trash is empty.** means there are no deleted Assets. If a search in Trash has no matches, **Clear Filters** shows all of Trash. If there are no deleted Assets, the view stays in Trash and shows **Trash is empty.**

## Delete permanently

In Trash, choose **Asset → Delete Permanently…** to delete the selected Assets. **Library → Empty Trash…** deletes everything in Trash, even when the search shows only some Assets.

Check the number of Assets, total ZIP size in bytes and number of unwritten drafts. Permanent deletion discards drafts for deleted Assets. **Cancel** is the default. To proceed, choose **Delete Permanently** or **Empty Trash**. Once deleted, an Asset cannot be restored with Undo.

[Progress and results](bulk-edit.md#progress-and-results) show which Assets were processed. Stopping a job leaves completed deletions in effect.

## Recover after permanent deletion

Check for a [backup](backup.md#restore-selected-assets) that still contains the Asset. A copy made after the deletion cannot recover it. If the Asset was already in Trash when the backup was made, the copy must include Trash. Review the library and Asset IDs before replacing any current version. To inspect the copy separately, [restore to a new library](backup.md#restore-to-a-new-library).
