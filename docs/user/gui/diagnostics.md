# Diagnostics

## General

Set **Job history** to choose how long to keep completed jobs. Select **Keep all** at zero days. See [History and removal](jobs.md#history-and-removal).

Open **File → Settings → General**. **Write diagnostic log** starts enabled.
Select **Detailed log (debug)** to include catalog query times, draft queue changes,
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

## Message History

Choose **Help → Message History…** to see up to 500 recent messages in this session.
The list shows local time, severity and text. It updates while you work, even when
file logging is off. Select one or more rows and choose **Copy**. With no selection,
**Copy** copies the entire list. Copied messages may contain private information.

## Feedback

- Choose **Help → Report a Bug…** or **Help → Suggest a Feature…** to open GitHub in your browser. AM fills in only the program version and operating system. Check the form before you submit it.
- For a question, visit [Discussions](https://github.com/Y2Kill/3D_am/discussions).
- Without a GitHub account, use **Help → Copy Report**. Paste the text into a message and fill in the steps, what you expected and what happened.

Anyone can read a public issue and its attachments. Keep personal information and diagnostic ZIPs out of public posts.

## Export Diagnostics

Choose **Help → Export Diagnostics…**, then **Browse…** or enter the full path to
a new local ZIP file. **Cancel** stops the operation before saving. **Save** starts
the export in the background. Closing the dialog after saving starts lets it finish.

The ZIP includes system information, logs from the current log folder and a summary
of the open library. Logs can cover earlier sessions and other libraries.
AM masks paths, names and free text. IDs, times, file extensions and system details
remain. After saving, check the replacement counts and any unavailable sources.
Open the ZIP and review its contents before sharing it. AM sends nothing automatically.
