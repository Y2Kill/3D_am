# Import

To add files to an existing Asset, drop them on the visible [Files panel](files.md#add-files). Dropping on the catalog or an inactive Files tab starts Import.

When you choose **New Library…**, type the **Name** first. Press **Tab** to enter its folder.

Use **File → Import…**, choose **Import…** in an empty catalog or drop folders and files on the library window. The command palette also lists **Import…**. Each library window has one import plan. You can work in the catalog while it is open.

## Choose sources

1. Drop files and folders on the import window or use **Add Folder…** and **Add Files…**. Hold **Ctrl** or **Shift** in either dialog to add several at once. Select a source and choose **Remove** to leave it out. Keep the sources outside the open library. A source folder cannot contain the library either.
2. Choose how to group folders. **By content** looks for models, projects and archives and keeps parts together. **One asset per source** groups each selected root. **Channel → models** uses the folder structure of a channel export. Ready assets keep their identities.
3. Turn on **Compute hashes to find exact duplicates (slower)** to check the contents. Without hashes, matching names and sizes only suggest a possible duplicate. The open library is always checked.
4. Choose **Scan sources**. The count grows as files are found. Reading folders, checking archives and computing hashes can alternate. **Cancel** stops the scan. Source files stay unchanged. You can minimize or close the window while a scan runs or a plan is open. **Import** in the status bar shows the progress and brings the window back.

An incomplete scan means some content could not be read. Check **Issues** for the affected paths and the reason. If a source disappears, reconnect it before trying again. Scanning a changed source starts a new plan.

## Review the plan

Select a count to show matching assets. **Assets found** restores the whole tree. **Total size** shows the combined size. Click the **Size** heading to sort largest first, then smallest first, then return to plan order. You can also press **Shift+F10** in the tree and choose the next order. Sorting keeps the filter. Filtering changes the view only. The import button always counts all ready assets.

- **Overview** shows the original path, title and reason for the boundary. Hover over **Confidence** for the same explanation. Edit the title and press Enter to apply it. This leaves the source names unchanged.
- **Contents** lists the files and archive entries. Select an entry to include or exclude it. For a nested archive with a readable listing you can unpack it or keep it as a file.
- **Suggestions** shows folder context and links found in source files. Suggestions are unconfirmed. Import does not set a cover.
- **Matches** compares the source and the existing asset side by side.
- **Issues** explains decisions, unreadable entries and ambiguous ZIP names.

Use the arrow keys to move through the source tree. Select several folders with Ctrl or Shift. Choose **Make This One Asset**, **Split into Subfolders** or **Merge into Parent**, then **Apply**. Boundaries already submitted to a job are fixed. **Undo** reverses one edit before submission.

## Resolve decisions

Select one or more assets and choose the same action for them.

| Finding | What to do |
| --- | --- |
| Exact duplicate | Choose **Skip**, **Skip all exact duplicates** or **Include anyway** to create another asset. |
| Possible duplicate | Compare the items under **Matches**. Choose **Include** or **Skip**. A shared file may belong to two different assets. |
| Name and size only | The contents have not been verified. Choose **Include**, **Skip** or scan again with hashes. |
| Low confidence | For a loose file under **By content**, choose **Confirm**, change the folder boundary or **Skip**. |
| Ready asset already in the library | Check both revisions under **Matches**. Choose **Skip**. Import cannot assign a replacement identity. |
| Uncertain name encoding | Compare the sample names under **Issues**, select an encoding and choose **Use encoding**. |
| Missing volume, password, damage or unpacking limit | Skip the asset or exclude the affected file in **Contents**. To try again with corrected sources, start a new scan. |

## Start and return

Choose **Import N Assets**, where N is the number of ready Assets. The number beside it shows how many decisions will remain. If the library changed, a new match stops submission for review. Already queued assets stay in the list. Resolve the remaining items and submit them separately. Keep the sources available until the work finishes. If a drive disappears, [reconnect the source](jobs.md#reconnect-a-source) at the same path and check **Jobs** before starting another import.

Use [Job Center](jobs.md#job-center) to see progress, answer questions or retry a failed job. **Show imported** selects the new assets in the catalog. The library retains the submitted plan with its job history to recognize repeated runs.

Closing the import window hides it. **File → Import…** brings it back. **New scan…** asks before replacing the plan. When switching libraries or quitting, choose **Stay** to keep working. **Discard Plan** loses decisions for the remaining items. It leaves queued jobs intact. Unsubmitted decisions are held only in memory.

## Create a library

Choose **New Library…** on the start page or **Library → New Library…**. Enter a name and the full path to an empty folder or a new folder with an existing parent. Creating and changing a library currently requires Windows and a fixed local NTFS drive. Choose a location outside other libraries. Click **Create Library**.

If creation fails, the current library stays open. Once creation succeeds, the usual questions about outstanding work apply before switching. Choosing to stay leaves the new folder available for **Open Library…** later.
