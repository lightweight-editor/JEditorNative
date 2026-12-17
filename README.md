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
| JEditor Native (`python -m jeditor_native`) | 72 MB | 27 MB | 0.8 s | language server (optional), ~150 MB |
| JEditor Native (Nuitka executable) | 75 MB | 28 MB | 1.2 s | language server (optional), ~150 MB |

The Nuitka build is 40 MB on disk, Python runtime included. Once started, the editor uses no CPU
while idle. Code intelligence comes from a language server
running in its own process (basedpyright by default), so it can be left out entirely on small
machines.

## Features

| Area | What you get | Shortcut (PyCharm defaults) |
| --- | --- | --- |
| Editing | Tree-sitter highlighting (incremental), auto-indent and dedent, bracket and quote pairing, smart Home and Backspace, bracket matching | |
| | Comment / uncomment lines | `Ctrl+/` |
| | Duplicate line or selection, delete line | `Ctrl+D`, `Ctrl+Y` |
| | Move lines up / down | `Alt+Shift+Up` / `Down` |
| Code intelligence (LSP) | Completion as you type, on `.` and on demand | `Ctrl+Space` |
| | Quick documentation (also on mouse hover) | `Ctrl+Q` |
| | Go to declaration (also `Ctrl`+click) | `Ctrl+B` |
| | Find usages | `Alt+F7` |
| | Rename | `Shift+F6` |
| | Reformat code (server, or `ruff format` as a fallback) | `Ctrl+Alt+L` |
| | Problems panel with live diagnostics and squiggly underlines | `Alt+6` |
| Navigation | Go to file (fuzzy) | `Ctrl+Shift+N` |
| | File structure | `Ctrl+F12` |
| | Recent files | `Ctrl+E` |
| | Find action | `Ctrl+Shift+A` |
| | Go to line | `Ctrl+G` |
| Search | Find / replace in the file (regex, case, whole word) | `Ctrl+F` / `Ctrl+R` |
| | Find in files, on a worker thread | `Ctrl+Shift+F` |
| Run | Run the current file with the project's `.venv` (or `python` on PATH); click a traceback line to jump to it | `Shift+F10`, stop `Ctrl+F2` |
| Project | Project tree, tabs, session restore, memory indicator in the status bar | `Alt+1` |

Files keep their encoding, BOM and line endings when saved, and are written atomically.

## Requirements

- Windows 10 or 11, x64 (other platforms are not built or tested yet)
- To build: Visual Studio 2026 (MSVC 14.50) with its CMake, Qt 6.10 for MSVC 2022 x64, Python 3.11 – 3.14
- For code intelligence: a Python language server. Tried in order: `basedpyright-langserver`,
  `pyright-langserver`, `pylsp`, `jedi-language-server`, looked up in the project's `.venv`, `venv`
  or `env`, in the launching Python's `Scripts`, then on `PATH`.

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

Settings live in `%APPDATA%\JEditorNative\JEditorNative.ini`.

| Key | Meaning |
| --- | --- |
| `lsp/<language id>` | Language-server command for a language, e.g. `lsp/python=pylsp` or `lsp/rust=rust-analyzer`. Split by quoting rules, never through a shell. |
| `run/interpreter` | Python used by Run, instead of the project's virtual environment |

| Environment variable | Meaning |
| --- | --- |
| `JEDITOR_FONT_ENGINE=directwrite` | Use DirectWrite instead of the default GDI font engine (colour emoji, for example). GDI saves about 35 MB with CJK text on screen. |
| `JEDITOR_EXIT_AFTER_MS`, `JEDITOR_SCREENSHOT` | Unattended smoke runs: quit after that many milliseconds, saving a picture of the window first. The session is not written. |

## Layout

```
native/core     QtCore only: LSP client and types, JSON-RPC framing, file index, find in files, fuzzy matching
native/syntax   Tree-sitter: document mirror, incremental syntax tree, highlight query, QSyntaxHighlighter
native/ui       Widgets: editor, LSP integration, panels, main window
native/app      Application start-up; main.cpp is the standalone executable
native/python   The _core CPython extension module (stable ABI, Python 3.11+)
src/jeditor_native   The thin Python launch layer
exe/            Nuitka build
tests/native    Qt Test suites (CTest) · tests/python  pytest suites
```

See [architecture.md](architecture.md) for how the parts fit together.

## License

MIT
