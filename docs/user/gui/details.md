# Details

For a result in another library, use [Make Library Current and Edit](libraries.md#search-across-libraries).

Select one Asset to see its title, tags, categories, formats and status. Expand **Properties** for file count, size, dates, revision and **Copy ID**. Hover over the button to see the ID. **Publisher** is read-only under **Authors & License**. Select text to copy it or right-click and choose **Copy Value**. Selecting several Assets opens [Bulk edit](bulk-edit.md).

Details opens in reading mode. Clicking a row, typing or scrolling over it leaves your draft unchanged. Use **Tab** to reach a section heading and **Space** to expand or collapse it. The workspace remembers your choices.

## Attention note

Select one [marked Asset](catalog.md#mark-for-attention). In **Attention Note…**, enter one line about what to check. Press **Enter** or move focus away to save. Press **Esc** to discard the text you just entered. Empty the field to remove the note and keep the flag.

The note saves separately from **Edit Details…** and **Write Changes**. Search can find the flag. The text stays out of search results and Asset metadata.

## Edit in place

Double-click a row, click its pencil, or use **Tab** and the arrow keys to focus the row and press **F2**. Only one row opens at a time.

- **Enter** or **Confirm** accepts the row. **Shift+Enter** inserts a line break in Description or Notice.
- **Esc** or **Cancel** abandons the whole row, including changes to chips and checkboxes.
- Moving to another row confirms your changes. Leaving an unchanged row makes no edit. If a value is invalid, correct it or press **Esc** before moving on.
- Clearing the text removes the value. Use the [editor window](#edit-details) to store an empty string. A saved empty string, zero and **False** all count as values.
- **Not written** marks a pending change. **Undo** reverses that field's change. **Write Changes** and **Discard** appear below the sections when a draft exists.

### Not filled in

Empty optional fields are hidden. At the end of Details, expand **Not Filled In** to see how many you can add. Choose **+ Description**, **+ License** or a custom field to edit it in its usual section. Press **Esc** to hide the empty row again. The section disappears when all fields are filled.

## Edit details

Choose **Edit Details…** in the panel or **Edit → Edit Details…**. The window stays open while you use the catalog. The arrows beside the position counter follow catalog order and update the selection. Select exactly one Asset to see its form.

![Edit Details with section navigation](images/edit-details.png)

Choose a section on the left to scroll to it. On a narrow window, labels move above their fields. The footer counts pending changes only while you have edits. Hover over a suggestion for its origin. With several suggestions you can confirm or dismiss them together. The window and Details share one draft. Starting a row edit in Details while the window is open takes you to the same field in the window. Background updates preserve unfinished input and tag suggestions.

- Choose **+** beside **Not set** to open a field. Press **Enter** to accept the displayed value, including an empty string where allowed. Use **×** to remove the value entirely from Title, Description, custom text, dates, choices and file fields. Erase the text to remove a license detail, number, URL or timestamp.
- Change an author's name or role together. Use **Add Author** for another author. Under **Links and dates**, enter a full address such as `https://example.com/page` and a relation key such as `source` or `project-page`. The editor trims spaces around the address when you save it or move it to Sources. A simple key starts with a lowercase letter and can include lowercase letters, digits, underscores and hyphens. Plugin keys are also supported.
- A message below a field explains an error. Click the message at the bottom to return to that field. Correct the input or press **Esc** before switching Assets, writing or closing.
- **Discard** drops this Asset’s edits. For more than one change, check the count and confirm. **Close** keeps the draft. **Ctrl+S** writes pending drafts. You can keep editing during a write. Later changes go into the next revision.
- In safe mode, with read-only access, or in [Trash](trash.md), you can review the form with editing disabled.

To change the cover, select an image in [Files](files.md), expand **Cover** in Details and choose **Set as Cover**. The draft shows its [original file name](files.md#original-names).

## Sources

In **Details**, expand **Sources** to see where the Asset came from. Hover over a link for the address or choose **Copy Link**. In both **Sources** and **Links**, only HTTP and HTTPS links open in the browser. You can still copy other addresses.

Choose **Edit Details… → Sources → Add Source**. Select a type and enter a name, a link or both. Start typing a name to pick an existing source from this library. A suggestion fills all three fields. You can keep typing while the list loads. An unfamiliar type from a file keeps its original spelling.

For **Telegram channel**, enter `@example_models` or `t.me/s/example_models` in either field and press **Tab**. Check the name **example_models** and link `https://t.me/example_models`. A post such as `t.me/example_models/42` keeps its post number. For private or invitation links, enter a name yourself if needed. No network lookup takes place. An existing value in the other field stays intact. If a post or invitation in the name field needs the occupied link field, clear the link or correct the name.

**From folder name · not confirmed** marks a guess made during import. **Confirm** keeps the source and records your confirmation. **Remove** deletes the whole source. Before writing, **Undo** restores its last saved values. A new, unwritten source disappears immediately when removed. If a source supports another value, undo its removal or discard the draft. Use **Retry** after the problem is resolved.

Under **Links and dates**, **Move to Sources** moves a link with the relation `source` into the same draft. Recognized Telegram links become Telegram channels. Other addresses become websites. An existing match stays unchanged. [Write or discard](#write-or-discard) these changes together with the other edits.

## License

Edit the name, SPDX expression, URL, notice or file reference independently. Changing the name keeps the other details. Check that they still apply. Choose a license file by its original name from the files in this Asset.

## Custom fields

The field definition determines the control. Edit a number and its unit together. Choose one option for an enumeration or check several for a multiple-choice field. Enter a timestamp in UTC, for example `2026-01-01T12:30:00Z`. A file reference selects a file in the Asset. Unknown and plugin field types are read-only.

## Tags and categories

Right-click a chip and choose **Manage Tags…** or **Manage Categories…** to open the [library manager](manage-tags.md) at that value.

Type in **Add tags**. The list includes dictionary entries and tags found on active Assets. Each result shows the number of Assets using the tag. **Not in dictionary** means the spelling comes from the library. Results show exact names first, then aliases, accepted synonyms, prefixes and matches inside a word. **Enter** uses the preferred spelling for an exact name or alias. To use a synonym, select it from the list. For example, type `pla` and press **Enter** to use `PLA` if that is the preferred spelling. Choose **Keep "pla" as typed** to use your own spelling. Paste several tags separated by commas or line breaks.

In the dock, **Enter** adds the text as a tag. Press **Enter** again with the input empty to confirm the row. To replace a tag, remove it and add the new spelling.

The chips show the spelling on this Asset and wrap to fit the panel. Hover over a shortened chip for its full text. While editing, focus a chip and press **Delete** or choose **×**. In the editor window removed items stay crossed out until the draft is written. **Undo** reverses an addition or removal.

Search a full category path or open **Choose Categories…**. Check the paths to assign. Checking **Furniture / Seats** leaves **Furniture** itself unchanged.

## Suggestions

Choose [State → Needs review](filters.md#state) to work through Assets with pending suggestions. When you resolve the last suggestion on an Asset, the selection moves to the next result, or to the previous one at the end of the list. Other draft changes stay with the Asset.

**Dismiss** updates the list immediately. For **Confirm** and **Record Rejection**, the list updates when the draft is written. In manual mode, choose **Write Changes** to apply those decisions.

In Edit Details, the section list counts suggestions. Each row shows the proposed value and confidence as a percentage when available. Use **More → Record Rejection** to keep a record of your decision.

In the panel, expand **Suggestions**. A question mark and the word **Suggested** distinguish each proposal from saved values. The row shows the field, value, handler and version, basis and confidence.

- **Confirm** adds the value and its supporting claim to your draft. **Confirm All** accepts every supported suggestion. For competing values of the same scalar field, choose one.
- **Record Rejection** adds a rejection claim to the draft. Writing it also dismisses that suggestion for the current basis.
- **Dismiss** hides the proposal locally and removes any pending decision for that row. **Dismiss All** does this for all open proposals. Dismissal alone leaves the ZIP revision unchanged.

Before writing, the last choice for a row wins. If only **Dismiss** is available, hover over it for the reason. A missing unit or unsupported target prevents writing a claim. A changed or missing proposal can stop a write. Review the draft and the current suggestions before retrying or discarding.

For several selected Assets use [Bulk edit](bulk-edit.md). [Restore](trash.md) an Asset before editing it or setting its cover.

## Write or discard

Details shows the pending actions. Reverting a change to its original value removes that action. The catalog search and thumbnail update after writing. Drafts are stored in the settings directory for each library. Safe mode keeps saved drafts and disables editing.

By default, moving to another Asset or selecting several Assets starts a background write. Leaving the full viewer also starts a write. To save only by command, change [Write changes](diagnostics.md#write-changes). Use **Edit → Write Changes** (Ctrl+S) for pending drafts or **Edit → Discard Changes** to drop them. Both commands are also on the status bar and in the command palette.

If another process owns the library, the writer waits. For a failed write, check the current revision and the list in Details. **Retry** reapplies your actions to the current version. Where a supporting claim prevents a replacement, choose **Replace** only if you want to lose that claim. **Discard** in Details drops just this Asset's draft.

When closing the window or switching libraries, wait for active writes. For remaining drafts choose **Write**, **Discard** or **Cancel**. Reopening a library with saved drafts presents the same choices. **Cancel** keeps them available for review.

## Sensitive cover

The Edit Details cover follows [Sensitive assets](catalog-settings.md#sensitive-assets). Adding a matching tag to a draft blurs the picture immediately. Removing the last matching saved tag takes effect after the change is written. Use **Show** in Preview to see the picture temporarily.
