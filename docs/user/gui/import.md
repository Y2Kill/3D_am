# Import

To add files to an existing Asset, drop them on the visible [Files panel](files.md#add-files). Dropping on the catalog or an inactive Files tab starts Import.

When you choose **New Library…**, type the **Name** first. Press **Tab** to enter its folder.

Use **File → Import…**, choose **Import…** in an empty catalog or drop folders and files on the library window. The command palette also lists **Import…**. Each library window has one import plan. You can work in the catalog while it is open.

## Choose sources

1. Drop folders or files anywhere in the window or choose **Add Folders…** or **Add Files…**. Use **Ctrl** or **Shift** to select several. Click **×** or press **Delete** to remove sources from the list. Keep sources outside the library and avoid folders containing it.
2. Under **Create assets**, choose **Automatically, by content** to group models with their parts, **One for each source** to keep a source together or **From a Telegram channel export** to group by folder depth. Ready assets retain their identities.
3. Select **Compare file contents to find exact duplicates (slower)** to compute hashes. Matching names and sizes alone suggest a possible duplicate.
4. Choose **Scan**. The window shows the current stage, file count and path. **Cancel** brings back your list. Closing the window lets the scan continue. Click **Import** in the status bar to return.

You can also follow the scan in [Jobs](jobs.md#preparing-an-import). During **Computing hashes**, the percentage measures bytes read from the input files, including individual archive volumes. Other stages and scans with an unknown total show a moving bar. Finishing the hashes still leaves the plan to prepare.

Choose **Review** in Jobs to see the plan, including an empty result. After a partial submission the row shows what remains. While **Starting jobs…** is visible, the submitted work is waiting to appear in Jobs.

If a scan is incomplete, choose **Show Details…** above the plan to check unreadable sources, limits and files outside the plan. Reconnect a missing drive before scanning again.

![Import sources and scan options](images/import.png)

## Review the plan

Choose **All**, **To Import**, **Needs Decision**, **Skipped** or **Submitted** to filter the tree. Hover over **All** for the combined source size. Click **Size** to cycle through **Largest First**, **Smallest First** and **Plan Order**. Filters affect the view only. **Import N Assets** submits all ready assets.

Select an asset to see its path and next question. Edit the title and press **Enter** to save it in the plan. A folder with no action provides context and can be used for grouping.

- **Contents** lists files and archive entries. Choose **Import** or **Leave Out**. For a readable nested archive, choose **Unpack** or **Keep as a File**. Right-click a row or press **Shift+F10** for the same actions.
- **Matches** compares the source with library assets. Additional file counts, sizes and dates appear as the library is read.
- **Suggestions** lists unconfirmed sources and links. Import does not set a cover.

Select folders and open **Grouping** or press **Shift+F10** in the tree. **Make This One Asset**, **Split into Subfolders** and **Merge into Parent** take effect immediately. Merging into the parent groups the entire parent folder. **Undo** reverses the last edit before submission. Submitted boundaries are locked.

## Resolve decisions

The **Action** column shows the first question. A plus sign and number indicate more questions. Answer the question beside the tree to see the next one. Use **Ctrl** or **Shift** for a shared answer across several assets. Review any exceptions above the buttons.

| Finding | What to do |
| --- | --- |
| Exact duplicate | Choose **Skip** or **Import Anyway**. **Skip All Exact Duplicates** skips unresolved exact matches across the plan. |
| Possible duplicate | Check **Matches** before choosing **Import Anyway** or **Skip**. A shared file can belong to different assets. If only names and sizes were compared, scan again with content comparison for more evidence. |
| Is this one asset? | Choose **Yes, One Asset** to keep it separate, **Merge into Parent** to group the folder, or **Skip**. |
| Already in the library | Compare the revisions, then choose **Skip**. Import cannot replace an asset with the same ID. |
| Names look garbled | Pick the readable sample and choose **Use This**. |
| File needs a decision | Choose **Show in Contents**, then choose a file action. |
| Missing volume, password, damage or unpacking limit | Skip the asset or exclude the affected file if available. **Exclude All Volumes** leaves out the whole set. Correct the source and scan again to try again. |
| Skipped | Choose **Import** or **Import Anyway** when available. Confirm an unresolved boundary first. |

## Start and return

Choose **Import N Assets**, where N is the number of ready assets. The number beside it counts assets that still need a decision. If the library changed, a new match stops submission for review. Already queued assets stay in the list. Resolve the remaining items and submit them separately. Keep the sources available until the work finishes. If a drive disappears, [reconnect the source](jobs.md#reconnect-a-source) at the same path and check **Jobs** before starting another import.

The progress bar covers all submissions from this plan. Completed attempts include skips, cancellations and failures. A retry can change the totals. Check the outcome on each row. Choose **Open Job Center** to [answer questions or retry a job](jobs.md#job-center). **Show Imported** selects successful results in the catalog. The library retains the submitted plan with its job history to recognize repeated runs.

Closing the import window hides it. **File → Import…** brings it back. **New Scan…** asks before replacing the plan. When switching libraries or quitting, choose **Stay** to keep working. **Discard Plan** loses decisions for the remaining items. It leaves queued jobs intact. Unsubmitted decisions are held only in memory.

## Create a library

Choose **New Library…** on the start page or **File → New Library…**. Enter a name and the full path to an empty folder or a new folder with an existing parent. If you browse to a nonempty folder, the window suggests a subfolder based on the library name. Check the full path in **Folder**, especially if the name contains characters that cannot be used in a folder name. An occupied subfolder needs a different path. A path you type stays as entered. Creating and changing a library currently requires Windows and a fixed local NTFS drive. Choose a location outside other libraries. Click **Create Library**.

If creation fails, the current library stays open. Once creation succeeds, the usual questions about outstanding work apply before switching. Choosing to stay leaves the new folder available for **Open Library…** later.
