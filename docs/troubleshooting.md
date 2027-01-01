---
title: Troubleshooting
nav_order: 17
---

# Troubleshooting

## I cannot find a menu or a panel

- The main menu is behind **☰** at the top left, or press `Alt`. To keep it visible, turn on
  **View › Appearance › Main Menu in a Separate Row**.
- `Shift+F12` puts all panels back in their default places.
- `Ctrl+Shift+A` finds any command by name.

## No completion or errors

1. Read the left end of the status bar. It names the language server or says why there is none.
2. For Python, choose an interpreter in **Settings › Python Interpreter**. If you built the editor from source, install a
   server in the project's `.venv`: `pip install basedpyright`.
3. For other languages, install the plugin from **Settings › Plugins** and the program it names.
4. A server that crashed stays off. Choose **Run › Restart Language Servers**. **View › Tool Windows › Log** shows its
   messages.

## The program does not run or debug

- "No interpreter": choose one in **Settings › Python Interpreter**.
- Debugging needs `debugpy` in that interpreter. The editor offers to install it; if that fails, run
  `pip install debugpy` in the terminal.

## Text is blurry, too small, or has no colour emoji

- Change **UI scale:** in **Settings › Appearance** and restart.
- On Windows, set the environment variable `JEDITOR_FONT_ENGINE=directwrite` and restart. This uses about 35 MB more
  memory with Chinese, Japanese or Korean text.

## A large file is read-only

Very large files, and files with extremely long lines, open read-only in pages. Close other large files and open it again;
if there is room, it becomes editable. Files over 50 MiB do not open.

## The project is very large

Exclude the folders that hold downloads, converted files or other data. Excluded folders stay in the project tree, but searching,
Go to File and the check for changed files leave them out.

- Right-click a folder in the project tree and choose **Mark Directory as › Excluded**. **Unmark Directory** takes it back. The whole
  list is in **Settings › Project Structure**.
- Folders that you excluded in PyCharm are excluded here from the start, until you mark a folder yourself.
- When Git ignores a folder with 5,000 files or more, the editor asks whether to exclude it.
- Version control folders, virtual environments, caches, `node_modules`, `build` and `dist` are always left out.

## macOS does not open the app

The app is not notarised. Open **System Settings › Privacy & Security** and choose **Open Anyway**.

## A window does not open on Linux

The web browser, the interactive view of notebook widgets and the media player are separate programs. When one cannot
start, the editor says so and, except for the interactive view, uses your system's program instead. There are two usual reasons:

- **The system blocks the browser's sandbox.** Ubuntu 23.10 and later, and other systems that restrict unprivileged user
  namespaces with AppArmor, do this to programs without an AppArmor profile. It affects the web browser and the
  interactive view. The editor never turns the sandbox off. An administrator can allow the programs in the `webview`
  folder with an AppArmor profile; Chromium's
  [notes on this restriction](https://chromium.googlesource.com/chromium/src/+/main/docs/security/apparmor-userns-restrictions.md)
  show one.
- **A system library is missing.** This happens on minimal installations. Start `webview/JEditorBrowser` or
  `media/JEditorMedia` from the program folder in a terminal to see which. On Ubuntu 24.04 and Debian 13, this installs
  the usual ones:

  ```bash
  sudo apt install libnss3 libasound2t64 libpulse0 libgbm1 libxcomposite1 libxdamage1 libxrandr2 libxtst6 \
      libxkbfile1 libxshmfence1
  ```

## Remote hosts

| Message or problem | What to do |
| --- | --- |
| "SSH failed" | Set up key authentication, then run `ssh user@host` once in a terminal to accept the host's key. Background connections never ask for a password. |
| "Use POSIX Python 3" | Give the path of a Python 3 on the remote Linux or macOS computer |
| "Install the OpenSSH client" | On Windows, add it in Settings › System › Optional features. It must be on `PATH`, outside the project. |
| No completion in a remote project | Install basedpyright, pyright or python-lsp-server on the host |
| A file was not synchronised | You changed it as well, so the editor kept yours. Compare the two, delete or overwrite your copy, and synchronise again. |

## Code With Me

| Problem | What to do |
| --- | --- |
| Others cannot connect | Allow `JEditorShare.exe` in the Windows Firewall for private networks, and check that all computers are on the same network. The invitation dialog lists other addresses to try. |
| "The session key did not match" | Copy the whole invitation again. Every session has a new key. |
| "Out of sync" | Start a new session. The editor ends the old one rather than risk a damaged document. |

## AI Assistant

| Message | What to do |
| --- | --- |
| "Sign in with ant auth login…" | Run `ant auth login` in a terminal, or set `ANTHROPIC_API_KEY`, then restart the editor |
| "curl.exe was not found" | It is part of Windows, in `C:\Windows\System32`. Make sure that this folder is on `PATH`. |

## MCP and agent workflows

| What you see | What to check |
| --- | --- |
| `JEditorMcp --headless` appears idle | The server waits for messages on standard input. [Configure your MCP client](collaboration-ai.md#run-mcp-without-the-editor) with absolute paths to the program and project, then request `tools/list`. |
| A tool is missing | Check both `--access` and the saved permission for this folder. The lower [permission level](mcp-tools.md) applies. |
| `get_workflow_step` finds no share | Use the same project root and [settings folder](settings-file.md#where-it-is) as the owner. Check `JEDITOR_CONFIG_DIR` if set. Keep the [sharing dialog](collaboration-ai.md#share-one-workflow-step) open and check the expiry, version and attempt. |
| An item already has a newer report | Check with the owner before using the [current revision](mcp-tools.md#report-one-workflow-item). If only the response was lost, retry with the exact same arguments. |
| A full check stays incomplete | Bind the slot to a local test configuration and [run it from the step](workflow-checks.md). Remove filters. Check for an empty report, skipped cases or changes since the run. |
| You cannot tell whether a handoff was pasted or a check started | Inspect the original terminal, report or destination file before trying again. After reopening, choose [Check uncertain action…](agent-workflows.md#change-owners-pause-or-reopen) to mark it for verification. |

## After a crash or a power failure

A few seconds after you stop typing, the editor keeps a copy of unsaved text in the `recovery` folder of the
[settings folder](settings-file.md#where-it-is). When it did not close normally, the next start offers to restore those
files. Restored text opens in the editor; your file changes only when you save. Notebooks and files without a name are not
copied.

If the editor itself crashed, it also leaves a report in the `crashes` folder: **Help › Show Crash Reports**. Nothing is
sent anywhere. A `.dmp` file can contain text that was open at that moment, so look at the `.txt` file first and share the
`.dmp` only with someone you trust.

## Start again with default settings

Close the editor and rename the [settings folder](settings-file.md#where-it-is). Your old settings stay in the renamed folder.

## Report a problem

[Open an issue](https://github.com/lightweight-editor/JEditorNative/issues) with the steps, your system, and what
**View › Tool Windows › Log** shows. Remove anything private first.
