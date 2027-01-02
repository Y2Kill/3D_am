# Jobs

A clock means queued, a play symbol means running and a pause symbol means paused. A question mark asks for a decision. A warning triangle can also appear on a successful job that needs attention. Read the status and details before deciding what to do.

[Creating an Asset and changing files](files.md#new-asset) run as jobs. Cancel during **Checking files…** to stop before queueing. Once queued, use Jobs. **Technical Details…** lists the source files.

Open **View → Panels → Jobs** to toggle the panel. Choose **Jobs → Show Pending Decisions** or press **Ctrl+J** to bring it into view. The panel is as tall as its rows. Drag its upper border to limit the height. Below any import scan, the dock lists questions first, followed by running jobs and the queue. Click the progress text on the status bar to return here. Right-click a job for the actions available in its current state. Hover over a shortened title to read it in full.

Choose **Answer…** for a question. Use **Pause** on a running job or **Resume** on a paused job. **Details…** opens the job in Job Center. Choose **Open Job Center…** in the panel title to see finished jobs. The panel shrinks to one line when idle and grows with its rows when work resumes. When the dock says **No active jobs**, you can still review history.

## Preparing an import

**Preparing import** appears above the jobs in the panel and above **All** and **Active** in Job Center, even when you search. **Show** returns to the [import window](import.md#choose-sources). **Cancel** stops the scan and keeps your source list. While **Stopping…** is visible, wait for the list to return.

**Review** opens the plan. The counts show remaining assets and unresolved questions. One asset can have several questions. If the scan fails, **Show** opens the source list with the reason. Change the list or scan again.

Closing the import window lets scanning continue. Closing the application ends the scan and loses unsubmitted decisions. Only submitted jobs count toward the job totals, appear in History or offer job controls.

## Job Center

Choose **Jobs → Job Center…** or find **Job Center** in the Command Palette. You can leave the window open while you work in the catalog. Select a job to see its progress, the cause of a problem or the available answers. Hover over **Started** for full dates and the end time.

## Filter jobs and review history

- **All** includes jobs from earlier sessions. **Active** shows unfinished work.
- **Needs an Answer** shows jobs with unanswered questions. Click the question count on the status bar to go to the first question.
- **Problems** includes failures, jobs waiting for resources and completed jobs with errors on individual Assets.
- **History** shows finished jobs. Select **Show Older Imports** to include imports past the history period.

An index rebuild marked **Cancelled** with the message **Another rebuild already updated the index.** means the Library already has the new index. You can keep working without retrying that job.

The numbers above the table count matching top-level jobs. A group counts once. The status bar counts individual questions.

Press **Ctrl+F** to search by job, source or Asset name. Use the arrow keys to select a row and **Right** to expand a job. A [bulk edit](bulk-edit.md#progress-and-results) with multiple fields has one row. Expand it to control individual parts. Press **Tab** to reach the available actions.

The bar shows completed items or the share of the data read. Select a row for the transfer rate. After reading, watch for **Writing**, **Verifying** and **Finishing**. An estimate marked **≈** applies only to the current stage. **More → Technical Details…** shows exact byte counts and the previous failure while a retry is queued or running.

For backup jobs, [read the four results](backup.md#read-the-result). Open [Back Up Library](backup.md#back-up-library) to change the schedule or [Restore](backup.md#restore) to check a published folder and recover Assets.

## Select several jobs

Click the first row, then **Shift+click** the last to select a range. Use **Ctrl+click** to add or remove individual rows. **Ctrl+A** selects the filtered list. The selection stays in place when progress updates.

Choose **Retry**, **Pause**, **Resume**, **Cancel** or **Remove from History…** in the details pane or the context menu. Find **Remove from History…** under **More** in the details pane. **Retry 8** means eight jobs can be retried. A parent that acts on its parts counts once. Review the single confirmation before cancelling a group. The summary counts successes and explains any failures.

## Reconnect a source

If a drive or network location disappears, open **Problems** and check the path. Reconnect the source at that path. Other jobs using the same source stay queued while independent sources can continue. Imports resume automatically during the initial wait. If the job is still waiting after you reconnect, choose **Try Now**. A changed file can require a new scan.

A busy journal before publication also triggers an automatic retry. If the outcome is uncertain, inspect **Cannot continue safely** before retrying.

## Answer an import question

For duplicates, folder boundaries and archive names, [review the import plan](import.md#resolve-decisions) before starting a job. You can close the import window while queued work runs.

Select **Answer…** in Jobs. Read the question and choose one of the offered answers. Your answer applies to that job only. Other work can continue.

- If the Asset is in Trash, restore it or permanently delete it before choosing **Retry**. Choose **Skip** to leave it in Trash.
- If a ready Asset ZIP conflicts with the library, **Skip** keeps the existing Asset.
- For an unfamiliar question, check its data and available answers before choosing.

Choose **Retry Failed** in the selected import’s details to retry failed parts, including **Cannot continue safely**. Successful children keep their results. To retry just one failed Asset, expand the parent and select the Asset.

## Control work and see results

To leave a job unchanged at the cancellation prompt, choose **Keep Running**, **Keep Job** or **Keep Jobs**. Completed work stays in place even if you cancel.

**More → Move Up** and **Move Down** reorder queued or paused top-level jobs of the same priority. **Pause** stops at a safe point. Use **Resume** when ready. A paused backup restarts copying from a new snapshot. **Try Now** retries a resource wait. Resolve the cause of a failure before choosing **Retry**.

**Cancel** stops remaining work. Completed imports, changes and permanent deletions stay in effect. **Select in Catalog** helps you locate Assets with errors.

Choose **Library → Verify** for a quick check including Trash. After completion, **Show Result** opens the current list of damaged, missing or unsupported Assets. You can save changes, edit tags or run a bulk edit while Verify continues. Each Asset counts once, in the state Verify found when it checked that Asset. If you permanently delete an Asset before Verify checks it, the total decreases. For imports and edits, **Show Result** selects the affected Assets. For exports and backups it opens the destination folder.

Use **More → Technical Details…** and **Copy** to inspect the job ID, type and stored data. Review paths and other private information before sharing it.

If another process owns the library, jobs update periodically and controls are disabled. Safe mode and read-only libraries also let you inspect jobs without starting the queue.

## Retry a bulk edit

After fixing the cause, select a completed [bulk edit](bulk-edit.md#progress-and-results) and choose **Retry Failed**. Select the group to retry all its eligible parts or expand it and select one field. Each part retries only its own unsuccessful changes. Check the actions and Asset counts before confirming. Replacing or clearing a field can overwrite newer edits. **Cancel** is the default.

Moving to Trash follows your confirmation setting. Permanent deletion always asks again with the current count and size. For a job that stopped before finishing, use the available **Retry** or **Resume** command to continue from its checkpoint.

The retry appears as a new job. Look there for any remaining problems. The original stays in **History** with **Retried in a later job.** Removing the retry from history makes the corresponding original changes eligible again.

If another operation is using a target Asset, wait for it to finish. If the Library is read-only, open it for writing first. For a command-line job, or when an older job lacks the field definition or tag selection needed for a safe retry, use **Select in Catalog** and review the edit again.

## Close and continue

When you close the library with work still running or queued, choose one of three actions.

- **Pause and Close** saves progress at a safe point. Queued work continues automatically the next time you open the library for writing.
- **Wait and Close** shows the current job and its progress until the library closes. If you need to leave sooner, choose **Pause and Close**. Running jobs stop at a safe point and return to the queue, including any bulk edit in progress.
- **Stay** leaves the window open. While waiting, choose **Stay** or press **Esc** to keep working. Jobs continue.

When switching libraries, the choices are **Pause and Switch** and **Wait and Switch**. When disconnecting, they are **Pause and Disconnect** and **Wait and Disconnect**. **Stay** cancels either request.

If you close the window during an index rebuild, the job starts over the next time you open the Library for writing. You can search the current index while the job runs. If another rebuild succeeds in the meantime, [History](#filter-jobs-and-review-history) shows why the earlier job was cancelled.

Manually paused jobs wait for **Resume**. Questions still require an answer. Permanent deletion requires confirmation again.

## History and removal

Under **File → Settings… → General**, set **Keep finished jobs** to a number of days. The default is 30 days. Choose **Always** to turn off automatic cleanup. Automatic cleanup runs when the library is opened for writing during a session. Failed jobs and jobs with individual errors stay until you remove them.

**Clear Finished…** shows a count before removing successful and cancelled jobs early. Imports and jobs with errors are kept. The button is disabled when there is nothing to clear. The count covers all eligible jobs, including those hidden by a filter. **More → Remove from History…** removes a finished job and its children. Saved Assets and files stay in place.

**Removing an import forgets the plan. Running that plan again can create duplicate Assets.** Older imports are hidden from History by default so the library can still recognize a completed plan.
