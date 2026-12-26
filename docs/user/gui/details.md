# Details

For a result in another library, use [Make Library Current and Edit](libraries.md#search-across-libraries).

Select one Asset to see its title, tags, categories, formats and status. Expand **Properties** for file count, size, dates, revision and ID. **Publisher** is read-only under **Authors & License**. Select text to copy it or right-click and choose **Copy value**. Selecting several Assets opens [Bulk edit](bulk-edit.md).

Details opens in reading mode. Clicking a row, typing or scrolling over it leaves your draft unchanged. Use **Tab** to reach a section heading and **Space** to expand or collapse it. The workspace remembers your choices.

## Edit in place

Double-click a row, click its pencil, or use **Tab** and the arrow keys to focus the row and press **F2**. Only one row opens at a time.

- **Enter** or **Confirm** accepts the row. **Shift+Enter** inserts a line break in Description or Notice.
- **Esc** or **Cancel** abandons the whole row, including changes to chips and checkboxes.
- Moving to another row confirms your changes. Leaving an unchanged row makes no edit. If a value is invalid, correct it or press **Esc** before moving on.
- Clearing the text removes the value. Use the [editor window](#edit-details) to store an empty string. A saved empty string, zero and **False** all count as values.
- **Not written** marks a pending change. **Undo** reverses that field's change. **Write changes** and **Discard** appear below the sections when a draft exists.

### Not filled in

Empty optional fields are hidden. At the end of Details, expand **Not filled in** to see how many you can add. Choose **+ Description**, **+ License** or a custom field to edit it in its usual section. Press **Esc** to hide the empty row again. The section disappears when all fields are filled.

## Edit details

Choose **Edit details…** in the panel or **Asset → Edit Details…**. The window stays open while you use the catalog. **Previous** and **Next** follow the current catalog order and update the selection. Select exactly one Asset to see its form.

Choose a section on the left to scroll to it. The window and Details share one draft. Starting a row edit in Details while the window is open takes you to the same field in the window. Background updates preserve unfinished input and tag suggestions.

- Choose **+** beside **Not set** to open a field. Press **Enter** to accept the displayed value, including an empty string where allowed. Choose **×** to remove a value.
- Change an author's name or role together. Use **+ Add author** for another author. Under **Links and dates**, enter an absolute URL and a relation key such as `source` or `project-page`. A simple key starts with a lowercase letter and can include lowercase letters, digits, underscores and hyphens. Plugin keys are also supported.
- A message below a field explains an error. Click the message at the bottom to return to that field. Correct the input or press **Esc** before switching Assets, writing or closing.
- **Close** keeps the draft. **Ctrl+S** writes pending drafts. You can keep editing during a write. Later changes go into the next revision.
- In safe mode, with read-only access, or in [Trash](trash.md), you can review the form with editing disabled.

To change the cover, select an image in [Files](files.md), expand **Cover** in Details and choose **Set as Cover**. The draft shows its [original file name](files.md#original-names).

## License

Edit the name, SPDX expression, URL, notice or file reference independently. Changing the name keeps the other details. Check that they still apply. Choose a license file by its original name from the files in this Asset.

## Custom fields

The field definition determines the control. Edit a number and its unit together. Choose one option for an enumeration or check several for a multiple-choice field. Enter a timestamp in UTC, for example `2026-01-01T12:30:00Z`. A file reference selects a file in the Asset. Unknown and plugin field types are read-only.

## Tags and categories

Right-click a chip and choose **Manage Tags…** or **Manage Categories…** to open the [library manager](manage-tags.md) at that value.

Type in **Add tags**. The list includes dictionary entries and tags found on active Assets. Each result shows the number of Assets using the tag. **Not in dictionary** means the spelling comes from the library. Results show exact names first, then aliases, accepted synonyms, prefixes and matches inside a word. **Enter** uses the preferred spelling for an exact name or alias. To use a synonym, select it from the list. For example, type `pla` and press **Enter** to use `PLA` if that is the preferred spelling. Choose **Keep "pla" as typed** to use your own spelling. Paste several tags separated by commas or line breaks.

In the dock, **Enter** adds the text as a tag. Press **Enter** again with the input empty to confirm the row. To replace a tag, remove it and add the new spelling.

The chips show the spelling on this Asset and wrap to fit the panel. Hover over a shortened chip for its full text. While editing, focus a chip and press **Delete** or choose **×**. In the editor window removed items stay crossed out until the draft is written. **Undo** reverses an addition or removal.

Search a full category path or open **Choose categories…**. Check the paths to assign. Checking **Furniture / Seats** leaves **Furniture** itself unchanged.

## Suggestions

Choose [State → Needs review](filters.md#state) to work through Assets with pending suggestions. When you resolve the last suggestion on an Asset, the selection moves to the next result, or to the previous one at the end of the list. Other draft changes stay with the Asset.

**Dismiss** updates the list immediately. For **Confirm** and **Record rejection**, the list updates when the draft is written. In manual mode, choose **Write Changes** to apply those decisions.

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
