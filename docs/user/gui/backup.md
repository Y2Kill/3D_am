# Backup and Restore

## Back Up Library

Backups include [attention marks and notes](catalog.md#mark-for-attention). Backups made by the first beta still work and contain no marks. Before upgrading, keep a backup made with the first beta. Opening a library for writing upgrades its user data. The first beta can no longer search or write to that library.

Open **Library → Back Up Library…** in a writable library. Choose an existing local folder outside the library. Each run publishes a separate folder there. Keep earlier backups until you have checked a new one.

- **Include Trash** is on by default. Turn it off to leave deleted Assets out of this copy.
- **Check assets for damage while copying (slower)** checks the original Assets for damage. Without this option a successful copy alone cannot establish that the originals were healthy.
- The estimate uses indexed ZIP sizes, library configuration and the user database. The job measures the snapshot again before copying. If free space looks low you can still try.

Choose **Back Up Now**. Follow progress in [Jobs](jobs.md#jobs) or [Job Center](jobs.md#job-center). A backup includes the library configuration, Asset ZIPs and saved user data. The search index is rebuilt on restore. Unsaved edits, job history, schedules and caches stay out of the backup.

### Schedule

Select **Back up automatically every**, set the interval in hours or days and choose **Save Schedule**. The schedule uses the folder and both options above. If the saved interval includes minutes or seconds, keep the exact interval selected to preserve it. Clear the automatic backup checkbox and save to disable the schedule.

**Schedule not saved** means the settings differ from the saved schedule. **Close** discards those edits. **Back Up Now** uses the displayed folder and options once and leaves the saved schedule unchanged. The top of the window shows the last successful backup and any more recent problem.

The window checks when the library opens and once a minute while it remains open. A new schedule is due immediately. If several intervals have elapsed, only one job starts. The status bar reports **Scheduled backup started**. Safe mode and read-only access disable scheduling. No background service runs after you quit. The command line can also run a due backup with `am jobs run`.

A paused scheduled job blocks the next one. Use **Resume Backup** or **Cancel Backup**. After a pause, copying starts over from a new snapshot. Existing published copies stay intact. If the destination disconnects, check the last error and reconnect it. After a failure or cancellation the next automatic attempt waits for the next due time.

### Read the result

| Result | What to do |
| --- | --- |
| Complete | All requested files were copied. Verify the backup before relying on it. |
| Complete · source damage | The copy preserved the original bytes, including damage. Check the listed Assets against an earlier backup. |
| Incomplete | Review missing Assets by name. Hover for the ID. Keep your earlier complete copy. |
| Failed | No new backup was published. Resolve the error before retrying. |

## Restore

Choose **Restore…** on the start page or **Library → Restore…**. You can verify a backup and create a new library without opening an existing library.

1. **Backup** — choose the folder containing `backup-manifest.json`. Check the name, date and Asset count. Hover over the summary for the Library ID. Choose a check level and press **Check Backup**. **File contents (recommended)** checks hashes. **File sizes only (fastest)** checks presence and sizes. **Sizes and ZIP structure** also reads ZIP manifests. **Trial restore (slowest)** builds and checks a temporary library if verification succeeds. Changing the folder or level requires another check.
2. **What to Restore** — choose a new library or select Assets in the open library. Use **Show List** for damage details. Press **Space** to check an Asset. Use **Tab** to reach the conflict actions.
3. **Review** — check additions, replacements and skips. Confirm any losses. **Back** lets you change your choices. If the library changes, review the updated plan and confirm again before choosing **Restore**.
4. **Result** — choose **Open Library** for a new library, or **Select in Catalog** or **Select in Trash** for restored Assets.

**Cancel** requests a stop at a safe point. When closing the window during work, choose **Stay** to continue or **Stop and Close**. An interrupted new library is never published under its final name. Individual Assets already written to an open library stay there.

### Recover from a damaged backup

A valid `backup-manifest.json` is required. If file sizes or SHA-256 hashes differ, or a file is missing or unreadable, the wizard lists the affected Assets first. It uses names from the open library when its ID matches. If the name is unavailable, look for **Unknown asset** and the Asset ID. Damage inside an original payload can be preserved with a warning if the ZIP matches the copy and its structure passes verification.

- **Select All** skips damaged Assets. If library settings are damaged, restore selected Assets to an open writable library.
- If user data is damaged, leave **Include related user data** off. To create a new library, confirm **Restore without collections and saved searches** separately. This starts with empty user data.
- The plan checks content again. **File sizes only** and **Sizes and ZIP structure** can miss changes that keep the same file size. Review new losses and confirm each choice again if the plan changes.
- If there are no usable Assets, choose another backup. An unexpected change during writing stops publication of a new library.

After **Restore incomplete**, choose **Copy Losses** to copy names, IDs and reasons. You can also press **Ctrl+C** in the results list. Keep the list to find missing Assets in another backup. Restoring the same Asset IDs brings back their places in any collections you recovered.

### Restore to a New Library

Enter a new path under an existing folder or choose an empty folder. The restored library keeps its Library ID. The plan lists losses. Accept missing Assets in an incomplete backup separately from skipping damaged Assets that cannot be restored. Neither option repairs the original files.

The plan may show folders from an interrupted restore next to your destination. Select a folder to see its modification date. Hover over it for the full path or choose **Copy path**. It could belong to another restore. Before deleting anything yourself, check the contents and make sure no other restore is running. You can continue without removing anything.

### Restore Selected Assets

Open a writable library first. Check the Assets you want and choose a default conflict action. Identical Assets need no rewrite. For each conflict you can change the action on the plan page and choose **Update Plan**.

- **Skip** leaves the existing Asset unchanged.
- **Replace** overwrites it after separate confirmation. Finish any pending edits to that Asset first.
- **Keep both** creates an independent copy with a new Asset ID.

When restoring selected Assets, marks can return with their original IDs in the same library. **Keep both** and transfers between libraries leave marks behind.

**Include related user data** merges applicable rows for the selection and keeps existing values. The plan shows how many rows will be added. Restoring selected Assets from another library's backup requires separate confirmation. Review the final details for changes that could not be applied.

## Before replacing an Asset

Check the destination library, the selected Assets and every conflict action. Choose **Skip** if you are unsure which version to keep. **Keep both** gives the restored copy a different identity. If you need to preserve the current library exactly as it is, [back it up](#back-up-library) to a separate folder first. After restoration, review the results and check for skipped or damaged Assets before removing any backup.

The restore wizard shows **Unnamed library** for an empty name and **Library name unavailable** if it cannot read a trusted name. Check the verification findings before choosing what to restore.
