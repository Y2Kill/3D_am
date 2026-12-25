# Backup and Restore

## Back Up Library

Open **Library → Back Up Library…** in a writable library. Choose an existing local folder outside the library. Each run publishes a separate folder there. Keep earlier backups until you have checked a new one.

- **Include Trash** is on by default. Turn it off to leave deleted Assets out of this copy.
- **Check source assets while copying (slower)** checks the original Assets for damage. Without this option a successful copy alone cannot establish that the originals were healthy.
- The estimate uses indexed ZIP sizes, library configuration and the user database. The job measures the snapshot again before copying. If free space looks low you can still try.

Choose **Back Up Now**. Follow progress in [Jobs](jobs.md#jobs) or [Job Center](jobs.md#job-center). A backup includes the library configuration, Asset ZIPs and saved user data. The search index is rebuilt on restore. Unsaved edits, job history, schedules and caches stay out of the backup.

### Schedule

Choose **Every N hours** or **Every N days**, set the interval and choose **Save Schedule**. The schedule uses the folder and both checkboxes above. Select **Off** and save to disable it.

The window checks when the library opens and once a minute while it remains open. A new schedule is due immediately. If several intervals have elapsed, only one job starts. The status bar reports **Scheduled backup started**. Safe mode and read-only access disable scheduling. No background service runs after you quit. The command line can also run a due backup with `am jobs run`.

A paused scheduled job blocks the next one. Use **Resume backup** or **Cancel backup**. After a pause, copying starts over from a new snapshot. Existing published copies stay intact. If the destination disconnects, check the last error and reconnect it. After a failure or cancellation the next automatic attempt waits for the next due time.

### Read the result

| Result | What to do |
| --- | --- |
| Complete | All requested files were copied. Verify the backup before relying on it. |
| Complete · source damage | The copy preserved the original bytes, including damage. Check the listed Assets against an earlier backup. |
| Incomplete | Review the missing Asset IDs. Keep your earlier complete copy. |
| Failed | No new backup was published. Resolve the error before retrying. |

## Restore

Choose **Restore…** on the start page or **Library → Restore…**. You can verify a backup and create a new library without opening an existing library.

1. Select the folder containing `backup-manifest.json`. Check the Library ID, date, completeness and Asset count.
2. **Content** checks file hashes by default. **Copied** checks presence and sizes, **Structure** also reads ZIP manifests and **Trial restore** builds and checks a temporary library. Review the findings. A missing file or a hash mismatch in the backup requires an intact copy. Restore repeats the content checks before writing.
3. Choose a new library or select Assets from the list. Press **Space** to check a row. Use **Tab** to reach the conflict actions.
4. Review the plan. **Back** lets you change your choices. If the library changed, review the updated plan and confirm again.
5. Review the results. Choose **Open Library** for a new library, or **Select in catalog** or **Select in Trash** for restored Assets.

**Cancel** requests a stop at a safe point. When closing the window during work, choose **Stay** to continue or **Stop and close**. An interrupted new library is never published under its final name. Individual Assets already written to an open library stay there.

### Restore to a New Library

Enter a new path under an existing folder or choose an empty folder. The restored library keeps its Library ID. The plan lists losses. Accept missing Assets in an incomplete backup separately from skipping damaged Assets that cannot be restored. Neither option repairs the original files.

### Restore Selected Assets

Open a writable library first. Check the Assets you want and choose a default conflict action. Identical Assets need no rewrite. For each conflict you can change the action on the plan page and choose **Update plan**.

- **Skip** leaves the existing Asset unchanged.
- **Replace** overwrites it after separate confirmation. Finish any pending edits to that Asset first.
- **Keep both** creates an independent copy with a new Asset ID.

**Include related user data** merges applicable rows for the selection and keeps existing values. The plan shows how many rows will be added. Restoring selected Assets from another library's backup requires separate confirmation. Review the final details for changes that could not be applied.
