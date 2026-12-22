# JEditor Native

A lightweight Python IDE written in C++ (Qt 6 Widgets), with the everyday PyCharm workflow and a
fraction of the memory and CPU. The editor is a C++ extension module (`_core`); a thin Python layer
starts it, and Nuitka builds the executable from that layer.

[繁體中文](README/README_zh-TW.md) · [简体中文](README/README_zh-CN.md)

**[User guide](https://lightweight-editor.github.io/JEditorNative/)** ([繁體中文](https://lightweight-editor.github.io/JEditorNative/zh-TW/)):
installing, your first project, editing, navigation, refactoring, running and debugging, Git, tools, remote work,
Code With Me, the AI Assistant, customisation, a shortcut cheat sheet and troubleshooting. Its source is in
[`docs/`](docs/index.md).

## Download

Windows 10 and 11 (x64): download `JEditorNative-<version>-windows-x64.zip` from the
**[latest release](https://github.com/lightweight-editor/JEditorNative/releases/latest)**, unzip it anywhere and run
`JEditorNative.exe`. No Python, Visual Studio or Qt is needed. Every push to `main` publishes a new release after the
build and all tests pass.

## Why

Measured on Windows 11 (1920×1080, 100 % scaling), each editor opening the same Python file with
Chinese comments, about 20 seconds after start:

| | Editor working set | Editor private memory | Start-up CPU | Child processes |
| --- | --- | --- | --- | --- |
| JEditor (PySide6) | 419 MB | 297 MB | 6.2 s | QtWebEngine, 223 MB |
| JEditor Native (`python -m jeditor_native`) | 76 MB | 30 MB | 0.8 s | language server (optional), ~150 MB |
| JEditor Native (Nuitka executable) | 80 MB | 32 MB | 0.7 s | language server (optional), ~150 MB |

The table above records the previous build with an external Python server. The welcome screen of the current
build uses about 18 MB of private memory. Everything heavy is a separate program that starts only when used: language
servers, debuggers and Jupyter kernels, and the helpers below.

| Helper | Started by | Libraries it keeps out of the editor |
| --- | --- | --- |
| `JEditorMcp` | Tools › MCP Server | QtNetwork |
| `JEditorShare` | Tools › Code With Me | QtNetwork |
| `JEditorWidgets` | Open Interactive View on a notebook widget | Qt WebEngine (about 240 MB on disk) |
| `JEditorBrowser` | View › Web Browser | Qt WebEngine (shared with `JEditorWidgets`) |
| `JEditorMedia` | Opening an audio or video file | Qt Multimedia and FFmpeg (about 48 MB) |

Windows releases now include **ty** for Python. JSON, JSONC and Markdown use **JEditorDocs** for diagnostics, document symbols, folding and basic completions. Each server starts on demand. Installing the JSON or Markdown server plugin takes precedence when its executable is available.
The **Feather** and **Feather Light** themes, tool window stripes on both sides, a header with the main menu behind ☰, and searchable settings are available in the editor.

## Features

Shortcuts follow PyCharm on Windows, with the user's keymap ("Windows Proper Redo": `Ctrl+Y` redoes).
Every shortcut can be changed in Settings › Keymap. [docs/pycharm-feature-map.md](docs/pycharm-feature-map.md)
maps each of PyCharm's 398 default-keymap actions and its feature areas to what JEditor Native does.

Press `Ctrl+Shift+N` or double-tap `Shift`, type `src/main.py:12:3`, then press `Enter` to jump there or `Shift+Enter` to open it on the right.
Use `Alt+Enter` on a Python function to fill in missing annotations. Review the editable `object` placeholders.
On simple imports, adding an alias updates references highlighted by the language server in this file.
Install tox, Sphinx, Twisted or Nose in the selected interpreter before running that configuration.

Notebook editing works offline. Running cells uses `jupyter_client` and `ipykernel` in the selected Python environment. Opening a notebook never starts its code. The SQL tool uses Python's built-in SQLite support, `psycopg` 3 for PostgreSQL or `PyMySQL` for MySQL / MariaDB. Query tabs default to read-only and cap previews at 1,000 rows and 100 columns. These tools start their external processes on demand.

Click the background task count in the status bar to follow or cancel an individual search, index,
replacement, inspection, run, test or coverage job. `Ctrl+Shift+F5` rebuilds the file index and refreshes
Git status. Cancelling a multi-file replacement keeps changes already applied.

Files of 128 KiB or larger open in plain-text mode. The editor reads them on workers and displays them
in small batches. Very long lines, dense files and files above the available editing budget use read-only
pages. Close another large tab and retry to edit when there is space. The open-file limit is 50 MiB.

Use `Ctrl+Alt+Shift+I` to run a named [inspection](docs/pycharm-inspections.md) and `Ctrl+Alt+Shift+H`
to choose the current file's checks. The Coverage panel keeps the latest result for up to four
configurations. Selecting a result also changes the editor's coverage marks.

Use `Alt+8` to manage concurrent runs and tests, `F10` to switch between C/C++ headers and sources, and `Ctrl+Alt+Q` to toggle Markdown preview. In HTML, type `ul>li.item*2` on its own line and press `Tab`.

| Area | What you get | Shortcut |
| --- | --- | --- |
| Editing | Tree-sitter highlighting for Python, regex highlighting for 20 plugin languages, smart indent, pairing, smart Home/Backspace | |
| | Split editors, breadcrumbs, sticky lines, minimap, inlay hints, right margin and visual guides, indent guides, whitespace | View › Editor Tabs, Settings › Editor |
| | Move statement / element, Complete Current Statement, Surround With / Unwrap, postfix templates, Cyclic Expand Word, Split Line, Auto-Indent, block comments, matching brace, column selection | `Ctrl+Shift+Up/Down`, `Ctrl+Alt+Shift+Left/Right`, `Ctrl+Shift+Enter`, `Ctrl+Alt+T`, `Ctrl+Shift+Delete`, `Alt+/`, `Ctrl+Enter`, `Ctrl+Alt+I`, `Ctrl+Shift+/`, `Ctrl+Shift+M`, `Alt+Shift+Insert` |
| | Comment, duplicate, move lines; Start New Line (before) | `Ctrl+/`, `Ctrl+D`, `Alt+Shift+Up/Down`, `Shift+Enter`, `Ctrl+Alt+Enter` |
| | Multiple carets | `Alt+J`, `Alt+Shift+J`, `Ctrl+Alt+Shift+J`, `Alt+Shift`+click |
| | Code folding (Tree-sitter, LSP, indentation, `# region`) | `Ctrl+-` / `Ctrl+=`, `Ctrl+Shift+-` / `Ctrl+Shift+=`, `Ctrl+.`, `Ctrl+Alt+.` |
| | Extend / Shrink Selection | `Ctrl+W` / `Ctrl+Shift+W` |
| | Live templates with placeholders | `Tab`, `Ctrl+J` |
| | Text tools: case, join, sort (also natural order), dedupe, trim, naming styles, Base64/URL/HTML/JSON, number base, align, statistics | `Ctrl+Shift+U`, `Ctrl+Shift+J`, Edit › Text |
| | Paste from history, indent to caret on paste, macros, bookmarks (numbered and mnemonic), Local History, scratch files | `Ctrl+Shift+V`, `F11`, `Shift+F11`, `Ctrl+F11`, `Ctrl+Shift+0-9`, `Ctrl+Alt+Shift+Insert` |
| | Encodings (UTF-8/16, Big5, GB18030, Shift_JIS…), line separators, soft-wrap, auto-save on focus loss, reload on external change | File menu, status bar |
| Code intelligence (LSP) | Completion, quick documentation, go to declaration, find usages, rename, reformat (server, ruff, black, autopep8, yapf, a plugin formatter or built-in JSON; optionally on save) | `Ctrl+Space`, `Ctrl+Q`, `Ctrl+B`, `Alt+F7`, `Shift+F6`, `Ctrl+Alt+L` |
| | Quick fixes and Python intentions including signature annotations and import aliases, parameter info, usage highlighting, type info, quick definition, live diagnostics from the active server and optional Ruff, next/previous error | `Alt+Enter`, `Ctrl+P`, `Ctrl+Shift+F7`, `Ctrl+Shift+P`, `Ctrl+Shift+I`, `Alt+6`, `F2` / `Shift+F2` |
| Refactoring | Rename, Change Signature, Move, Copy, Safe Delete, Extract Method, Introduce Variable / Constant / Field / Parameter, Inline (rope), move methods up/down in one file, turn a method into a function, convert a module to a single-file package and back, Optimize Imports, Generate (override / implement methods), Inspect Code | `Shift+F6`, `Ctrl+F6`, `F6`, `F5`, `Alt+Delete`, `Ctrl+Alt+M/V/C/F/P/N`, `Ctrl+Alt+O`, `Alt+Insert`, `Alt+Shift+I` |
| Navigation | Search Everywhere, go to file / class / symbol / implementation / type / super method / test, file structure, recent files and locations, Switcher, find action, go to line, call hierarchy | Double `Shift`, `Ctrl+Shift+N`, `Ctrl+N`, `Ctrl+Alt+Shift+N`, `Ctrl+Alt+B`, `Ctrl+Shift+B`, `Ctrl+U`, `Ctrl+Shift+T`, `Ctrl+F12`, `Ctrl+E`, `Ctrl+Shift+E`, `Ctrl+Tab`, `Ctrl+Shift+A`, `Ctrl+G`, `Ctrl+Alt+H` |
| | Back / Forward, last edit location, next/previous method, Select In, Copy Path/Reference, Copy Absolute Path | `Ctrl+Alt+Left/Right`, `Ctrl+Shift+Backspace`, `Alt+Up/Down`, `Alt+F1`, `Ctrl+Alt+Shift+C`, `Ctrl+Shift+C` |
| Search | Find / replace in file (in selection, history), find and replace in files on a worker thread with scope and file mask | `Ctrl+F` / `Ctrl+R`, `Ctrl+Shift+F` / `Ctrl+Shift+R`, `Ctrl+F3` |
| Run | Run configurations (script, module, pytest, unittest, doctest, tox, Sphinx, Twisted Trial, Nose, shell script with explicit interpreter; parameters, environment, `.env`), PyCharm's imported automatically; a tab per configuration with ANSI colours, progress bars and input; run markers in the gutter; Run with Coverage | `Shift+F10`, `Ctrl+Shift+F10`, `Alt+Shift+F10`, `Ctrl+F5`, `Ctrl+F2`, `Ctrl+Alt+F6` |
| | Execute selection in the Python Console | `Alt+Shift+E` |
| | Plots tool window for matplotlib figures | |
| Debug | debugpy: breakpoints (conditions, hit counts, log messages, temporary), View Breakpoints, stepping incl. Smart Step Into, frames, variables, watches, evaluate, exception breakpoints, attach; JavaScript with Node.js (Run › Node.js Interpreter… chooses which) | `Shift+F9`, `Ctrl+F8`, `Ctrl+Shift+F8`, `F7`/`F8`/`Shift+F8`, `Shift+F7`, `F9`, `Alt+F9`, `Alt+F8`, `Ctrl+Alt+F8`, `Alt+F10`, `Ctrl+Alt+F5` |
| Tests | pytest tree with rerun failed, run selected, jump to failure | Run menu, project tree |
| Terminal | ConPTY terminal (PowerShell, or Command Prompt, Git Bash, WSL… for the default or one tab), tabs, the project's venv activated, CJK input; Python Console | `Alt+F12`, `Ctrl+Shift+T` |
| Python | Related Python symbols and method hierarchy | `Ctrl+Alt+Home`, `Ctrl+Shift+H` |
| Project and Git | Additional project roots, source and test folders, exclusions, Git changelists and hunk staging | `Ctrl+Alt+Shift+S`, `Alt+Shift+M`, `Ctrl+Space` |
| Git | Gutter change markers, Commit tool window, Git Log with graph, VCS popup, push, update, branches, rollback, blame, history, stash, cherry-pick, reset, clone, side-by-side diff; pushing a new branch asks which remote | `Ctrl+K`, `Alt+9`, ``Alt+` ``, `Ctrl+Shift+K`, `Ctrl+T`, `` Ctrl+Shift+` ``, `Ctrl+Alt+A`, `Ctrl+Alt+Z` |
| Project | Welcome screen, New Project (`.venv` made with venv, uv, virtualenv or conda, and `git init`), project tree with new/rename/delete (Recycle Bin), excluded folders, `.gitignore`, open in terminal or Explorer; per-project sessions; projects in this or a new window | `Alt+1`, `Alt+0`, `Alt+7`, `Alt+2`, `Ctrl+Shift+F12`, `F12`, `Shift+F12`, `Ctrl+Alt+]` / `[` |
| Python | Interpreter per project, create `.venv`, install / upgrade / remove packages (pip or uv, automatic or chosen); when no Python is found, download one (uv, winget or the python.org installer checked against a pinned SHA-256, per user, no admin rights) | Settings › Python Interpreter |
| Notebooks | Create or open nbformat 4 notebooks, edit code and Markdown, run one or all cells in a persistent Python kernel, inspect text, PNG and static HTML output such as DataFrames, answer `input()` prompts, use ipywidgets (sliders, dropdowns, buttons…) drawn as native controls | File › New Jupyter Notebook, `Ctrl+Enter`, `Shift+Enter` |
| Database | SQLite, PostgreSQL or MySQL / MariaDB, independent query tabs, schema and row previews, CSV export, entity-relationship diagram. Writes need explicit confirmation | Tools › Database, Settings › Database, `Ctrl+Enter` |
| Services and Docker | Running configurations; Docker or Podman containers grouped by Compose project (start, stop, restart, logs), Compose Up / Down, images, volumes and networks | `Alt+8` |
| Diagrams and views | UML class and module import diagrams, Endpoints (Flask, FastAPI, Django routes), Charts for CSV, JSONPath, profiler (cProfile, yappi or pyinstrument) and benchmarks | `Ctrl+Alt+Shift+U`, View › Endpoints, Tools, Run › Profile |
| Tasks | Contexts of open files, Open Task from Jira, YouTrack, GitHub (`gh`) or GitLab (`glab`) with time tracking per task | `Alt+Shift+N`, `Alt+Shift+S` / `L` / `X` |
| Remote | SSH and Docker interpreters, Remote Hosts (browse, transfer, run), Deployment with upload on save, Remote Development: open an SSH project as a synchronised local mirror with a remote terminal and the Python language server running on the host | Tools › Remote Hosts, Tools › Deployment, Tools › Remote Development |
| Embedded boards | Raspberry Pi over SSH (Add Raspberry Pi profile, Test Connection, Debug on Remote Host with debugpy over SSH, GPIO project template); MicroPython boards such as Raspberry Pi Pico and ESP32 through mpremote (run, upload, board files, reset, REPL); the editor itself builds on Linux ARM64 for Raspberry Pi OS | Settings › Remote Interpreters, Run › Debug on Remote Host…, Tools › MicroPython |
| Code With Me | Share the current tab on the LAN; guests join with an invitation and edit live. Encrypted with AES-256-GCM | Tools › Code With Me |
| AI | AI Assistant chat about the current file with the Claude API, an OpenAI-compatible server (OpenAI, Ollama, LM Studio…) or a local CLI you are signed in to (`claude -p`, `codex exec`, `gemini -p`, `agy -p` or your own command), Agent mode where Claude reads, searches and edits project files with your approval of every change, Complete Line with AI, a local MCP server for AI clients such as Claude Code | Tools › AI Assistant, `Alt+Shift+\`, Tools › MCP Server |
| Offline completion | Complete Line Locally learns from the project's own code (n-gram model, about 25 MB at most); Complete Line with Local Model uses your own Ollama, llama.cpp or LM Studio server on this computer | `Ctrl+Alt+\`, `Ctrl+Alt+Shift+\`, Tools › Configure Local Model |
| Images and media | Images (PNG, JPEG, GIF, WebP, TIFF, SVG…) open in a viewer tab with zoom; audio and video (MP3, WAV, FLAC, MP4, MKV, WebM…) play in a separate player that starts only when needed | Open the file |
| Learning | Five interactive lessons that advance when you perform each step | Help › Learn IDE Features |
| Compare | File and folder comparisons in the background, stage text hunks in working diffs, preview and confirm individual or batch copies | File › Compare Files / Compare Folders |
| Markdown | Live preview: editor only, split or preview only | buttons at the tab's top right |
| Settings sync | Export and import settings as one JSON file, keep them in a Git repository (Settings Repository), or sync them automatically every ten minutes like JetBrains Settings Sync; changes to programs the editor runs are confirmed first | File › Manage IDE Settings |
| Performance scripts | Time scripted steps (open, type, run actions, wait for background work) in the real window and see each step's duration and memory | Help › Run Performance Script |
| Appearance | UI themes (Feather default, Feather Light, Islands Dark, Dark, Darcula, High Contrast, Islands Light, Light, Paper, sync with OS), editor colour schemes (PyCharm's built-ins, Monokai, GitHub, Solarized; `.icls` import), Fusion or Windows 11 style, UI scale, fonts, zoom; every size follows the UI font | `Alt+Shift+.` / `Alt+Shift+,` (editor), `Alt+Shift+=` / `-` / `0` (IDE), ``Ctrl+` ``, `Ctrl+Alt+S` |
| Languages | English, 繁體中文, 简体中文, 日本語 built in; plugins add more | Settings › General |
| Plugins | The [marketplace](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins) offers 82 plugins. These include 31 programming language plugins, 15 server integrations for 22 built-in language IDs, and 36 tools for frameworks, version control, formatting and other workflows. Install the listed server or tool separately. [Plugin format](docs/plugins.md) | Settings › Plugins |
| EditorConfig | `.editorconfig` indentation, line separators, charset, trailing whitespace, final newline and line length | |

Files keep their encoding, BOM and line endings when saved, and are written atomically.

## Requirements

- Windows 10 or 11, x64 (packaged builds). Linux x64 and ARM64, including Raspberry Pi OS 64-bit, build from source:
  see [Embedded boards](docs/embedded.md#run-the-editor-on-a-raspberry-pi) for the steps (`cmake --preset linux`).
- To build: Visual Studio 2026 (MSVC 14.50) with its CMake, Qt 6.10 for MSVC 2022 x64, Python 3.11 – 3.14
- The first Windows package build downloads the pinned ty wheel and verifies SHA-256.
  Source builds can use basedpyright, pyright, pylsp or jedi-language-server.
- For other languages, install a language server integration from **Settings → Plugins → Marketplace**
  and put its executable on `PATH`. The [plugin catalog](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins)
  lists dependencies. An explicit command in **Settings → Languages** takes precedence.
- Optional: Qt WebEngine for the same Qt version (`aqt install-qt ... -m qtwebengine qtwebchannel qtpositioning`)
  builds `JEditorWidgets`, the window for notebook widgets with their own JavaScript such as bqplot; `qtmultimedia`
  builds `JEditorMedia`, the audio and video player; `qtimageformats` adds WebP, TIFF, TGA and ICNS images.
- Optional programs on `PATH`: the OpenSSH client for remote work, `docker` or `podman` for the Docker page, `gh` or `glab`
  for Open Task, `node` for JavaScript debugging, and for the AI features either `curl.exe` (part of Windows) with
  `ant auth login` or `ANTHROPIC_API_KEY`, or a signed-in `claude`, `codex`, `gemini` or `agy` CLI.
- Optional, in the project's interpreter: `debugpy` for debugging, `rope` for refactorings, `coverage`
  for Run with Coverage (the editor offers to install these three), `pytest` for the Tests window,
  `matplotlib` for the Plots window, `PyMySQL` for MySQL, `yappi` or `pyinstrument` for those profilers,
  `black`, `autopep8` or `yapf` when chosen as the formatter; `ruff` in the venv or on `PATH` for live PEP 8 and similar checks;
  `git` on `PATH` for Git.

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

GitHub Actions runs the same steps on every push to `main` and `dev` and on pull requests
([`.github/workflows/windows.yml`](.github/workflows/windows.yml)), and uploads the packaged editor. Every push to
`main` also publishes a release, `v<version>.<run number>`, with the packaged editor as a zip:
[download the latest release](https://github.com/lightweight-editor/JEditorNative/releases/latest).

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
| `terminal/shell` | Default terminal command, chosen from the detected shells in Settings › Run and Terminal or typed, e.g. `cmd.exe` (default: `pwsh.exe -NoLogo`, else `powershell.exe -NoLogo`) |
| `format/<language id>` | Formatter: empty (automatic), `server`, `ruff`, `black`, `autopep8`, `yapf` or `plugin:<id>` |
| `python/packageManager` | `pip` or `uv`; empty chooses automatically |
| `newProject/environmentTool` | `auto`, `venv`, `uv`, `virtualenv` or `conda`, for New Project and Create .venv |
| `assistant/backend`, `assistant/command/<id>` | The AI Assistant's backend (`api`, `claude`, `codex`, `gemini`, `agy`, `custom`) and an edited command line per tool |
| `docker/engine` | `auto`, `docker` or `podman` |
| `profile/profiler` | The profiler for Run › Profile: cProfile, yappi (wall or CPU clock) or pyinstrument |
| `debug/nodeExecutable` | The Node.js for JavaScript debugging; empty uses `node` from `PATH` outside the project |
| `todo/words`, `todo/caseSensitive` | The words the TODO window looks for |
| `ui/language` | `en`, `zh_TW`, `zh_CN`, `ja` or a plugin's locale; empty follows the system |
| `appearance/*`, `editor/*` | Theme, colour scheme, style, UI scale, fonts, tab limit, auto-save |

Imported or synchronised settings never change a program the editor runs (`lsp/*`, `linter/*`, `vcs/gitExecutable`,
`terminal/shell`, `debug/nodeExecutable`) without asking first.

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
native/app      Application start-up; main.cpp is the standalone executable; McpServer.cpp and ShareServer.cpp build
                the JEditorMcp and JEditorShare helpers, the only programs that link QtNetwork
native/python   The _core CPython extension module (stable ABI, Python 3.11+)
src/jeditor_native   The thin Python launch layer
exe/            Nuitka build, translation string collector
tests/native    Qt Test suites (CTest) · tests/python  pytest suites
docs/           The user guide (GitHub Pages) and reference documents
```

See [architecture.md](architecture.md) for how the parts fit together.

## Documentation site

The user guide in `docs/` is a Jekyll site with the [just-the-docs](https://github.com/just-the-docs/just-the-docs)
theme (pinned to v0.12.0 in `docs/_config.yml`). To publish it, open the repository's **Settings › Pages**, choose
**Deploy from a branch**, then the `main` branch and the `/docs` folder. GitHub builds the site on every push to
that branch. GitHub Pages for a private repository needs a paid plan, and the published site is public.

To preview locally with Ruby installed: `gem install bundler jekyll github-pages`, then
`jekyll serve --source docs` and open `http://127.0.0.1:4000/`.

## License

MIT
