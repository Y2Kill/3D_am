# Bulk edit

Select two or more Assets in the catalog. Open **Asset → Edit N Assets…**, right-click the selection or use the [Command Palette](palette.md). The number in the command is the selection size. Selecting different Assets later leaves the job unchanged.

1. Pick a field and an action. Add or remove a tag or category, replace an item or list, or set or clear Authors, License or a custom field. Use the same [value formats](details.md#edit-details) as in Details.
2. For **Suggestions**, choose **Confirm all**, **Dismiss all** or **Record all rejections**. These actions apply to open suggestions on the selected Assets.
3. Choose **Apply to selected assets**. Check the affected field and count before confirming a replacement or clearing a field.

Tag actions match all [spelling variants](filters.md#tag-spellings) on each selected Asset. **Add** skips an existing tag. **Replace item** keeps one copy of the spelling you enter. **Replace list** sets the entire list exactly as entered.

To edit **Title**, **Description**, **Dates** or **Links**, select one Asset and choose [Edit Details…](details.md#edit-details).

Pending drafts on selected Assets are written first. In manual mode choose **Write and continue** or **Cancel**. An Asset with a failed draft is skipped. Open Details to retry or discard that draft.

## Progress and results

Each Asset is written separately. You can browse or edit while the job runs. Draft writes wait for the job. Use **Show progress** on the status bar to return to the current Asset and count.

**Cancel** stops the job and keeps completed changes. The result counts changed, unchanged, skipped, conflicting and failed items. Suggestion actions count individual proposals. Review the reasons and choose **Select these** to select unsuccessful or unprocessed Assets in the catalog. This clears search filters and opens the relevant Library or Trash view.

If you close the window during a job, **Wait** leaves it open. **Stop and close** saves progress. Reopen the library and choose **Continue** or **Cancel** on the status bar.

See also [Trash](trash.md) and [Write or discard](details.md#write-or-discard).
