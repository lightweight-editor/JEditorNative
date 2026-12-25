# CLAUDE.md - JEditor Native

## Session Start

1. **`PROGRESS.md`** — the direction, then outstanding work only, in Traditional Chinese. Items that need a
   person at a real machine go in 實體驗收, before 待辦. A finished item is deleted and recorded in `docs/updates/`.
2. **`architecture.md`** — layers, flows, extension points, cross-project contracts (§6). Update it in
   the same commit as any change to those.

## Project

A lightweight Python IDE in C++ (Qt 6 Widgets). The editor is the `jeditor_native._core` CPython
extension module; `src/jeditor_native/` is a thin Python launch layer; Nuitka builds the executable
from it (`exe/build_nuitka.py`).

The goal is a lightweight workbench for the person beside an AI coding agent: review what it changed, debug it and
take over. Low memory and CPU are what make that worth opening: measure before and after anything that could change
either (see README §Why). PyCharm parity is paused: keep and fix what exists, add nothing for parity alone. The plan
and its order are in `PROGRESS.md`.

## Build, Test & Verify (Windows)

```powershell
$env:JEDITOR_QT_DIR = "<Qt>\6.10.3\msvc2022_64"
cmake --preset windows; cmake --build --preset release
ctest --preset release                    # C++ (Qt Test); sets QT_QPA_PLATFORM=offscreen itself
cmake --install build --config Release    # _core.pyd + Qt into src/jeditor_native
.venv\Scripts\python.exe -m pytest        # launch layer
.venv\Scripts\ruff.exe check src exe tests native
```

- Visual Studio's CMake is not on PATH by default:
  `C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`.
- Builds must stay free of compiler warnings at `/W4`.
- `test_lsp_integration` talks to a real language server from `.venv\Scripts` and skips without one;
  confirm it did not skip when the LSP code changes.
- The release ships only the `qwindows` platform plugin, so the executable check runs on the real
  platform, never `offscreen`.
- A smoke run (`JEDITOR_EXIT_AFTER_MS`) must end with `QCoreApplication::exit()`, not `quit()`:
  Qt 6's `quit()` closes windows and `closeEvent` would write the user's session.
- Run only the tests related to a change unless asked for the whole suite.

## Design rules

- `core` (QtCore only) → `syntax` (QtGui, Tree-sitter) → `ui` (Widgets) → `app`. Pure logic goes in
  `core` with a Qt Test; widgets stay thin.
- Never block the UI thread: file scans, search and processes run on worker threads or as
  asynchronous `QProcess`es. Language servers are separate processes.
- Every LSP request passes a context object so a closed tab never receives its answer.
- Positions are UTF-16 everywhere (QString, LSP, Tree-sitter input), so no conversion is needed.
- `DocumentMirror` must be created before any `QSyntaxHighlighter` on the same document.
- Do not add Qt modules casually: each one costs memory and ships DLLs. QtNetwork is linked only by the
  separate `JEditorMcp` and `JEditorShare` helpers, QtWebEngine only by `JEditorWidgets` and `JEditorBrowser`, and
  Qt Multimedia only by `JEditorMedia`; the editor process must not load any of them; HTTPS clients use `curl.exe`.
- Functions under 50 lines (hard limit 80); no magic numbers. C++ types in `PascalCase`, functions
  and variables in `camelCase`, data members with a trailing underscore, all inside namespace `je`.
- Comments are bilingual (Traditional Chinese, then English) and explain why, not what.
- Raw string literals that contain `)"` need a custom delimiter (`R"j(...)j"`); a multi-line raw
  string cannot be a macro argument under MSVC.

## Security

- Processes start from argument lists (`QProcess` program + arguments, `QProcess::splitCommand` for
  user settings); never through a shell.
- Files are written through `QSaveFile`. Third-party sources are pinned by version and SHA-256.
- Never echo or store credentials.

## Git

- English, imperative commit messages; one logical change per commit; stage files by path.
- No AI attribution anywhere: no `Co-Authored-By`, no "Generated with", no mention of an AI tool in
  commits, PRs, branch names, code or docs.
- `main` = stable, `dev` = active development. Commit at every finished stage.
