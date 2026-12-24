# Details

Select an Asset to read its description, properties and available metadata. Expand **Properties** to see its ID, revision, file count and size. Right-click a value and choose **Copy value** to reuse it in a command.

Use **Tab** to reach a section heading and **Space** to expand or collapse it. Select multiple Assets for a summary of the selection.

## Edit in place

In **Main**, edit the title, description, authors or license. Use **Tab** and **Shift+Tab** to move between controls. **F2** selects the text of the focused input. **Enter** confirms a line and **Esc** cancels the current input. Use **Shift+Enter** for a line break in the description. Leaving a changed field adds the edit to the draft. **Enter** and **Set** also confirm the input. Switching Assets, closing the window or choosing **Write changes** includes the field you are typing in. A background refresh keeps your input and open tag suggestions.

## License

Changing the name in **Main** replaces the license with the new name alone. Check the read-only details below the name first. To keep or change the SPDX expression, URL, notice or file reference, use [Edit details…](#edit-details) to edit the whole license.

## Custom fields

**Fields** uses the field definition to show a text box, number with unit, date, choice list or flag. Edit the number and unit together. Leaving both controls confirms one change. If an error appears under the field, correct the value or press **Esc**. A date shown for **No value** stays unset until you change it or choose **Set**. **Clear** removes the value. Setting an empty string, zero or **False** stores a value. **Not written** marks pending changes. The count and **Write changes** and **Discard** controls are at the bottom. A single draft can contain edits to several fields and is written in one revision.

## Tags and categories

Right-click a chip and choose **Manage Tags…** or **Manage Categories…** to open the [library manager](manage-tags.md) at that value.

In **Classification**, type in **Add tags**. The list includes dictionary entries and tags found on active Assets. Each result shows the number of Assets using the tag. **Not in dictionary** means the spelling comes from the library. Results show exact names first, then aliases, accepted synonyms, prefixes and matches inside a word. **Enter** uses the preferred spelling for an exact name or alias. To use a synonym, select it from the list. For example, type `pla` and press **Enter** to use `PLA` if that is the preferred spelling. Choose **Keep "pla" as typed** to use your own spelling. Paste several tags separated by commas or line breaks.

The chips show the spelling on this Asset and wrap to fit the panel. Hover over a shortened chip for its full text. Focus a chip and press **Delete** or choose **×**. Removed items stay crossed out until the draft is written. **Undo** reverses an addition or removal.

Search a full category path or open **Choose categories…**. Check the paths to assign. Checking **Furniture / Seats** leaves **Furniture** itself unchanged.

## Edit details

Select one Asset and choose **Asset → Edit Details…** or **Edit details…** in Details. Pick a field and an action, then choose **Apply to draft**. You can keep editing while the previous draft is being written. The next changes go into a separate revision.

- Enter the title and description as plain text. **Clear** removes a field.
- Start typing a tag for suggestions from the library and its dictionary. **Add** skips a tag that differs only in case or spacing. **Remove** deletes all matching spellings. For **Replace item**, enter the old item in **Replace** and the new item in **With**. The operation writes one tag at the first match, so replacing `pla` with `PLA` also fixes the spelling. You can also replace a single category. Use **Replace list** with a JSON array such as `["Oak", "Furniture"]` to set the complete list.
- Enter one category path as `["Furniture", "Seats"]`. To replace all paths, enter an array of paths such as `[["Furniture", "Seats"], ["Office"]]`.
- Edit authors, license, links, dates and custom values as JSON. For a custom decimal, enter `"820"` and put `mm` in **Unit**. Use `false` for a boolean. See [metadata commands](../cli.md#edit-metadata-and-organize-a-library) for field definitions.
- To change the cover, select an image in [Files](files.md), expand **Cover** and choose **Set as Cover**. The draft shows the [original file name](files.md#original-names) of the chosen image.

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
