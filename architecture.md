# JEditor Native Architecture

> Short overview for people and agents. Last verified: 2026-12-17, first version.

## 1. Purpose

A lightweight Python IDE in C++ (Qt 6 Widgets) with PyCharm's everyday workflow, built to use a
small fraction of the memory and CPU of JEditor (PySide6). The editor is a CPython extension module;
a thin Python layer starts it, and Nuitka builds the executable from that layer. Code intelligence
comes from external language servers over LSP, so the editor process stays small.

## 2. Layers and directories

| Path | Responsibility |
| --- | --- |
| `native/core/` | QtCore only, no widgets. `LspClient` (JSON-RPC over a child process's stdio), `LspTypes` (parsing of LSP results, applying text edits, path keys), `JsonRpcFraming`, `LanguageServers` (suffix → language id, server candidates, lookup), `Interpreter` (project venv, Python lookup), `ProjectRoot`, `FileIndex` and `TextSearch` (worker threads via QtConcurrent), `FuzzyMatch`, `Settings` (INI keys), `ProcessStats` (memory indicator) |
| `native/syntax/` | Tree-sitter. `DocumentMirror` keeps a plain-text copy of a `QTextDocument` and turns `contentsChange` into real edits; `SyntaxTree` keeps an incremental tree (UTF-16 input); `HighlightQuery` compiles the highlight query and evaluates its predicates; `TreeSitterHighlighter` is the `QSyntaxHighlighter`. The grammar and query table is `grammarFor` / `highlightQueryFor` in `SyntaxTree.cpp` |
| `native/ui/` | Widgets. `CodeEditor` (editing behaviour, gutter, diagnostics), `EditorLsp` (one editor ↔ its server), `LspManager` (one server per language per project, diagnostics store), `MainWindow`, panels (`ProblemsPanel`, `RunPanel`, `SearchPanel`, `LocationsPanel`), `FindBar`, `QuickOpenDialog`, `Theme` |
| `native/app/` | `runApplication()`; `main.cpp` is the standalone executable for development and measurement |
| `native/python/module.cpp` | The `jeditor_native._core` extension module on the stable ABI (3.11+): `run(argv) -> int`, `version() -> str`. Releases the GIL for the event loop |
| `src/jeditor_native/` | The Python launch layer: DLL folder, `QT_PLUGIN_PATH`, the environment's `Scripts` on `PATH`, then `_core.run`. `cmake --install` puts `_core.pyd`, Qt's DLLs and the `qwindows` plugin here |
| `exe/` | `build_nuitka.py` (native build, Nuitka, plugins, `python3.dll`, start-up check) and `launcher.py` |
| `tests/native/`, `tests/python/` | Qt Test suites run by CTest; pytest for the launch layer |
| `cmake/Dependencies.cmake` | Tree-sitter and tree-sitter-python sources, pinned by version and SHA-256 |

Dependencies point downwards: `app` → `ui` → `syntax` → `core`. `core` links only QtCore and
QtConcurrent; `syntax` adds QtGui and Tree-sitter; only `ui` uses QtWidgets. The Python module
depends on `app` only through `Application.h`, which includes no Qt header (Qt's `slots` macro
clashes with `Python.h`).

## 3. Entry points and public interfaces

- `python -m jeditor_native [folder or file]` → `jeditor_native.main()` → `_core.run(sys.argv)`.
- `JEditorNative.exe [folder or file]` (Nuitka) runs the same `main()`.
- `build/native/Release/JEditorNative.exe` calls `runApplication()` directly, without Python.
- Settings: `%APPDATA%\JEditorNative\JEditorNative.ini`, keys in `core/Settings.h`.
- Environment: `JEDITOR_FONT_ENGINE`, `JEDITOR_EXIT_AFTER_MS`, `JEDITOR_SCREENSHOT` (see README).

## 4. Main flows

**Start-up.** On Windows `runApplication` selects the GDI font engine unless told otherwise (with
CJK text on screen, DirectWrite's font fallback costs ~35 MB), applies the palette theme, and
`MainWindow::startWith` opens a folder, a file inside its detected project root, or the last session.
Opening a project resets the language servers, rebuilds the file index on a worker thread, and roots
the lazily created `QFileSystemModel`.

**Typing.** `QTextDocument::contentsChange` → `DocumentMirror` (created before the highlighter, so
its copy is current) → `DocumentChange` with UTF-16 positions and row/column points →
`SyntaxTree` (`ts_tree_edit`, incremental reparse, changed ranges → queued rehighlight of the blocks
whose structure changed) and `EditorLsp` (`didChange`, incremental or full as the server asks).
Formatting-only changes from the highlighter are filtered out by comparing text.

**Language features.** `EditorLsp` sends requests through `LspClient::request(method, params,
context, handler)`; the handler is dropped if `context` (the tab) is gone. Responses are parsed in
`LspTypes`; locations go to `MainWindow::openLocation`, workspace edits to
`MainWindow::applyWorkspaceEdit` (open files through the editor's undo stack, others on disk with
their line endings kept). Diagnostics flow `LspClient` → `LspManager` (keyed by `pathKey`, which is
case-insensitive on Windows) → each `EditorLsp` and the Problems panel.

**Run.** `RunPanel` starts the project's interpreter (`run/interpreter`, the project's venv, then
`python` on PATH) with unbuffered UTF-8 output, one stateful decoder per pipe.

## 5. Extension points

- A language's server: `defaultServerCandidates()` in `core/LanguageServers.cpp`, or the
  `lsp/<language id>` setting.
- A language's highlighting: link its grammar, add a query, and extend `grammarFor` /
  `highlightQueryFor`. Capture names map to `TokenStyle` by longest prefix (`styleForCapture`).
- Colours: `Theme` in `ui/Theme.cpp`.

## 6. Cross-project contracts

Nothing else depends on this repository yet. It relies on:

- Tree-sitter 0.27.3 C API and tree-sitter-python 0.25.0's `queries/highlights.scm` (capture
  names, `#match?` predicates), pinned in `cmake/Dependencies.cmake`.
- Qt 6.10 (Core, Gui, Widgets, Concurrent, Test); `windeployqt` for the runtime.
- CPython's stable ABI from 3.11, and `python3.dll` beside the executable in Nuitka builds.
- Nuitka 4.4 picking up `_core.pyd` and its DLLs through `--include-package=jeditor_native`.
- Any LSP 3.17 server speaking UTF-16 positions over stdio.

JEditor (the PySide6 editor) and PyBreeze are untouched: they keep their own code and releases.
