# Details

Select an Asset to read its description, properties and available metadata. Expand **Properties** to see its ID, revision, file count and size. Right-click a value and choose **Copy value** to reuse it in a command.

Use **Tab** to reach a section heading and **Space** to expand or collapse it. Select multiple Assets for a summary of the selection.

## Edit details

Select one Asset and choose **Asset → Edit Details…** or **Edit details…** in Details. Pick a field and an action, then choose **Apply to draft**. You can keep editing while the previous draft is being written. The next changes go into a separate revision.

- Enter the title and description as plain text. **Clear** removes a field.
- Start typing a tag for suggestions from the library dictionary. **Add** skips a tag that differs only in case or spacing. **Remove** deletes all matching spellings. **Replace item** writes one tag at the first match, so replacing `pla` with `PLA` also fixes the spelling. You can also replace a single category. Use **Replace list** with a JSON array such as `["Oak", "Furniture"]` to set the complete list.
- Enter one category path as `["Furniture", "Seats"]`. To replace all paths, enter an array of paths such as `[["Furniture", "Seats"], ["Office"]]`.
- Edit authors, license, links, dates and custom values as JSON. For a custom decimal, enter `"820"` and put `mm` in **Unit**. Use `false` for a boolean. See [metadata commands](../cli.md#edit-metadata-and-organize-a-library) for field definitions.
- To change the cover, select an image in [Files](files.md), expand **Cover** and choose **Set as Cover**. The draft shows the [original file name](files.md#original-names) of the chosen image.

## Suggestions

When suggestions are available, expand **Suggestions**. A question mark and the word **Suggested** distinguish each proposal from saved values. The row shows the field, value, handler and version, basis and confidence.

- **Confirm** adds the value and its supporting claim to your draft. **Confirm all** accepts every supported suggestion. For competing values of the same scalar field, choose one.
- **Record rejection** adds a rejection claim to the draft. Writing it also dismisses that suggestion for the current basis.
- **Dismiss** hides the proposal locally and removes any pending decision for that row. **Dismiss all** does this for all open proposals. Dismissal alone leaves the ZIP revision unchanged.

Before writing, the last choice for a row wins. If only **Dismiss** is available, hover over it for the reason. A missing unit or unsupported target prevents writing a claim. A changed or missing proposal can stop a write. Review the draft and the current suggestions before retrying or discarding.

For several selected Assets use [Bulk edit](bulk-edit.md). [Restore](trash.md) an Asset before editing it or setting its cover.

## Write or discard

Details shows the pending actions. Reverting a change to its original value removes that action. The catalog search and thumbnail update after writing. Drafts are stored in the settings directory for each library. Safe mode keeps saved drafts and disables editing.

By default, moving to another Asset or selecting several Assets starts a background write. Leaving the full viewer also starts a write. To save only by command, change [Write changes](appearance.md#write-changes). Use **Edit → Write Changes** (Ctrl+S) for pending drafts or **Edit → Discard Changes** to drop them. Both commands are also on the status bar and in the command palette.

If another process owns the library, the writer waits. For a failed write, check the current revision and the list in Details. **Retry** reapplies your actions to the current version. Where a supporting claim prevents a replacement, confirm its removal only if you want to lose that claim. **Discard** in Details drops just this Asset's draft.

When closing the window or switching libraries, wait for active writes. For remaining drafts choose **Write**, **Discard** or **Cancel**. Reopening a library with saved drafts presents the same choices. **Cancel** keeps them available for review.
