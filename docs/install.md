---
title: Install
nav_order: 2
---

# Install

Packaged builds need no Python, Qt or compiler. Download the file for your system from the
[latest release](https://github.com/lightweight-editor/JEditorNative/releases/latest):

| System | File |
| --- | --- |
| Windows 10 or 11, x64 | `JEditorNative-<version>-windows-x64.zip` |
| Linux x64 | `JEditorNative-<version>-linux-x64.tar.gz` |
| Linux ARM64, including Raspberry Pi 4 and 5 | `JEditorNative-<version>-linux-arm64.tar.gz` |
| macOS 15 or later, Apple silicon | `JEditorNative-<version>-macos-arm64.zip` |

## Agent workflows and headless MCP

These features were added after `v0.1.0.141`. If **Tools › Agent Workflows…** or the `--headless` option
is missing, choose a successful [development build](https://github.com/lightweight-editor/JEditorNative/actions?query=branch%3Adev)
for your system. Under **Artifacts**, download the matching archive below. On Linux and macOS, unpack the archive inside the download too.
You can also [build from source](building.md) or [build just the MCP server](building.md#build-only-the-mcp-server).

Use the full editor to [import your own workflow](workflow-import.md). For a [headless client](collaboration-ai.md#run-mcp-without-the-editor),
set the command to the absolute path of the helper. Keep it with the libraries in the package.

| System | Development artifact | Helper in the extracted package |
| --- | --- | --- |
| Windows | `JEditorNative-windows-x64` | `JEditorMcp.exe` beside `JEditorNative.exe` |
| Linux | `JEditorNative-linux-x64` or `JEditorNative-linux-arm64` | `JEditorMcp` beside `JEditorNative` |
| macOS | `JEditorNative-macos-arm64` | `JEditor Native.app/Contents/MacOS/JEditorMcp` |

## Windows

1. Unzip the file into a folder of your choice, for example `C:\Tools\JEditorNative`.
2. Run `JEditorNative.exe`. Pin it to the taskbar if you like.

### Open files from File Explorer

1. In **Settings › General**, select **Show “Open with JEditor Native” in File Explorer** and click **Apply**.
2. Right-click a file and choose **Open with JEditor Native**. On Windows 11, you may need to choose **Show more options** first.

The command applies to your Windows account. Double-clicking a file still opens it in the same default app.
If you move the editor, start it from the new location and enable the option again. Before deleting the editor, clear the option and click **Apply**.

### Open md, html and other files with JEditor Native

The first time you start the editor, it adds itself to Windows' **Open with** menu and **Default apps**, and a notification tells you so.

- To open a file once, right-click it in File Explorer and choose **JEditor Native** under **Open with**.
- To open a type on a double-click, click **Choose Default Apps…** in **Settings › General** and pick **JEditor Native** for `.md`, `.html` or any other type in Windows Settings.
- To take the editor off the list, clear **Show JEditor Native in “Open with” and Default apps** in **Settings › General** and click **Apply**. It stays off until you select it again.

File types that already have a default app keep it, because Windows only accepts a default that you pick yourself. A type with no
default app may open in JEditor Native on a double-click right away.

The list covers every extension of the enabled language plugins, such as `.py`, `.md`, `.html`, `.json`, `.yml` and `.ts`,
plus `.txt`, `.log`, `.diff`, `.patch` and `.env`. `.bat` and `.cmd` are left out so that a double-click still runs them.
After you install a language plugin, the list is updated the next time the editor starts.

This also applies to your Windows account only. If you move the editor, start it once from the new location. With several copies,
the one that is listed stays listed; select the option in another copy to switch. Before deleting the editor, clear the option and
click **Apply**. The editor does not add itself when it runs from source or with `JEDITOR_CONFIG_DIR` set.

### Test the top-level menu on Windows 11

The Windows x64 ZIP includes an [unsigned test package](https://learn.microsoft.com/en-us/windows/msix/package/unsigned-package)
in the `Explorer` folder. Installation requires administrator rights and can affect other accounts.
Use it only on a test PC with a build you trust. The classic command works without this extension.

Extract the entire ZIP and start the editor from its intended location. When you enable the option and click
**Apply** or **OK**, the editor registers the classic command first. If your account lacks the Windows 11 extension,
the editor starts installation automatically. Approve the Windows prompt under the same account.

If you cancel or installation fails, the command remains available under **Show more options**.
To retry, clear the option and apply, then enable it and apply again. You can also run `Explorer\Install.cmd` as administrator.

Clearing the option and clicking **Apply** hides both commands. The package stays installed for next time.
To remove it for your account, double-click `Explorer\Uninstall.cmd` and press `Y`.

## Open something from a terminal

| Command | What it opens |
| --- | --- |
| `JEditorNative.exe D:\work\project` | A project |
| `JEditorNative.exe "D:\work\退款 demo"` | A folder with Unicode characters and a space |
| `JEditorNative.exe main.py:42` | A file at a line |
| `JEditorNative.exe --review` | [The changes](review.md) in the project you are in |
| `JEditorNative.exe --review D:\work\project` | The changes in that project |

If several windows have the folder open, the most specific project takes the request. The window comes to the front
once it accepts the file or review. If it closes before accepting or takes more than two seconds to answer, the command
can open another window. The same options work with the Linux and macOS commands.

## Linux

The packages need glibc 2.38 or newer: Ubuntu 24.04, Debian 13, Fedora 39, Raspberry Pi OS based on Debian 13, or
later. On older systems, [build from source](building.md#linux).

```bash
tar -xzf JEditorNative-<version>-linux-x64.tar.gz
JEditorNative/install.sh
```

`install.sh` installs for the current user without root: the program goes to `~/.local/opt/jeditor-native`, a link
named `jeditor-native` to `~/.local/bin`, and an entry to the application menu. Run the script of a newer download to
update. You can also skip it and start `JEditorNative/JEditorNative` where you extracted it.

## macOS

1. Unzip the file and move **JEditor Native.app** to **Applications**.
2. The app is not notarised by Apple, so macOS blocks the first start. Try to open it once, then go to
   **System Settings › Privacy & Security** and choose **Open Anyway**.

## What differs between systems

| Feature | Windows | Linux | macOS |
| --- | --- | --- | --- |
| Interactive view of JavaScript notebook widgets | Included | Included ¹ | Not included |
| Audio and video player | Included | Included | Opens your system's player |
| Web browser window | Included | Included ¹ | Opens your system's browser |

¹ Some Linux systems do not let these windows start, Ubuntu 24.04 among them. The browser then opens your system's browser;
for notebook widgets, choose **Open in Browser**. [Why, and what you can do](troubleshooting.md#a-window-does-not-open-on-linux).

The rest of this guide applies to all three systems unless a page says otherwise.

## Optional programs

The editor works on its own. These programs unlock more when they are present:

| Program | Unlocks | Where to get it |
| --- | --- | --- |
| Python 3 | Running, debugging, the console, notebooks | The editor can [download one](first-project.md#2-choose-the-python-interpreter) |
| `git` | Everything in the **Git** menu | [git-scm.com](https://git-scm.com/) |
| `debugpy`, `rope`, `coverage` | Debugging, most refactorings, coverage | The editor offers to install them when you first need them |
| `pytest` | The **Tests** window | `pip install pytest` |
| `ruff` | Live style checks, formatting | `pip install ruff`, or on `PATH` |
| `ipykernel`, `jupyter_client` | Running notebook cells | `pip install ipykernel` |
| `psycopg` 3, `PyMySQL` | PostgreSQL, MySQL and MariaDB | `pip install "psycopg[binary]"`, `pip install PyMySQL` |
| `matplotlib` | The **Plots** window | `pip install matplotlib` |
| OpenSSH client | Remote hosts and deployment | Part of Windows (Settings › System › Optional features), Linux and macOS |
| `docker` or `podman` | Containers and Compose | Docker Desktop or Podman |
| `gh`, `glab` | Pull and merge requests, and tasks from GitHub or GitLab | GitHub CLI, GitLab CLI |
| `node` | Debugging JavaScript | [nodejs.org](https://nodejs.org/) |

Python packages go into the project's own interpreter. Everything else must be on `PATH`.

The packages include **ty** as the Python language server. Servers for other languages come from
**Settings › Plugins**; each plugin's page names the program it needs.

## Update and uninstall

- **New versions**: once a day the editor asks GitHub for the number of the latest release and shows a notification when
  there is a newer one. It downloads and installs nothing by itself. Turn this off in **Settings › General**, or check at
  any time with **Help › Check for Updates…**.
- **Update**: close the editor and replace the program folder, or run the new `install.sh`. Your settings are kept.
- **Uninstall**: delete the program folder (on Linux, run `uninstall.sh`). To remove your settings as well, delete the
  [settings folder](settings-file.md#where-it-is).
