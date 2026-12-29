# What's New

## 0.1.0

- [Restore](backup.md#restore-to-a-new-library) shows possible folders from interrupted restores. Choose **Copy path** to inspect one. [Links](details.md#sources) trims spaces around addresses.

- In large libraries, you can open each [filter menu](filters.md#filters) as soon as its counts are ready. Common format searches, End, Ctrl+A and [source suggestions](details.md#sources) are faster.

- [Create an Asset](files.md#new-asset) with or without files. Drop files on Files, replace content or remove files. Adding files keeps the current cover when possible.

- Edit [sources](details.md#sources), confirm folder names and move source links in Edit details. [Bulk edit](bulk-edit.md#sources) also supports sources.

- Open STL files in [Preview](preview.md#view-a-model) and the [Asset viewer](viewer.md#browse-models). Rotate a model, zoom in and check its dimensions and triangle count. Double-click a picture or model to open the viewer.

- Selection text and field hints have stronger contrast. More controls have accessible names, and [Export Diagnostics](diagnostics.md#export-diagnostics) makes room for larger text.

- Format labels and property names in Details stay readable when you switch the theme.

- Cards no longer jump when filter values finish loading. The status bar shows **Loading filters…** instead.

- [Connect libraries](libraries.md), search across them and switch to an asset’s library to edit it. Rename a library from the Library menu or with `am library rename`.

- [Create a library](import.md#create-a-library) and [import assets](import.md) in the window. Scan several sources, change folder boundaries, review duplicates and send ready assets to Job Center while keeping undecided items open.

- [Back up and restore a library](backup.md) from the Library menu. Schedule backups, check their results in Jobs, or restore to a new folder from the start page.

- After an interruption, you can search the existing index while it rebuilds. [Job Center](jobs.md#filter-jobs-and-review-history) explains when a later rebuild has already finished the work.

- Follow active work in Jobs and open [Job Center](jobs.md#job-center) to answer import questions, pause, retry and review results. **Library → Verify** queues a quick library check.
- Choose how to [close and continue](jobs.md#close-and-continue) and how long to keep history. The command line also supports removing finished jobs with `am jobs remove`.

- Start a bulk edit during verification or import. Verify keeps its progress while you edit Assets or tags. Job Center keeps keyboard focus when jobs refresh. If you choose **Wait and close**, you can follow progress and switch to **Pause and close**.

- Keep editing during a [bulk edit](bulk-edit.md#progress-and-results). Drafts for other Assets can now be written before the job ends.

- [Manage Tags & Categories](manage-tags.md) links synonyms, unifies spellings, moves category branches and manages custom field definitions. Type a new tag in the search field to add it to the dictionary. Review file changes before starting.

- [State](filters.md#state) replaces Health. Combine file health with **Needs review** to find Assets with pending suggestions. Earlier versions cannot run saved searches that use this new condition.
- Browse Details, [edit one row](details.md#edit-in-place) with **F2** or open the [editor window](details.md#edit-details). Both views share a draft and keep unfinished input during catalog updates.
- Select several Assets to see shared and [mixed values](bulk-edit.md#mixed-values), then [review the exact changes](bulk-edit.md#review-changes) before writing.
- The [viewer](viewer.md) remembers its divider position.

- [Files](files.md#original-names), Preview, the viewer and Cover show original names, even for earlier imports. Right-click a file for **Copy name** and **Copy path**.

- After an interruption, the window [checks the Library](quick-start.md#checking-and-updating-the-library-index) and rebuilds the index only when needed. Follow progress, retry after a lock or interrupt the update by closing the window.
- Removing a tag and adding a different spelling now keeps the new spelling in the draft.

- [Tag filters](filters.md#tag-spellings) group case and spacing variants and count each Asset once. Search, Add, Remove and Replace item use the same matching rules.

- Choose the [window language](appearance.md#language) in Appearance and restart am-gui. You can install an external translation without rebuilding the application.

- [Resume your selection](catalog.md#resume-a-selection) when you reopen a Library. Use **Clear Filters** to leave an empty search result.
- Check the number of Assets in [Trash](trash.md) in Navigation.

- Right-click in the catalog or open the [Asset menu](catalog.md#asset-menu) to work with the selection. The **Library** menu opens and empties [Trash](trash.md).
- Review [suggestions](details.md#suggestions) in Details and [edit selected Assets](bulk-edit.md) together.
- Move Assets to [Trash](trash.md) with Delete. Use Undo to restore the last batch.

- Edit [Asset details](details.md#edit-details) and choose a cover image. Drafts survive a restart and write in the background.
- Adjust the [Jobs panel width](appearance.md#layout) and [table row heights](catalog-settings.md#table-row-heights) in Settings.
- [Browse images](preview.md#browse-images) with the arrow buttons in Preview or the [Asset viewer](viewer.md#browse-images).

- Open **Help → User Guide** to read and search the guide offline.
- Press **F1** in a panel or dialog for help with the current task.
- Follow the [quick start](quick-start.md) to import a model and save your first search.
