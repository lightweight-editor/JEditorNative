# JEditor Native

A lightweight Python IDE written in C++ (Qt 6 Widgets), with the everyday PyCharm workflow and a
fraction of the memory and CPU. The editor is a C++ extension module (`_core`); a thin Python layer
starts it, and Nuitka builds the executable from that layer.

[繁體中文](README/README_zh-TW.md) · [简体中文](README/README_zh-CN.md)

## Why

Measured on Windows 11 (1920×1080, 100 % scaling), each editor opening the same Python file with
Chinese comments, about 20 seconds after start:

| | Editor working set | Editor private memory | Start-up CPU | Child processes |
| --- | --- | --- | --- | --- |
| JEditor (PySide6) | 419 MB | 297 MB | 6.2 s | QtWebEngine, 223 MB |
| JEditor Native (`python -m jeditor_native`) | 74 MB | 29 MB | 1.0 s | language server (optional), ~150 MB |
| JEditor Native (Nuitka executable) | 81 MB | 31 MB | 0.6 s | language server (optional), ~150 MB |

The Nuitka build is 43 MB on disk, Python runtime included. Once started, the editor uses no CPU
while idle. Code intelligence comes from a language server
running in its own process (basedpyright by default), so it can be left out entirely on small
machines.

## Features

Shortcuts follow PyCharm on Windows, with the user's keymap ("Windows Proper Redo": `Ctrl+Y` redoes).
Every shortcut can be changed in Settings › Keymap.

| Area | What you get | Shortcut |
| --- | --- | --- |
| Editing | Tree-sitter highlighting for Python, regex highlighting for 20 plugin languages, smart indent, pairing, smart Home/Backspace | |
| | Comment, duplicate, move lines; Start New Line (before) | `Ctrl+/`, `Ctrl+D`, `Alt+Shift+Up/Down`, `Shift+Enter`, `Ctrl+Alt+Enter` |
| | Multiple carets | `Alt+J`, `Alt+Shift+J`, `Ctrl+Alt+Shift+J`, `Alt+Shift`+click |
| | Code folding (Tree-sitter, LSP or indentation) | `Ctrl+-` / `Ctrl+=`, `Ctrl+Shift+-` / `Ctrl+Shift+=` |
| | Extend / Shrink Selection | `Ctrl+W` / `Ctrl+Shift+W` |
| | Live templates with placeholders | `Tab`, `Ctrl+J` |
| | Text tools: case, join, sort, dedupe, trim, naming styles, Base64/URL/HTML/JSON, number base, align, statistics | `Ctrl+Shift+U`, `Ctrl+Shift+J`, Edit › Text |
| | Paste from history, indent to caret on paste, macros, bookmarks | `Ctrl+Shift+V`, `F11`, `Shift+F11` |
| | Encodings (UTF-8/16, Big5, GB18030, Shift_JIS…), line separators, soft-wrap, auto-save on focus loss, reload on external change | File menu, status bar |
| Code intelligence (LSP) | Completion, quick documentation, go to declaration, find usages, rename, reformat (server, ruff or built-in JSON) | `Ctrl+Space`, `Ctrl+Q`, `Ctrl+B`, `Alt+F7`, `Shift+F6`, `Ctrl+Alt+L` |
| | Quick fixes, parameter info, usage highlighting, live diagnostics | `Alt+Enter`, `Ctrl+P`, `Alt+6` |
| Navigation | Go to file, file structure, recent files, find action, go to line, recent projects | `Ctrl+Shift+N`, `Ctrl+F12`, `Ctrl+E`, `Ctrl+Shift+A`, `Ctrl+G` |
| | Back / Forward, select opened file, Copy Path/Reference, Copy Absolute Path | `Ctrl+Alt+Left/Right`, `Alt+F1`, `Ctrl+Alt+Shift+C`, `Ctrl+Shift+C` |
| Search | Find / replace in file, find in files on a worker thread | `Ctrl+F` / `Ctrl+R`, `Ctrl+Shift+F` |
| Run | Run configurations (script, module, pytest; parameters, environment, `.env`), PyCharm's imported automatically; a tab per configuration with ANSI colours, progress bars and input | `Shift+F10`, `Ctrl+Shift+F10`, `Alt+Shift+F10`, `Ctrl+F2` |
| | Plots tool window for matplotlib figures | |
| Debug | debugpy: breakpoints (conditions, hit counts, log messages), stepping, frames, variables, watches, evaluate, exception breakpoints, attach | `Shift+F9`, `Ctrl+F8`, `F7`/`F8`/`Shift+F8`, `F9`, `Alt+F9`, `Alt+F8` |
| Tests | pytest tree with rerun failed, run selected, jump to failure | Run menu, project tree |
| Terminal | ConPTY terminal (PowerShell), tabs, the project's venv activated, CJK input; Python Console | `Alt+F12`, `Ctrl+Shift+T` |
| Git | Gutter change markers, Commit tool window, push, update, branches, rollback, blame, history, stash, clone, side-by-side diff | `Ctrl+K`, `Ctrl+Shift+K`, `Ctrl+T`, `` Ctrl+Shift+` ``, `Ctrl+Alt+A`, `Ctrl+Alt+Z` |
| Project | Project tree with new/rename/delete (Recycle Bin), excluded folders, `.gitignore`, open in terminal or Explorer; per-project sessions; projects in this or a new window | `Alt+1`, `Alt+0`, `Alt+7`, `Ctrl+Shift+F12` |
| Python | Interpreter per project, create `.venv`, install / upgrade / remove packages (pip or uv) | Settings › Python Interpreter |
| Markdown | Live preview: editor only, split or preview only | buttons at the tab's top right |
| Appearance | UI themes (Islands Dark default, Dark, Darcula, High Contrast, Islands Light, Light, Paper, sync with OS), editor colour schemes (PyCharm's built-ins, Monokai, GitHub, Solarized; `.icls` import), Fusion or Windows 11 style, UI scale, fonts, zoom; every size follows the UI font | `Ctrl+Shift+.` / `Ctrl+Shift+,` / `Ctrl+0`, `Ctrl+Alt+S` |
| Languages | English, 繁體中文, 简体中文, 日本語 built in; plugins add more | Settings › General |
| Plugins | Languages, translations, colour schemes and live templates from a `plugin.json` folder ([docs/plugins.md](docs/plugins.md)) | Settings › Plugins |

Files keep their encoding, BOM and line endings when saved, and are written atomically.

## Requirements

- Windows 10 or 11, x64 (other platforms are not built or tested yet)
- To build: Visual Studio 2026 (MSVC 14.50) with its CMake, Qt 6.10 for MSVC 2022 x64, Python 3.11 – 3.14
- For code intelligence: a Python language server. Tried in order: `basedpyright-langserver`,
  `pyright-langserver`, `pylsp`, `jedi-language-server`, looked up in the project's `.venv`, `venv`
  or `env`, in the launching Python's `Scripts`, then on `PATH`.
  Other languages use the servers their plugin lists (clangd, rust-analyzer, gopls, typescript-language-server…)
  when they are on `PATH`.
- Optional, in the project's interpreter: `debugpy` for debugging and `pytest` for the Tests window
  (the editor offers to install debugpy), `matplotlib` for the Plots window, `git` on `PATH` for Git.

## Build

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # where Qt is installed
cmake --preset windows
cmake --build --preset release
ctest --preset release                                # C++ tests
cmake --install build --config Release                # puts _core.pyd and Qt into src/jeditor_native
.venv\Scripts\python.exe -m pytest                    # Python layer tests
```

Qt can be installed without an account with `uvx --from aqtinstall aqt install-qt windows desktop
6.10.3 win64_msvc2022_64 -O D:\Qt --archives qtbase qtsvg`. Tree-sitter and its Python grammar are
downloaded by CMake, pinned by version and SHA-256.

## Run

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native [folder or file]
```

A folder opens as the project. A file opens inside its project: the nearest folder above it with
`.git`, `pyproject.toml`, `setup.py`, `setup.cfg`, `.venv`, `.idea` or `requirements.txt`. With
no argument the last session is restored. `build\native\Release\JEditorNative.exe` runs the same
editor without Python, for development and measurement.

## Executable (Nuitka)

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py            # add --skip-native to reuse the installed module
```

The result is `dist\launcher.dist\JEditorNative.exe`, with the C++ module, Qt's DLLs, the Windows
platform plugin and `python3.dll` (which the stable-ABI module links) beside it. The script then
starts the executable once and fails if it does not exit cleanly.

## Configuration

Settings are edited in Settings (`Ctrl+Alt+S`) and stored in `%APPDATA%\JEditorNative\JEditorNative.ini`.
User plugins (`plugins\`), colour schemes (`colors\`) and `snippets.json` live in the same folder.

| Key | Meaning |
| --- | --- |
| `lsp/<language id>` | Language-server command for a language, e.g. `lsp/python=pylsp`. Split by quoting rules, never through a shell. |
| `keymap/<Action>` | Shortcuts for a menu action, e.g. `keymap/DeleteLine=Ctrl+Y`; empty unbinds it |
| `run/interpreter` | Default Python when a project has none of its own |
| `terminal/shell` | Terminal command, e.g. `cmd.exe` (default: `pwsh.exe -NoLogo`, else `powershell.exe -NoLogo`) |
| `ui/language` | `en`, `zh_TW`, `zh_CN`, `ja` or a plugin's locale; empty follows the system |
| `appearance/*`, `editor/*` | Theme, colour scheme, style, UI scale, fonts, tab limit, auto-save |

| Environment variable | Meaning |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | Use this folder for the settings, plugins and schemes (portable installs, tests) |
| `JEDITOR_FONT_ENGINE=directwrite` | Use DirectWrite instead of the default GDI font engine (colour emoji, for example). GDI saves about 35 MB with CJK text on screen. |
| `JEDITOR_EXIT_AFTER_MS`, `JEDITOR_SCREENSHOT` | Unattended smoke runs: quit after that many milliseconds, saving a picture of the window first. The session is not written. |

## Layout

```
native/core     QtCore only: LSP/DAP clients, Git, ConPTY terminal emulator, run configurations, plugins, text tools
native/syntax   Tree-sitter and regex highlighting, outline, folds, selection ranges
native/plugins  Built-in language plugins (embedded)
native/i18n     Built-in translations (embedded)
native/ui       Widgets: editor, tool windows, dialogs, themes, main window
native/app      Application start-up; main.cpp is the standalone executable
native/python   The _core CPython extension module (stable ABI, Python 3.11+)
src/jeditor_native   The thin Python launch layer
exe/            Nuitka build, translation string collector
tests/native    Qt Test suites (CTest) · tests/python  pytest suites
```

See [architecture.md](architecture.md) for how the parts fit together.

## License

MIT
