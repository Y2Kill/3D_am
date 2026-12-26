# Jobs

Open **View → Panels → Jobs** or press **Ctrl+J**. The dock lists questions first, followed by running jobs and the queue. Click the progress text on the status bar to return here. Right-click a job to pause or cancel it when available.

Choose **Details…** or **Answer…** beside a job. **Open Job Center…** also shows finished jobs. When the dock says **No active jobs**, you can still review history.

## Job Center

Choose **Library → Job Center…** or find **Job Center** in the Command Palette. You can leave the window open while you work in the catalog.

- **All** includes jobs from earlier sessions. **Active** shows unfinished work.
- **Needs decision** shows jobs with unanswered questions. Click the question count on the status bar to go to the first question.
- **Attention** includes failures, jobs waiting for resources and completed jobs with errors on individual Assets.
- **History** shows finished jobs. Select **Show older imports** to include imports past the history period.

Press **Ctrl+F** to search by job, source or Asset name. Use the arrow keys to select a row and **Right** to expand a job. A [bulk edit](bulk-edit.md#progress-and-results) with multiple fields has one row. Expand it to control individual parts. Press **Tab** to reach the available actions.

The progress count shows how many items have been processed. A moving bar indicates work without a known total. An estimate marked **≈** appears when the job reports both the total and a rate.

For backup jobs, [read the four results](backup.md#read-the-result). Open [Back Up Library](backup.md#back-up-library) to change the schedule or [Restore](backup.md#restore) to check a published folder and recover Assets.

## Answer an import question

For duplicates, folder boundaries and archive names, [review the import plan](import.md#resolve-decisions) before starting a job. You can close the import window while queued work runs.

Select **Answer…** in Jobs. Read the question and choose one of the offered answers. Your answer applies to that job only. Other work can continue.

- If the Asset is in Trash, restore it or permanently delete it before choosing **Retry**. Choose **Skip** to leave it in Trash.
- If a ready Asset ZIP conflicts with the library, **Skip** keeps the existing Asset.
- For an unfamiliar question, check its data and available answers before choosing.

If an import failed, select the parent and choose **Retry failed**. Successful children keep their results. To retry just one failed Asset, expand the parent and select the Asset.

## Control work and see results

**Move up** and **Move down** reorder queued or paused top-level jobs of the same priority. **Pause** stops at a safe point. Use **Resume** when ready. A paused backup restarts copying from a new snapshot. **Try now** retries a resource wait. Resolve the cause of a failure before choosing **Retry**.

**Cancel** stops remaining work. Completed imports, changes and permanent deletions stay in effect. **Select in catalog** helps you locate Assets with errors.

Choose **Library → Verify** for a quick check including Trash. After completion, **Show result** opens the current list of damaged, missing or unsupported Assets. You can save changes, edit tags or run a bulk edit while Verify continues. Each Asset counts once, in the state Verify found when it checked that Asset. If you permanently delete an Asset before Verify checks it, the total decreases. For imports and edits, **Show result** selects the affected Assets. For exports and backups it opens the destination folder.

Use **Technical details…** and **Copy** to inspect the job ID, type and stored data. Review paths and other private information before sharing it.

If another process owns the library, jobs update periodically and controls are disabled. Safe mode and read-only libraries also let you inspect jobs without starting the queue.

## Close and continue

When you close the library with work still running or queued, choose one of three actions.

- **Pause and continue next time** saves progress at a safe point. Queued work continues automatically the next time you open the library for writing.
- **Wait and close** shows the current job and its progress until the library closes. If you need to leave sooner, choose **Pause and close**. Running jobs stop at a safe point and return to the queue, including any bulk edit in progress.
- **Stay** leaves the window open.

Manually paused jobs wait for **Resume**. Questions still require an answer. Permanent deletion requires confirmation again.

## History and removal

Under **File → Settings → General**, set **Job history** to a number of days. The default is 30 days. Set it to zero for **Keep all**. Automatic cleanup runs when the library is opened for writing during a session. Failed jobs and jobs with individual errors stay until you remove them.

**Clear finished…** shows a count before removing successful and cancelled jobs early. Imports and jobs with errors are kept. **Remove from history** removes a finished job and its children. Saved Assets and files stay in place.

**Removing an import forgets the plan. Running that plan again can create duplicate Assets.** Older imports are hidden from History by default so the library can still recognize a completed plan.
