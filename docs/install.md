---
title: Install
nav_order: 2
---

# Install

JEditor Native runs on **Windows 10 or 11, x64**, where packaged builds are available. It also builds from source on
**Linux x64 and ARM64**, including Raspberry Pi OS 64-bit; see [Embedded boards](embedded.md#run-the-editor-on-a-raspberry-pi).

## Use a packaged build

Download `JEditorNative-<version>-windows-x64.zip` from the
[latest release](https://github.com/lightweight-editor/JEditorNative/releases/latest) and unzip it.

A packaged build is a folder named `launcher.dist` that holds `JEditorNative.exe`, the editor module, Qt's
DLLs and the helper programs (`JEditorDocs.exe`, `JEditorMcp.exe`, `JEditorShare.exe`). It does not need Python,
Visual Studio or Qt installed.

1. Copy the folder anywhere you like, for example `C:\Tools\JEditorNative`.
2. Run `JEditorNative.exe`. Pin it to the taskbar if you want; it has its own taskbar icon.
3. Optionally pass a folder or a file: `JEditorNative.exe D:\work\project` opens the folder as a project.

To make a packaged build yourself, see [Build the executable](#build-the-executable) below.

## What else to install

The editor works on its own. These programs unlock more features when they are present:

| Program | Used for | How to get it |
| --- | --- | --- |
| Python 3 | Running, debugging, the console, notebooks | Settings › Python Interpreter can download one (uv, winget or python.org, per user, no admin rights) |
| `debugpy`, `rope`, `coverage` in the project's interpreter | Debugging, rope refactorings, Run with Coverage | The editor offers to install them the first time you need them |
| `pytest` | The Tests window | `pip install pytest` in the project's interpreter |
| `ruff` | Live PEP 8 and similar checks, formatting | In the project's venv or on `PATH` |
| `git` | Everything under the Git menu | [git-scm.com](https://git-scm.com/) |
| A Python language server | Completion and diagnostics when you build from source | `basedpyright`, `pyright`, `pylsp` or `jedi-language-server` in the venv or on `PATH`. The packaged build includes **ty**. |
| `jupyter_client`, `ipykernel` | Running notebook cells | `pip install ipykernel` in the interpreter |
| `psycopg` 3 | PostgreSQL consoles | `pip install "psycopg[binary]"` |
| `PyMySQL` | MySQL / MariaDB consoles | `pip install PyMySQL` |
| OpenSSH client | Remote hosts, Deployment, Remote Development | Built into Windows (Settings › Optional features) |
| Docker | The Docker page and Docker interpreters | Docker Desktop |
| `gh` / `glab` | Open Task with GitHub or GitLab issues | GitHub CLI / GitLab CLI |

Language servers for other languages come from plugins: **Settings › Plugins › Marketplace**. Each plugin page
says which program it needs.

## Build from source

You need Visual Studio 2026 (MSVC 14.50) with its CMake, Qt 6.10 for MSVC 2022 x64, and Python 3.11–3.14.

```powershell
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # where Qt is installed
cmake --preset windows
cmake --build --preset release
cmake --install build --config Release                # puts _core.pyd and Qt into src/jeditor_native
```

Visual Studio's CMake is not on `PATH` by default. It lives under
`C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`.

Qt can be installed without an account:

```powershell
uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt --archives qtbase qtsvg
```

Run the editor from the source tree:

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native [folder or file]
```

### Build the executable

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py            # add --skip-native to reuse the installed module
```

The result is `dist\launcher.dist\JEditorNative.exe`. The script starts it once and fails if it does not exit
cleanly. Copy the whole `launcher.dist` folder to install it on another computer.

## Where settings live

Settings are in `%APPDATA%\JEditorNative\JEditorNative.ini`. User plugins (`plugins\`), colour schemes
(`colors\`), scratch files, remote project mirrors and `snippets.json` live in the same folder. Set
`JEDITOR_CONFIG_DIR` to use another folder, for example for a portable install on a USB drive.

## Uninstall

Delete the program folder and, to remove your settings too, `%APPDATA%\JEditorNative`.
