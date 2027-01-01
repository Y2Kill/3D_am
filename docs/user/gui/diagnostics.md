# Diagnostics

## General

Settings opens on General the first time and remembers the last page for this session. On narrow screens the page list moves above the controls.

Under **Job history**, set **Keep finished jobs** to choose how long to keep completed jobs. Choose **For** and a number of days, or **Always** to keep all jobs. See [History and removal](jobs.md#history-and-removal).

Open **File → Settings… → General**. **Write diagnostic log** starts enabled.
Select **Include details for troubleshooting** to include catalog query times, draft queue changes,
workspace actions and settings changes. Choose **Apply** to change logging immediately.
**Open Folder** opens the displayed log directory.

The local log includes library paths, asset IDs, messages and job outcomes. Old files
rotate automatically. Startup removes a limited batch of the oldest inactive logs when the count or size limit is reached. Safe mode keeps the saved logging preference. Turning logging
off leaves existing files in place.

Windows uses `%LOCALAPPDATA%\AM\logs`. Linux uses `$XDG_STATE_HOME/am/logs`
or `~/.local/state/am/logs`. Portable installations use `data/logs` beside the
executable. With `--config-dir DIR`, logs go to `DIR/logs`.
`--log-dir DIR` or `AM_LOG_DIR` overrides the saved preference and folder.
`--log-level` or `AM_LOG_LEVEL` overrides the level. `--no-log` takes precedence
over all other settings for this launch.

## Write changes

Open **File → Settings… → General**. Under **Editing**, use **Write changes** to choose when to save drafts.

Select **Ask before moving assets to Trash** to turn the [confirmation](trash.md#move-to-trash) back on.

Choose **When leaving the asset** to start writing drafts as you move between Assets. Choose **Manually** to collect changes until you use **Edit → Write Changes**. See [Write or discard](details.md#write-or-discard).

New [sources](details.md#sources) start as **Telegram channel**. The app remembers the last type you added to a draft or used to start a bulk addition across libraries. The optional `last_source_kind` setting in `ui.toml` accepts `telegram_channel`, `website`, `marketplace`, `person`, `local_collection` and `unknown`. A missing or unrecognized setting uses Telegram channel.

## Message History

Choose **Help → Message History…** to see up to 500 recent messages in this session.
The newest messages appear first. Each row starts with the severity and local time. A triangle marks warnings and a circled cross marks errors and critical messages. **Copy** includes the severity as a word. It updates while you work, even when
file logging is off. Select one or more rows and choose **Copy**. With no selection,
**Copy** copies the entire list. Copied messages may contain private information.

## Feedback

- Choose **Help → Report a Bug…** or **Help → Suggest a Feature…** to open GitHub in your browser. AM fills in only the program version and operating system. Check the form before you submit it.
- For a question, visit [Discussions](https://github.com/Y2Kill/3D_am/discussions).
- Without a GitHub account, use **Help → Copy Report Template**. Paste the text into a message and fill in the steps, what you expected and what happened.

Anyone can read a public issue and its attachments. Keep personal information and diagnostic ZIPs out of public posts.

## Export Diagnostics

Choose **Help → Export Diagnostics…** to review a local ZIP before you save it.
AM sends nothing automatically. Anyone can read attachments to a public issue.
Keep the ZIP private.

**Logs from** starts at **Last 7 days**. Choose **Last 24 hours**, **All** or
**None** to change the range. The time ranges count back from each refresh.
Entries without a usable time appear only with **All**. Damaged lines are skipped.
The counts in `diagnostics.json` include dropped lines. A log with no matching
entries can appear as an empty file.

Logs can cover earlier sessions and other libraries, even if logging is off now.
Choose **None** to leave all program logs out. Clear **Library summary and recent
operations** to omit `library.json`, including up to 1,000 recent operations.
Program logs may still mention these operations. With both sources off, the ZIP
contains only `diagnostics.json`, including system information.

Changing a choice prepares a fresh preview. Choose **Refresh** after reproducing
a problem or switching libraries. If the library changes while its summary is
selected, the old preview stays visible and **Save ZIP…** waits for a refresh.

Select a file on the left to read it. Use **Ctrl+F** to search the whole file.
Search is case-sensitive. Press **Enter** or **Next** to move to the next match.
Select lines with the mouse or **Shift** and the arrow keys. **Copy** or **Ctrl+C**
copies the selected lines. AM masks paths, names and free text. IDs, times,
file extensions and system details remain. Check the text before sharing it.

Choose **Save ZIP…** and select a local file. The suggested name includes today’s date. Cancel to keep reviewing. Confirm replacement only if you want to overwrite the selected ZIP. Choose a location outside library and log folders. If the destination changes before replacement, choose it again. AM writes exactly the previewed files, even if the logs have changed. Check any warnings and choose **Open Folder** to locate the ZIP.
**Close** cancels preparation. If saving has already started, it finishes in the
background.
