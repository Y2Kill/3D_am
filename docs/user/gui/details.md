# Details

Select an Asset to read its description, properties and available metadata. Expand **Properties** to see its ID, revision, file count and size. Right-click a value and choose **Copy value** to reuse it in a command.

Use **Tab** to reach a section heading and **Space** to expand or collapse it. Select multiple Assets for a summary of the selection.

## Edit details

Select one Asset and choose **Edit details…**. Pick a field and an action, then choose **Apply to draft**. You can keep editing while the previous draft is being written. The next changes go into a separate revision.

- Enter the title and description as plain text. **Clear** removes a field.
- Add or remove one tag at a time. Start typing for suggestions from the library dictionary. Use **Replace item** to change one tag or category and keep the others. Use **Replace list** with a JSON array such as `["Oak", "Furniture"]` to set the complete list.
- Enter one category path as `["Furniture", "Seats"]`. To replace all paths, enter an array of paths such as `[["Furniture", "Seats"], ["Office"]]`.
- Edit authors, license, links, dates and custom values as JSON. For a custom decimal, enter `"820"` and put `mm` in **Unit**. Use `false` for a boolean. See [metadata commands](../cli.md#edit-metadata-and-organize-a-library) for field definitions.
- To change the cover, select an image in [Files](files.md), expand **Cover** and choose **Set as Cover**.

## Write or discard

Details shows the pending actions. Reverting a change to its original value removes that action. The catalog search and thumbnail update after writing. Drafts are stored in the settings directory for each library. Safe mode keeps saved drafts and disables editing.

By default, moving to another Asset or selecting several Assets starts a background write. Leaving the full viewer also starts a write. To save only by command, change [Write changes](appearance.md#write-changes). Use **Edit → Write changes** (Ctrl+S) for pending drafts or **Edit → Discard** to drop them. Both commands are also on the status bar and in the command palette.

If another process owns the library, the writer waits. For a failed write, check the current revision and the list in Details. **Retry** reapplies your actions to the current version. Where a supporting claim prevents a replacement, confirm its removal only if you want to lose that claim. **Discard** in Details drops just this Asset's draft.

When closing the window or switching libraries, wait for active writes. For remaining drafts choose **Write**, **Discard** or **Cancel**. Reopening a library with saved drafts presents the same choices. **Cancel** keeps them available for review.
