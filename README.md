# JEditor Native

A lightweight workbench for the Python code that AI writes: review it, debug it and take over. For Windows, Linux and macOS.

It needs about a tenth of the memory of its Python-based predecessor, so it can stay open beside your AI program or be opened
only for a look. When you want to work by hand, it is a Python IDE with PyCharm's default shortcuts, tool windows and
refactorings.

**[User guide](https://lightweight-editor.github.io/JEditorNative/)** ·
[Download](https://github.com/lightweight-editor/JEditorNative/releases/latest) ·
[繁體中文](README/README_zh-TW.md) · [简体中文](README/README_zh-CN.md)

[![The editor completing code, fixing a problem, searching, running tests and debugging](docs/assets/images/intro-en.webp)](https://lightweight-editor.github.io/JEditorNative/assets/video/intro-en.mp4)

*[Watch the whole video](https://lightweight-editor.github.io/JEditorNative/assets/video/intro-en.mp4): 51 seconds, no sound.*

## Download

Get the file for your system from the **[latest release](https://github.com/lightweight-editor/JEditorNative/releases/latest)**.
You need no Python, Qt or compiler.

| System | File | Start |
| --- | --- | --- |
| Windows 10 or 11, x64 | `…-windows-x64.zip` | Unzip and run `JEditorNative.exe` |
| Linux x64 | `…-linux-x64.tar.gz` | Extract and run `JEditorNative/install.sh` |
| Linux ARM64, Raspberry Pi 4 and 5 | `…-linux-arm64.tar.gz` | The same |
| macOS 15 or later, Apple silicon | `…-macos-arm64.zip` | Move the app to Applications. It is not notarised, so allow it once in Privacy & Security. |

The Linux packages need glibc 2.38 or newer, such as Ubuntu 24.04 or Debian 13. [Install](docs/install.md) has the details,
the optional programs and the differences between systems.

## What it does

- **Review with Git**: compare with the last commit side by side, commit or undo parts of a file, changelists, history graph,
  interactive rebase, three-way merge, shelf, worktrees, submodules, GitHub pull requests and GitLab merge requests.
- **Run and debug**: run configurations, including PyCharm's; breakpoints, watches and values in the code; pytest and unittest;
  coverage and profiling. Django, Flask and FastAPI are recognised.
- **Work beside AI programs**: an MCP server lets them read the open project; an assistant and line completion use
  Claude, Codex, Gemini or a model on your computer, and you approve each change that agent mode makes.
- **Edit**: completion, multiple carets, live and postfix templates, folding, split views, a minimap, bookmarks, local history.
- **Understand code**: go to declaration, find usages, call and class hierarchies, diagrams, structural search, live problems.
- **Refactor**: rename, change signature, extract, inline, move, safe delete and more, always with a preview.
- **Tools**: terminal, Python console, Jupyter notebooks with widgets, databases, HTTP requests, Docker and Podman.
- **Work elsewhere**: projects on SSH hosts and in containers, debugging on a Raspberry Pi, MicroPython boards.
- **Collaborate**: edit a file together over the local network.
- **Make it yours**: nine themes, PyCharm colour schemes, any shortcut, four languages, more than 80 plugins.

| Search everything | Debug, with values in the code |
| --- | --- |
| ![Search Everywhere with files, classes and commands](docs/assets/images/search-en.png) | ![The debugger paused at a breakpoint](docs/assets/images/debug-en.png) |
| **Compare and commit** | **Nine themes** |
| ![A file compared with its last commit](docs/assets/images/commit-en.png) | ![The editor in the Feather Light theme](docs/assets/images/light-en.png) |

Coming from PyCharm? The [feature map](docs/pycharm-feature-map.md) says what is the same, what differs and what is missing.

## Why

When AI writes most of the code, you open an editor to look at it, not to type all day, and that should cost very little. The
same Python file open in both editors, 20 seconds after start:

| | Private memory | Working set | CPU time to start |
| --- | --- | --- | --- |
| JEditor, the predecessor in Python (PySide6) | 297 MB | 419 MB | 6.2 s |
| **JEditor Native** | **31 MB** | **72 MB** | **0.9 s** |

*Windows 11, 1920×1080 at 100 %, a file with Chinese comments, started with `python -m jeditor_native`. JEditor Native was measured
in December 2026, JEditor earlier on the same computer. JEditor also starts QtWebEngine, which takes another 223 MB. The figures are for the
editor alone. The language server beside it, ty, takes another 18 MB of private memory; the status bar shows everything together.*

The editor is written in C++ with Qt 6 Widgets. Everything heavy is a separate program that starts when you use it and ends when
you are done: language servers, debuggers, notebook kernels, and these helpers.

| Helper | Used for | Library it keeps out of the editor |
| --- | --- | --- |
| `JEditorDocs` | JSON and Markdown | |
| `JEditorMcp`, `JEditorShare` | The MCP server; editing together | Qt Network |
| `JEditorWidgets`, `JEditorBrowser` | Notebook widgets with JavaScript; the web browser | Qt WebEngine, about 240 MB on disk |
| `JEditorMedia` | Audio and video files | Qt Multimedia and FFmpeg, about 48 MB on disk |

## Documentation

The [user guide](https://lightweight-editor.github.io/JEditorNative/) is also in [`docs/`](docs/index.md).

| | |
| --- | --- |
| Begin | [Install](docs/install.md) · [Your first project](docs/first-project.md) · [The window](docs/interface.md) · [Shortcuts](docs/shortcuts.md) |
| Write code | [Editing](docs/editing.md) · [Navigation and search](docs/navigation.md) · [Code intelligence](docs/code-intelligence.md) |
| Run and share it | [Run, debug and test](docs/run-debug-test.md) · [Git](docs/git.md) |
| Go further | [Tools](docs/tools.md) · [Remote work](docs/remote.md) · [Embedded boards](docs/embedded.md) · [Collaboration and AI](docs/collaboration-ai.md) |
| Look things up | [Customize](docs/customize.md) · [Settings file](docs/settings-file.md) · [Plugin format](docs/plugins.md) · [Troubleshooting](docs/troubleshooting.md) |

## Build from source

On Windows, with Visual Studio 2026, Qt 6.10 and Python 3.11 or newer:

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # where Qt is installed
cmake --preset windows
cmake --build --preset release
cmake --install build --config Release
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native
```

[Build from source](docs/building.md) covers Linux, Raspberry Pi and macOS, installing Qt, the tests and making a package.
[architecture.md](architecture.md) explains how the parts fit together. Changes go to the `dev` branch;
[issues](https://github.com/lightweight-editor/JEditorNative/issues) are welcome.

## License

[MIT](LICENSE)
