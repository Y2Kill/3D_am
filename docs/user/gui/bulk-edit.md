# Bulk edit

To change a tag, a category branch or a custom field throughout the Library, use [Manage Tags & Categories](manage-tags.md). Its plan selects the affected Assets for you.

Select at least two Assets. Details shows the selection size. No edits are selected initially. When the catalog refreshes, the counts and estimate update. Your choices and unfinished input stay in place while the same Assets are selected. Changing the selection resets the form.

## Mixed values

A chip such as **Oak 3/7** means three of seven Assets have the tag. The count uses the [tag key](filters.md#tag-spellings). Select **+ all** to add it to the four missing Assets. Chips wrap to fit the panel. Choose **×** or focus a chip and press **Delete** to remove it from everyone. Categories work the same way. **Undo** cancels a pending decision.

Custom fields show the shared value or **Mixed** with the number of different values. **Keep** leaves the field alone, **Set** assigns a value and **Clear** removes it. Authors and License start blank because their different values are not shown. Add or remove an author by name, set or clear a license, or add or remove a source link by URL. For **Suggestions**, choose whether to keep, confirm, dismiss or record rejections for open proposals.

The estimate counts distinct Assets. **Up to** indicates a field that requires checking the actual Asset. Choose **Review changes…** for the exact plan.

You can also choose **Asset → Edit N Assets…**, use the context menu or open the [Command Palette](palette.md). For **Replace item**, enter the current item in **Replace**, then its replacement in **With**. **Replace list** sets the complete list. Enter a tag list such as `["Oak", "Furniture"]`, a category path such as `["Furniture", "Seats"]`, or an array of paths for **Replace list**. For one author use `{"name":"Ada"}`. For one link use `{"url":"https://example.org","rel":"source"}`. Quote strings, integers and decimals in JSON fields. Enter a unit separately. Title, description and dates are edited on one Asset at a time.

## Sources

In **Details** or **Edit N Assets…**, choose **Sources**. Enter a type and a name or address as in [Edit details](details.md#sources). For example, choose **Telegram channel** and enter `@example_models`. Suggestions come from the current library.

Choose **Add source**, **Remove source** or **Confirm source**. Matching uses the exact type and link plus the normalized name, ignoring case. Pick a suggestion to fill all three. Confirmation applies to matching guesses from folder names. Removing a source can fail on an Asset that uses it as evidence. Review the affected names and errors before you start.

## Review changes

When asked to clear or replace values, choose **Clear…** or **Replace…** to see the plan. **Cancel** keeps your current selection unchanged.

Pending drafts on the selection are written first. In manual mode choose **Write and Continue** or **Cancel**. An Asset with a failed draft is skipped. Open Details to retry or discard its draft.

The review shows names and changes for the first 200 affected Assets, counts the rest and lists errors and skips. **+** marks an addition, **−** a removal and **→** a replacement. For example, **Category: Figures → Characters** shows both values. Matching names include their sources. Hover over a row for the full values and Asset ID. **Unknown asset** includes the ID when a name is unavailable. Check the totals before choosing **Start changes**. **Cancel** closes the plan without submitting the bulk edit. Previously written drafts remain saved. Your choices stay in Details so you can revise the plan.

The plan reflects content when checked. If the library changes, cancel and review again for current counts. Execution repeats the checks. Only writing verifies all payload checksums and can reveal a busy file, insufficient space or a disk failure. Cancellation and concurrent edits can also change the result.

## Progress and results

You can start an edit while a background job such as Verify is running. The edit takes priority over queued background work. Verify keeps its progress while you edit. **Waiting for resources…** means the edit will start or continue when the resources it needs become available.

The label names the current Asset. The progress bar counts Assets that have finished all their edits. Each Asset is written separately. Multiple decisions are checked and queued together before the first write, then run in sequence. Expand the edit in [Job Center](jobs.md#job-center) to inspect individual fields. If one fails, the results keep the changes already written and name the affected Assets. Use **Show progress** on the status bar to return to the current Asset and count.

You can keep browsing and editing while the job runs. Drafts for other Assets are written as usual. **Waiting for bulk edit** means the job still has work to do on this Asset. Once the job finishes its last change to the Asset, the draft can be written even if the job is still working on other Assets.

**Cancel** stops the job and keeps completed changes. The result counts changed, unchanged, skipped, conflicting and failed items. Suggestion actions count individual proposals. Review the reasons and choose **Select these** to select unsuccessful or unprocessed Assets in the catalog. This clears search filters and opens the relevant Library or Trash view.

When closing during an edit, choose **Pause and Continue Next Time**, **Wait and Close** or **Stay**. See [Close and continue](jobs.md#close-and-continue).

See also [Trash](trash.md) and [Write or discard](details.md#write-or-discard).

In **Review changes**, use **Start changes** at the lower right to proceed or **Cancel** to return without writing.
