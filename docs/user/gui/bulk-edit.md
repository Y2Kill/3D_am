# Bulk edit

To change a tag, a category branch or a custom field throughout the Library, use [Manage Tags & Categories](manage-tags.md). Its plan selects the affected Assets for you.

Select at least two Assets. Details shows the selection size. No edits are selected initially. When the catalog refreshes, the counts and estimate update. Your choices and unfinished input stay in place while the same Assets are selected. Changing the selection resets the form.

## Mixed values

A chip such as **Oak 3/7** means three of seven Assets have the tag. The count uses the [tag key](filters.md#tag-spellings). Select **+ all** to add it to the four missing Assets. Chips wrap to fit the panel. Choose **×** or focus a chip and press **Delete** to remove it from everyone. Categories work the same way. **Undo** cancels a pending decision.

Custom fields show the shared value or **Mixed** with the number of different values. **Keep** leaves the field alone, **Set** assigns a value and **Clear** removes it. Authors and License start blank because their different values are not shown. Add or remove an author by name, set or clear a license, or add or remove a source link by URL. For **Suggestions**, choose whether to keep, confirm, dismiss or record rejections for open proposals.

The estimate counts distinct Assets. **Up to** indicates a field that requires checking the actual Asset. Choose **Review Changes…** for the exact plan.

## Edit selected assets

Choose **Edit → Edit N Assets…** to apply one action to your selection. You can also use the context menu or the [Command Palette](palette.md). Choose a **Field** and an **Action**. Switching actions keeps compatible input. Choose **Review Changes…** to check the plan.

![Editing categories on selected Assets](images/bulk-edit.png)

- **Tags** and **Categories** support **Add**, **Remove**, **Replace One** and **Replace All**. For **Replace One**, enter the original and the replacement. For **Replace All**, build the complete new list with **Add Tag** or **Add Category**. An empty list removes every item. The last entry is included when you review.
- Tag matching uses the [tag key](filters.md#tag-spellings) for individual actions. The spelling you enter is preserved. A comma is part of one tag here. Choose an existing spelling from the suggestions to remove or replace it.
- Search for a category or use **Choose…**. A slash can be part of a name. To create a path, start at the top or choose a parent. Expand **More Options**, enter **New subcategory** and use **Add Level** for each additional level. Check the path below. This changes the Assets without registering a library category.
- **Authors** match by name alone unless you supply a role or an **Author ID** under **More Options**. With either extra field the entire author entry must match. A blank role is omitted. **Links** match both URL and relation. Choose a relation or type a valid key.
- **Set** replaces the whole license, including any previous file reference. Fill in at least one detail. **Clear** removes the license. Use **Edit Details…** on one Asset to assign a file, change the title, description or dates.
- For custom fields, **Set** stores the entered value and **Clear** removes it. Zero, False, an empty string and an empty selection can be values. Enter a unit for a physical number. Use **More Options** for an optional unit. Enter timestamps in UTC, for example `2026-03-04T12:00:00Z`. The plan checks the local field definition on each Asset. File fields support **Clear** here.
- For suggestions, choose **Confirm All**, **Dismiss All** or **Record All Rejections**.

Use the command line for adding empty or multiline tags, explicit empty author roles, file IDs, option IDs outside the library definition or units on nonnumeric fields.

## Sources

In **Details** or **Edit N Assets…**, choose **Sources**. Enter a type and a name or address as in [Edit Details](details.md#sources). For example, choose **Telegram channel** and enter `@example_models`. Suggestions come from the current library.

Choose **Add Source**, **Remove Source** or **Confirm Source**. Matching uses the exact type and link plus the normalized name, ignoring case. Pick a suggestion to fill all three. Confirmation applies to matching guesses from folder names. Removing a source can fail on an Asset that uses it as evidence. Review the affected names and errors before you start.

## Review changes

Every action opens a plan before writing. Choose **Back** to revise the form or return to the manager. **Cancel** closes the plan. Decisions made in Details stay there until you accept the plan or change the selection.

Pending drafts on the selection are written first. In manual mode choose **Write and Continue** or **Cancel**. An Asset with a failed draft is skipped. Open Details to retry or discard its draft.

![Review of the proposed changes](images/bulk-plan.png)

Read the **Asset** and **Change** columns. Errors and skipped Assets appear first, followed by up to 200 changes and a count of the rest. **+** marks additions, **−** removals and **→** replacements. Hover over a row for full values and the Asset ID. Matching titles include their sources.

Check the count on **Change**, **Clear on** or **Remove from**. Pressing **Enter** starts only additions and assignments by default. Use **Space** on the focused action button to confirm other edits. Bulk metadata writes cannot be undone.

If the library changes, choose **Check Again** for fresh counts. Execution repeats the checks. Only writing verifies all payload checksums and can reveal a busy file, insufficient space or a disk failure. Cancellation and concurrent edits can also change the result.

## Progress and results

You can start an edit while a background job such as Verify is running. The edit takes priority over queued background work. Verify keeps its progress while you edit. **Waiting for resources…** means the edit will start or continue when the resources it needs become available.

The label names the current Asset. The progress bar counts Assets that have finished all their edits. Each Asset is written separately. Multiple decisions are checked and queued together before the first write, then run in sequence. Expand the edit in [Job Center](jobs.md#job-center) to inspect individual fields. If one fails, the results keep the changes already written and name the affected Assets. Use **Show Progress** on the status bar to return to the current Asset and count. When the job finishes, use **Show Results** to review the outcome.

You can keep browsing and editing while the job runs. Drafts for other Assets are written as usual. **Waiting for bulk edit** means the job still has work to do on this Asset. Once the job finishes its last change to the Asset, the draft can be written even if the job is still working on other Assets.

**Cancel** stops the job and keeps completed changes. The result counts distinct Assets, even for multiple suggestions. Check partial changes, individual reasons and any remaining work. Choose **Select These** to select unsuccessful or unprocessed Assets in the catalog. This clears search filters and opens the relevant Library or Trash view.

After fixing the problem, choose **Retry Failed** to run the unsuccessful changes again in this window. Changes that succeeded or needed no action are left alone. The edit starts without another plan. The usual prompts for unwritten changes, Trash and permanent deletion still apply. You can also [retry from Job Center](jobs.md#retry-a-bulk-edit).

Only originally selected suggestions can be retried. New suggestions stay untouched. If unwritten changes prevented selection, use **Select These** to review suggestions for those Assets. Tag spellings and category paths come from the original edit, even if the dictionary has changed. If a required custom field was removed or its definition is incompatible, review the edit again before applying it.

When closing during an edit, choose **Pause and Close**, **Wait and Close** or **Stay**. See [Close and continue](jobs.md#close-and-continue).

See also [Trash](trash.md) and [Write or discard](details.md#write-or-discard).
