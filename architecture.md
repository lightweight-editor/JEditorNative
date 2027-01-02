# JEditor Native Architecture

> Short overview for people and agents. Last verified: 2026-12-19, after a full review and the tool-choice
> round (settings import confirmation, Podman, MySQL, profilers, environment tools, shells, Node.js choice).

## 1. Purpose

A lightweight workbench in C++ (Qt 6 Widgets) for reviewing, debugging and taking over Python code that AI
agents write. It is built on a Python IDE with PyCharm's everyday workflow and the features of the original
JEditor, at a small fraction of their memory and CPU. The editor is a CPython extension
module; a thin Python layer starts it, and Nuitka builds the executable from that layer. Code
intelligence comes from external language servers over LSP and debugging from debugpy over DAP, so
the editor process stays small. Nothing runs or allocates until the user reaches for it.

## 2. Layers and directories

| Path | Responsibility |
| --- | --- |
| `native/core/` | QtCore only, no widgets, each with a Qt Test. **Protocols:** `McpProtocol`, `McpFiles`, `McpReview`, `McpCodeTools`, `McpDiskRename`, `CodeQueries`, `LspManager`, `LspClient`, `LspTypes`, `LspFeatures` (code actions, signature help, folding ranges), `JsonRpcFraming`, `DapClient`. **Project:** `ProjectRoot`, `FileIndex`, `ProjectWatcher`, `Checkpoints`, `Review`, `ReviewComments`, `LaunchRequest`, `TextSearch`, `TodoScan`, `Interpreter` (venv lookup and activation), `Packages` (pip / uv, `python/packageManager` choice: automatic, pip or uv), `RunConfig` (run configurations, `.env`, PyCharm import), `PytestResults` (JUnit XML), `BreakpointStore`. **Git:** `GitParse` (status, diff hunks, blame, log, stash, side-by-side alignment), `GitRemotes` (remote names and default for push), `GitRepository` (asynchronous runner). **Terminal:** `PtyProcess` (ConPTY on Windows, a POSIX pseudo-terminal elsewhere), `VtScreen` (VT/xterm emulator), `TerminalKeys`, `AnsiText` (SGR for run output). **Editing logic:** `NavigationHistory`, `PathReference` (Copy Reference), `TextIndent`, `TextTransforms`, `TextEncodings`, `JsonFormat`, `Snippets`, `SelectionRanges`, `FuzzyMatch`. **PyCharm parity:** `RopeBridge` (refactorings run by rope in the project's interpreter), `CodeInspection` (ruff and basedpyright reports), `Coverage`, `ProjectLifecycle` (new projects, templates), `LocalHistory`, `GitGraph` (log lanes), `ConsoleInput`, `ProcessList`, `TestRunnerScript` (embedded unittest/doctest runner), `EditorNavigation`, `RecentLocations`, `LspNavigation`, `ReplaceInFiles`, `EditorGuides`, `EditorViewOptions`, `InlayHints`, `ExternalDocs`. **Platform:** `PluginRegistry`, `LanguageRegistry`, `ColorScheme` (built-in, JSON and `.icls`), `JsonTranslator`, `Settings`, `SettingsTransfer` (export allowlist), `DockerContainers`, `MicroPython` (mpremote arguments and parsers), `WorkerPools` (worker pools drained with QApplication), `WorkContexts`, `Deployment`, `Lessons`, `ProcessStats`, `PluginCommands` (format-2 commands, variables, program lookup without a shell), `PluginMarketplace` (index.json from a git repository), `EditorConfig`, `PythonInstaller` (uv / winget / python.org with pinned SHA-256) |
| `native/syntax/` | Tree-sitter and highlighting. `DocumentMirror` turns `contentsChange` into real edits; `SyntaxTree` keeps an incremental tree (UTF-16 input); `HighlightQuery` + `TreeSitterHighlighter` colour Python; `RuleHighlighter` colours plugin languages from regex rules; `SyntaxOutline` (definitions, folds), `PythonEndpoints` (HTTP routes), `PythonDiagram` (class diagrams) and `SyntaxSelection` (Extend Selection) walk the tree; `PythonIntentions*` (39 of PyCharm's intentions, surround, unwrap, postfix templates), `PythonEditing`, `PythonClassInfo`, `PythonScopes` and `SyntaxNavigation` are the Python transformations and queries behind Alt+Enter, Generate, breadcrumbs, sticky lines and Move Statement |
| `native/plugins/` | The built-in language definitions, embedded with `plugins.qrc` |
| `native/i18n/` | Built-in interface translations (`zh_TW`, `zh_CN`, `ja`) as JSON tables, embedded with `i18n.qrc` |
| `native/ui/` | Widgets. `CodeEditor` (editing, gutter: line numbers, folds, breakpoints, bookmarks, Git marks, blame) with helpers `FoldingController`, `MultiCursor`, `SnippetController`, `MacroRecorder`, `UsageHighlighter`, `TextActions`; `EditorLsp` (one editor ↔ its server); `MainWindow`, split by area into `MainWindow*.cpp` (Navigation, Navigate, Project, ProjectLifecycle, Run, Debug, Code, Edit, Tests, Tools, Refactor, Intentions, View, Extras); `LinterLsp` (ruff beside the primary server), `RefactorIntegration`, `NavigationActions`, `EditorSplit`, `Breadcrumbs`, `StickyLines`, `Minimap`, `InlayHintsController`, `RunGutter`, `WelcomePage`, `NewProjectDialog`, `GitLogPanel`, `CoveragePanel`, `HierarchyPanel`, `BookmarksPanel`, `EndpointsPanel`, `DiagramPanel`, `DockerPanel`, `DeploymentQueue`, `LearnPanel`, `SettingsTransferDialog`; tool windows (`ProjectView`, `CommitPanel`, `StructurePanel`, `RunPanel`, `DebugPanel`, `TerminalPanel`, `TestsPanel`, `TodoPanel`, `PlotsPanel`, `ProblemsPanel`, `SearchPanel`, `LocationsPanel`); `MarkdownPane`; dialogs (`SettingsDialog` with `SettingsPage`s, `RunConfigDialog`, `BreakpointDialog`, `DiffView`, `QuickOpenDialog`); main window frame (`ToolWindows`, `ToolDock`, `MainMenuBar`, `EmptyEditor`, `TabPageRow`); appearance (`Theme`/`ThemeManager`, `AdaptiveStyle`, `FlatPainter`, `Icons`, `WindowChrome`, `UiMetrics`, `AppearanceMenu`) |
| `native/app/` | The `JEditorMcp` helper and its standalone and relay modes. `runApplication()`: UI scale, theme, translations, the window and the application-wide `InputMethodCaret` (keeps the caret visible in every text field after an input method commits); `main.cpp` is the standalone executable for development and measurement |
| `native/python/module.cpp` | The `jeditor_native._core` extension module on the stable ABI (3.11+): `run(argv) -> int`, `version() -> str`. Releases the GIL for the event loop |
| `src/jeditor_native/` | The Python launch layer: DLL folder, `QT_PLUGIN_PATH`, the environment's `Scripts` on `PATH`, then `_core.run`. `cmake --install` puts `_core.pyd`, Qt's DLLs and the `qwindows` and `qmodernwindowsstyle` plugins here |
| `Promo/` | Open `index.html` directly to search the tours and command guide or preview the three Facebook posts. The MP4 files are ignored by Git and stay on the author's computer beside their covers; without them the page shows the text, covers and captions. Optional `lang`, `film` and `t` parameters select a known language, film and exact scene start (`mm:ss`). Playback starts paused. Switching films leaves the URL unchanged. One video element plays the selected file. The tour and command guide keep separate positions and queries in page memory. Previous and Next use the current search results and preserve the video's play state. Replay starts the current scene again. Changing the interface language changes the tour file. The command film stays in Traditional Chinese, with names searchable in all three languages. `exe/promo_catalog.py` checks the timelines and turns the Markdown tables and posts into `Player/catalog.js` and four SRT files. Run it with `--check` to detect stale outputs. The short clips have separate captions. No editor runtime dependency. |
| `docs/` | Jekyll renders the English and Traditional Chinese guides with Just the Docs. The theme loads Lunr. `_includes/head_custom.html` loads `assets/js/search-zh.js` to segment Chinese text with `Intl.Segmenter` in both the index and the query, retaining original offsets for highlights. Browsers without the API keep the theme defaults. |
| `tests/browser/` | Optional Playwright checks use Microsoft Edge on Windows and Chrome elsewhere. Set `JEDITOR_TEST_BROWSER` to `chrome` or `msedge` to select a channel. Run `python tests/browser/test_promo_player.py` with H.264 support for offline playback. For [guide search](docs/building.md#this-guide), set `JEDITOR_TEST_GUIDE_URL` to the served site root and run `python tests/browser/test_guide_search.py`. |
| `exe/` | `build_nuitka.py` (native build, Nuitka, plugins, `python3.dll`, dependency check, start-up check of the editor and its helpers with a throw-away settings folder), `build_release.py` (Windows: runs the steps of `windows.yml` locally, from lint to the memory and review checks, then zips `dist/launcher.dist` under the release's file name; it never tags or publishes), `check_memory.py` (runs `memory_check.perf` in the packaged editor and fails above the platform's memory budget), `agent_rehearsal.py` (creates three local worktrees and a handoff with three pytest orders per assignee. Each review exercise uses one local repository. `--shipping` reproduces the skipped test from the tour. `--lost-test` replaces a boundary test with a new receipt test in a separate file, as in the Facebook Story. `test_agent_rehearsal` checks the handoff readers, both review hints, selective restore and undo. Its `--check` mode compares registrations, original HEAD, assignment scopes and both pairs against the local `handoffs/exercise.json` record with optional Git locks disabled. `--json` returns `jeditor-rehearsal-check/1` with per-role changes and issue codes), `launcher.py`, `i18n_strings.py` (collects `tr()` strings into the tables) |
| `tests/native/`, `tests/python/` | Qt Test suites run by CTest (integration tests drive real basedpyright, debugpy, pytest and git); pytest for the launch layer |
| `cmake/Dependencies.cmake` | Tree-sitter, tree-sitter-python and libyaml sources, pinned by version and SHA-256 |

Dependencies point downwards: `app` → `ui` → `syntax` → `core`. `core` uses QtCore and
QtConcurrent plus the static YAML reader for imports. `syntax` adds QtGui and Tree-sitter. Only `ui` uses QtWidgets. No QtNetwork, QML or
WebEngine. The Python module depends on `app` only through `Application.h`, which includes no Qt
header (Qt's `slots` macro clashes with `Python.h`).

## 3. Entry points and public interfaces

- `python -m jeditor_native [--review] [folder | file[:line]]` → `jeditor_native.main()` → `_core.run(sys.argv)`.
- `JEditorNative.exe` with the same arguments (Nuitka, the only release package) runs the same `main()`.
- `build/native/Release/JEditorNative.exe` calls `runApplication()` directly, without Python.
- The native entry point uses Qt's platform arguments. The Python extension supplies UTF-8 explicitly. After
  `QApplication` removes its own switches, the remaining Python arguments are decoded as UTF-8 so the project
  path and the MCP project registration match even on Windows with a legacy code page.
- `python -m pytest tests/python/test_agent_mcp.py` launches the installed Windows module and two independent
  `JEditorMcp --stdio` processes. Set `JEDITOR_TEST_EDITOR` to the executable in an extracted distribution to test
  the editor and helper from that directory together. The temporary project, settings and agent folders are isolated.
  The test checks relocated lines, reply persistence, conflict handling, round IDs, receipt cleanup and EOF.
- Settings: `%APPDATA%\JEditorNative\JEditorNative.ini`, or `$JEDITOR_CONFIG_DIR\JEditorNative.ini`.
  Keys are in `core/Settings.h` and next to the pages that edit them; per-project values live in a
  `project-<hash>` group (`projectGroup` / `projectKey`). User plugins, colour schemes and
  `snippets.json` sit beside the settings file.
- Environment: `JEDITOR_CONFIG_DIR`, `JEDITOR_FONT_ENGINE`, `JEDITOR_EXIT_AFTER_MS`,
  `JEDITOR_SCREENSHOT`, `JEDITOR_DUMP_ACTIONS`, `JEDITOR_PERF_SCRIPT` with `JEDITOR_PERF_REPORT` (see `docs/settings-file.md`).

## 4. Main flows

**Start-up.** `runApplication` applies the UI scale (`QT_SCALE_FACTOR`), selects the GDI font engine
on Windows unless told otherwise, and once `QApplication` exists pins its library paths and restores those
variables and the launcher's `QT_PLUGIN_PATH` (`EnvironmentOverrides`; the launcher records them in
`JEDITOR_LAUNCHER_OVERRIDES` and `JEDITOR_ORIGINAL_<name>`), so run configurations, terminals, plugins and every
other child process inherit the user's own environment, not the editor's Qt settings. It then scans plugin manifests, registers plugin colour schemes, restores
theme/scheme/style/fonts (`ThemeManager`), installs the interface translation (built-in table, then
plugin tables for the same locale), and `MainWindow::startWith` opens a folder, a file inside its
project root, or the last session. Opening a project saves the previous project's session, resets
the language servers, rebuilds the file index on a worker thread, roots the project tree, loads run
configurations (importing PyCharm's from `.idea` the first time) and breakpoints/bookmarks, and
reopens the project's files with their caret, scroll and folds.

On Windows, **Settings › General** uses `ui/ExplorerMenu` to register the running `JEditorNative.exe` under
`HKCU\Software\Classes\*\shell\JEditorNative`. File Explorer passes one quoted file path to the same startup flow.
The checkbox reads the registered command. Only the copy that owns it can remove it.
The same page uses `ui/FileAssociations` to list the editor under Windows' "Open with" and Default apps. It writes the ProgID
`JEditorNative.File`, `HKCU\Software\JEditorNative\Capabilities` with its entry in `RegisteredApplications`, and an
`OpenWithProgids` value for each extension from `openableExtensions` (enabled language plugins plus plain text, without batch
files). It never writes a default: Windows accepts only the user's own choice, so a button opens
`ms-settings:defaultapps`. A type without a default can still resolve to the editor.
This is on by default: three seconds after a start, `ui/OpenWithDefault` registers on a worker thread, brings the list up to date
with the language plugins and posts a notification the first time. It does nothing when `windows/openWith` is false (the user turned
it off), when another copy that still exists owns the registration, when `JEDITOR_CONFIG_DIR` is set, or in an unattended run.
The optional Windows 11 test MSIX in `native/explorer` registers an `IExplorerCommand` for files.
Windows hosts the COM DLL in a surrogate process. It checks the same per-user registration and passes
one file path directly to the editor. Windows builds use the `explorer_msix` target before packaging.
`build_nuitka.py` validates the MSIX and stages it alongside the install and removal scripts in
`launcher.dist/Explorer`. Both the local release ZIP and Windows CI take that folder as-is.
When the user enables the command and applies settings on Windows 11, `ui/ExplorerExtension` checks the
current account's package family on a worker. If absent it requests elevation for the bundled MSIX, then
verifies registration. The application owns the operation so closing the settings dialog does not cancel it.
Declining elevation leaves the classic command available. Clearing the option removes the per-user verb,
which hides the packaged command too. The MSIX remains installed for reuse.

**Typing.** `QTextDocument::contentsChange` → `DocumentMirror` (created before the highlighter) →
`DocumentChange` with UTF-16 positions → `SyntaxTree` (incremental reparse, changed ranges →
rehighlight) and `EditorLsp` (`didChange`). Breakpoints and bookmarks shift with the edit; folds,
Structure and usage highlights recompute on debounce timers; Git marks diff the editor text against
the HEAD version in memory. The mirror maintains a text revision distinct from Qt formatting
revisions. A worker can reject a stale document without reacting to syntax colouring.

**Completion imports.** `parseCompletions` keeps an item's `additionalTextEdits` and where the name comes from
(`labelDetails`). `EditorCompletion` applies the name and its import as one edit block, back to front, so one undo
removes both. A server that gives the edits only through `completionItem/resolve` is asked after the choice; the reply is
applied only while the text revision is unchanged. An item whose edits are invalid or overlap the name is not applied in part.

**Worker shutdown.** `WorkerPools` gives all threads one two-second deadline when the application exits. Pools
discard queued work by default. The serial checkpoint pool uses `PendingWork::Finish` so the tasks queued by
`CheckpointQueue::keep` can still write. Closing the window cancels ordinary checkpoint jobs through their project token.
The deadline bounds the wait even for a stalled worker.

**Crash recovery.** `RecoveryController` copies an editor's unsaved text four seconds after the last edit into
`<config>/recovery/<session>/`, one JSON file per document, through a single-thread pool (`core/CrashRecovery`). The folder
and its lock file appear with the first copy and go away when the window closes normally. At start-up, folders whose lock
belongs to no running process are moved to `recovery/pending` and offered for restoring; restored text replaces the
document as one undoable edit and stays unsaved. `core/CrashReport` writes a stack and, on Windows, a minidump to
`<config>/crashes`. Its handlers allocate nothing, use fixed buffers filled at start-up and write from a separate thread, so
they also work after a stack overflow. Qt ends a `qFatal` on Windows with `__fastfail`, which skips every handler, so that
report is written from the message handler. Nothing is uploaded.

**Update check.** A release build has a four-part version: CMake appends `JEDITOR_BUILD_NUMBER`, which only a release run
sets. `UpdateChecker` then asks the GitHub releases API through the system `curl` once a day, 15 seconds after start, and
posts a notification with the download page (`core/UpdateCheck` parses the answer and accepts only links to this
repository). Builds without the number never look by themselves.

**Semantic colours.** `SemanticHighlighter` is the base of both highlighters. A line is first styled from syntax, then
`SemanticTokenMap` replaces the names that syntax has to guess (a parameter, a class, a constant). `SemanticColors` asks for
`textDocument/semanticTokens` 300 ms after typing pauses, for the visible lines only above 5,000 lines, and drops an answer for
an older text revision. The map moves with every `DocumentMirror::changed`, before Qt colours the edited lines, so names keep
their colour until the next answer. Only lines whose tokens differ are coloured again, in batches.

**Changes made elsewhere.** `ProjectWatcher` collects which paths moved in the project's folders: `ReadDirectoryChangesW` for each
root on Windows, inotify on Linux, nothing on macOS. Excluded and skipped folders never count (`folderRole`), however busy they are.
After half a second of quiet, or three seconds of activity, `FileIndex::detectChanges` takes those paths and `updateProjectFiles`
looks only at them on a worker, with the same result as a full scan. Everything is compared (time and size, eight bytes per file)
only when paths were missed, when nothing watches, or ten minutes after the last time when the window becomes active. Such a scan
that nobody waits for is followed by a rest of 20 times its cost, so a project of any size uses at most 5% of one core; `git status`
after changes made elsewhere rests the same way (`GitRepository::scheduleQuietRefresh`). The list stays usable meanwhile. A
difference updates it and emits `externalChanges`; `LspManager` passes that on as `workspace/didChangeWatchedFiles` to the servers
that registered for it, without which they keep using the old content of files that are not open. A caller that needs fresh answers
passes `detectChanges` a callback and is never made to wait for a rest.

**Whole-project problems.** Check Whole Project in the Problems window (`problems/wholeProject`, off by default) sets the Python
server's `diagnosticMode` to `workspace`. basedpyright then publishes every file. For a server with `workspaceDiagnostics`,
such as ty, `core/WorkspaceDiagnostics` keeps one `workspace/diagnostic` request open and takes partial results as they come;
the server answers only after a change. These results are stored apart from the published ones and ignored while a file is open.

**Structure outline.** `OutlineRequest` (`ui/EditorOutline`) keeps only the latest request per panel.
It takes the server's symbols, or walks a copy of the syntax tree on a worker. That worker also
builds the parent/child table and a line-sorted index. The result is published only if the editor,
path, language, text revision and server session are unchanged. `StructurePanel` shows it through
a lazy `QAbstractItemModel`, so the view reads only visible rows. It expands everything up to 2,000
symbols, releases the outline when hidden and ignores clicks until a refresh finishes after an edit.
Caret following uses a binary search, as does the enclosing-scope chain for breadcrumbs and sticky lines.

**Endpoints.** The panel is created on first use and scans only while visible, on refresh, after a
save or when the index is rebuilt. A worker reads unsaved buffers before disk files. It passes each
Python file containing a decorator or the name of a framework to `readRoutes` (`syntax/PythonRouteFacts`),
which walks one Tree-sitter tree and returns the file's routers, routes, mounts and imported names.
`scanEndpoints` (`syntax/PythonEndpoints`) then resolves the imports among the project's files and joins
the prefixes of `include()`, `include_router`, `register_blueprint` and `mount`. Mounts made by tests are
ignored for routers outside the tests. The project is never imported. Only plain string literals
count as paths, so f-strings, bytes and concatenations are skipped. Without a known `Flask`,
`Blueprint`, `FastAPI` or `APIRouter` object, a decorator path must start with a slash.

**Settings export.** `core/SettingsTransfer` classifies settings keys and user files with an allowlist.
Keys outside it, such as window state, projects, database sources and run interpreters, are never read
into an export or written by an import. An import is validated as a whole: format, version, categories,
key and file names, value types and sizes. Workers read the export and write live templates and color
schemes through QSaveFile. The GUI then replaces the chosen categories' keys. `core/SettingsRepository`
writes the same export into a user-cloned Git repository on a worker, commits only when it changed and
pushes; a pull is fast-forward only. `GIT_TERMINAL_PROMPT=0` keeps git from waiting on a terminal.
Keys that name a program the editor runs (`isExecutableSettingKey`: `lsp/*`, `linter/*`,
`vcs/gitExecutable`, `terminal/shell`, `debug/nodeExecutable`; any new program key must be added there)
are never applied silently: `executableSettingChanges` lists the added or changed ones and
`SettingsTransferDialog` asks, defaulting to keeping the current programs, before import, pull or
automatic sync applies them. Declined keys are passed as `kept`; automatic sync remembers the declined
state (`settingsRepository/kept`) so it does not push it back or ask again, and when the app is in the
background it waits for activation instead of applying.

**Project index.** On a worker, `indexPythonProject` reads a `PythonSourceRequest` with the project
layout, file paths and unsaved buffers. It uses Tree-sitter to find classes, imports and route handlers
without executing Python. `buildProjectDiagram` and `matchingEndpoints` in `core/ProjectViews` let
callers filter the same snapshot and keep navigation points for the results. The existing Endpoints
and Diagram panels still use their own scanners.

**Class diagrams.** `pythonClassDiagram` (`syntax/PythonDiagram`) reads the classes of one file or
folder on a worker. Unsaved buffers take precedence over disk files. Bases match by their last dotted
name, preferring the same file. `diagramLayers` places parents above children with longest-path layering,
then orders each layer by the mean position of its parents. `DiagramCanvas` sizes boxes from font metrics.
Edges spanning several layers pass through narrow waypoint slots, so they never run behind a box.
PNG export renders on the GUI thread and encodes on a worker. The database console's Diagram runs a
read-only schema query (SQLite pragmas or PostgreSQL `information_schema`) through the bridge and
converts it with `databaseDiagram` into the same canvas, with foreign keys as reference arrows. `pythonModuleDiagram` draws imports
between the modules of one folder, matched by file name. The edges are dashed with open arrowheads,
and an arrow that points down in a cycle is shifted aside so the two directions stay apart.

**Docker services.** The Services window creates its Docker page on first open. `trustedClient`
(`core/RemoteJobs`) finds `docker` or `podman` (setting `docker/engine`: auto, docker or podman) on a
worker, accepting only absolute PATH entries outside the project. The parser reads docker's one-object-per-
line `{{json .}}` output and podman's JSON arrays with their own field names.
Every call is an asynchronous `QProcess` with a timeout and an output limit (4 MiB for the list, 1 MiB
for logs and actions), and only one runs at a time. `core/DockerContainers` rejects the whole
`docker ps` output if any line is unexpected. It builds action arguments only from container IDs of 12
to 64 lower-case hexadecimal characters, so an ID can never pass as an option. Compose actions use
`docker compose -p` with a validated project name from the container labels, and removal takes a full
`sha256:` image ID, a validated volume name or a hexadecimal network ID after a non-modal confirmation. `DockerRunner` owns the single process for both tabs. Compose Up and Down find the project root's
Compose file on a worker and pass it to `docker compose -f` as an absolute path; up may run for 10
minutes and its output replaces the log pane.

**Issues.** `ui/IssueBrowser` lists and reads issues through `gh`, `glab` or, for Jira and YouTrack, `curl`; `core/IssueTasks` builds the
arguments and parses the answers. Opening a task switches the context. Starting on an issue passes a `WorktreeStart` (branch, prompt) to
`GitWorktreesDialog::newWorktree`, where the user sees the text before an agent gets it; it goes through `textFromOthers` first.

**Project tasks.** Tools › Tasks & Contexts › Tasks and Time Tracking creates one `TasksPanel` per window on demand.
`TaskTracker` serializes project changes and timer checkpoints on a shared worker. `ProjectTasks` keeps each
project's tasks, optional relative file positions and time entries in `tasks/<project group>.json` under the settings
directory. The manual timer is separate from the foreground time recorded for named contexts.

**Contexts.** Tools › Tasks & Contexts stores up to 50 named contexts per project in its settings group
(`core/WorkContexts`). Each holds up to 200 open files with caret, scroll and fold state and the current
file. Loading or clearing a context closes only tabs outside it that have no unsaved changes, so a
modified buffer is never discarded. The active context gains foreground time, flushed when the app
loses focus, the context changes or the window closes, at most 8 hours per update. Open Task finds `gh`
and `glab` with `trustedClient` and runs their issue list in the project folder, trying `glab` when `gh`
fails; sign-in stays with the CLI. Choosing an
issue saves the open files into the current task and switches to that issue's context. A configured Jira
or YouTrack server is queried through `curl.exe` instead: the URL and Jira email are settings, the token
comes from `JIRA_API_TOKEN`, `YOUTRACK_TOKEN` or a prompt kept in memory, and reaches curl only through
the child environment (`--expand-user` or `--expand-header`).

**Deployment.** Tools › Deployment reuses the remote helper's upload request. `planDeployment`
(`core/Deployment`) compares size and modification time with the per-host record on a worker. It skips
paths the remote side refuses, links and files over 4 MiB. `DeploymentQueue` uploads one file at a time,
can be cancelled from the task list and records only successful uploads. A batch upload asks for
confirmation. Upload on save starts only after the user enables it and a host is chosen. Hosts of kind SFTP, FTP
and FTPS need no Python (`RemoteHost::uploadOnly()`): `deploymentHosts()` lists them, `remoteHosts()` leaves them out,
and `core/PlainUploads` sends the file with `sftp` in batch mode or with curl. FTPS never falls back to plain FTP. The
FTP password is asked for each upload (`askUploadPassword`), reaches curl on standard input, and is never stored.

**Learn IDE Features.** `core/Lessons` defines lessons whose steps name the default shortcut of an
action, so a custom keymap or another UI language does not break them. `LearnPanel` watches the window's
actions and advances when the step's action runs from a key, a menu or Find Action. A test checks that
every step's shortcut is bound in a real window.

**Code With Me.** Tools › Code With Me shares the current tab through `JEditorShare.exe`, a second helper
that links QtNetwork, so the editor process still does not load it. The host's helper listens on every
interface and reports the LAN addresses; the invitation `jeshare:<host>:<port>:<secret>` carries a random
32-byte secret. Each connection exchanges random salts, derives its key with HMAC-SHA256 and seals every
frame with AES-256-GCM from Windows CNG, with a per-direction counter as nonce (`core/SecureChannel`), so a
wrong secret, replay or tampering drops the link before any text is sent. The host keeps the ordered
history (`SharedHostDocument`) and rebases each guest batch over what came after its base revision; a guest
keeps one unacknowledged batch and queues the rest (`SharedClientDocument`), and both sides check a shadow
copy against the editor after every remote edit (`core/SharedText`, `ui/ShareSession`). A guest saves the
snapshot under the configuration folder's `shared/` and opens it as an ordinary file. Remote edits enter the
local undo stack.

**Remote development.** Tools › Remote Development › Open Remote Project asks for an SSH destination and
a remote folder, then mirrors the folder under the configuration folder's `remote/<id>/` and opens the
mirror as an ordinary project. Its Remote Interpreters profile makes Remote Hosts, Deployment and remote
runs work, and automatic upload on save is turned on. `RemoteBridge.py` gains `tree` (every regular file
without hidden entries, links or generated folders, at most 5000) and `fetch` (up to 200 files and 16 MiB
per connection, a hash per file). `core/RemoteMirror` keeps a manifest of each file's remote size and time
and its content hash at the last sync, so a file changed locally is never overwritten or deleted; it is
reported instead. For the Python language server the bridge's `lsp` action runs basedpyright, pyright or
pylsp on the host (the project's `.venv` first) and rewrites file URIs, paths and WorkspaceEdit keys
between the mirror and the remote folder, leaving document text alone; `LspManager` takes that command
for remote projects. The embedded bridge is zlib-compressed to stay inside the Windows command-line
limit. Open Remote Terminal runs an interactive `ssh -t`, which is also where a new host key is accepted.

**Runs in a remote project.** A `RunCommand` may carry a `RemoteHost`; everything above it (configurations, Tests,
coverage, debugging) builds the same command as for a local project. `MainWindow::prepareCommand` first uploads what the
host lacks (`planRemoteRun`: files that differ from both the last synchronisation and the last upload), then
`prepareRemote` builds the command with the host's Python and no variables of this computer. `core/RemoteRun` translates
it: project paths become remote ones and the run's temporary folder becomes `/tmp/jeditor-<token>`. The bridge's `exec`
action reads arguments, environment and files from stdin, never from the command line, starts the program in its own
session and forwards the rest of stdin; end of file on stdin means the editor is gone, and it stops the whole process group.
`ConsoleProcess` then fetches reports with `collect`, which also deletes the folder. `localOutputPath` maps paths in
output, JUnit and coverage reports back. Debugging sends the same specification to `debug`; `clientOS` tells debugpy to
compare Windows paths. Web servers get an `ssh -L` for their port on 127.0.0.1. Profiling and plots stay local.

**Dev Containers.** `core/DevContainer` reads `devcontainer.json` (JSON with comments, variables substituted) and builds the
engine's argument lists. `ui/DevContainerSession` finds the file, shows `devContainerSummary` for confirmation, creates or
starts the container with the steps' output in the Run window, checks that the container sees this very project (it reads
`devcontainer.json` back), runs the lifecycle commands and probes Python. It then hands out a Docker `RemoteHost` with
`shared` set, which `MainWindow::remoteProjectHost` returns, so runs, tests, coverage, debugging and the language server take
the remote project's path without the upload. Two labels find the container again and tell whether its configuration changed;
only containers with this project's label are ever removed. Compose gets an extra file with these settings from the
configuration folder and a project name that contains the project's id, and Features go through the official `devcontainer`
command. The values of `containerEnv`, `remoteEnv` and build arguments reach the engine through its own environment
(`passContainerVariables`), not a command line, and `RunOptions::hidden` masks them in the Run window. The host is kept in
memory only. `initializeCommand` is shown and not run.

**MCP server.** `JEditorMcp` runs a `QCoreApplication` and links QtNetwork. The `JEDITOR_MCP_ONLY` build
uses Qt Core, Concurrent and Network, plus Qt Test when tests are enabled. Both modes share the tool catalogue,
JSON-RPC dispatch and permissions in `core/McpProtocol`, file queries in `core/McpFiles`, and review replies in
`core/McpReview`. The editor supplies live buffers and review state. The standalone server reads files and the
latest saved review round from disk.

**Workflow sharing.** Both transports dispatch `get_workflow_step` and `report_workflow_progress` to
`core/McpWorkflow` at the read level. Only `ui/WorkflowShareDialog` can publish a selection of goal and
criterion text from a pinned step. A worker writes the selection and latest reports under
`<config>/workflow-shares/` for one exact project. A single byte of shared memory keyed by the settings
path, immutable selection and fresh ID keeps a pending grant private and lets the dialog revoke it immediately.
Readers check the project permission, owner process and expiry. Writers also check the step, version,
attempt and per-item revision under a file lock before replacing the file atomically. An identical retry
returns the same receipt. No report enters the workflow run, review comments, tests or acceptance state.

**Standalone session.** `JEditorMcp --headless [--stdio] [--project FOLDER] [--access LEVEL] [--http PORT]`
serves exactly the selected folder or the working directory. It creates no window, editor registration or named pipe.
`app/HeadlessMcp` owns the active file and line, pending calls and a project-only `CheckpointQueue`. Path resolution
checks each component for links and Windows junctions. Git discovery stops at the selected folder's parent, so a
subdirectory gets its own reviews. `--access` defaults to `read`. Each call is also bounded by the current saved
project permission, when present. The session never saves a permission.

One reader thread passes newline-delimited JSON to the event loop with backpressure. Requests are limited to
1 MiB, 32 outstanding tool calls and 60 seconds per call. The optional loopback HTTP endpoint shares the same
session. Its bearer token comes from `JEDITOR_MCP_TOKEN`, which is removed from the environment before starting
project processes. Cancellation uses the transport and request ID. It drops the pending answer and signals
workers to stop. Running tests and debug sessions have their own explicit stop commands. EOF closes the listener,
stops those runs and allows pending replies to drain before exit.

`app/HeadlessCode` creates its file index and language servers on demand. `core/McpDiskRename` verifies paths,
versions, source text and every occurrence before writing, with a 64 MiB budget for original and replacement
bytes. Each write checks permission and the current disk digest. On failure, rollback only restores files whose
contents still match what this call wrote. The result names files it could not restore.

`app/HeadlessRun` loads project breakpoints and local run configurations, keeps up to eight test runs and owns
one debug session. It shares command preparation, failure reporting and debugger controls with the editor through
`jeditor_run` (`ui/RunJobs`, `DebugSession`, `DebugTargets`, `SharedDebug` and `McpRunTools`). This library only
depends on `jeditor_core`. The toolbar lives separately in `ui/SharedDebugBar`. Remote launches, unsaved buffers
and debugger handoff belong to an editor window.

**Editor connection.** The relay has two ends (`app/McpServer`, `app/McpRelay`). A client starts
`JEditorMcp --stdio [--project FOLDER] [--start-editor]`. That end listens on a randomly named pipe for the current user only
(a Unix socket elsewhere), finds the window of its folder through `<config>/instances/` and passes the pipe's name in the
request. The window's `McpBridge` starts the second end, which connects to the pipe and ends by itself once no client is left.
That end confirms each pipe with `{"joined": pipe}`. If it ended before it confirmed one, the bridge asks a new helper to join, because a client may
come just as the helper leaves.
`McpRelay` and the HTTP handler each own their accepted sockets directly. This lets Qt disconnect the callbacks
before destroying the sockets when standard input closes, even with an editor connected or a reply outstanding.
A path in another worktree below an open project never reaches that project's window. `initialize`, `ping` and `tools/list` are
answered in the helper (`core/McpProtocol`); a tool call goes to the editor as a JSON line on stdout and the result returns on
stdin within 60 seconds. HTTP is optional: 127.0.0.1 only, MCP Streamable HTTP with JSON responses (protocol 2024-11-05 to
2025-11-25), a bearer token made per session and kept in memory, no non-local Origins, bodies up to 1 MiB (`core/HttpMessage`),
and a free port when the chosen one is taken.

`core/McpCodeTools` uses `core/CodeQueries` and `core/LspManager` in both modes. Servers can report no problems
for a file that was never opened, so `CodeQueries` first runs
`FileIndex::detectChanges`, then opens a file without a tab for the length of the question (`LspClient::lend` and `giveBack`; a
tab that opens the same file meanwhile takes over). It pulls diagnostics where the server supports that, and otherwise sends the
text again and waits for the result of that version. A timeout or a stopped server is reported as an incomplete answer.

`MainWindowMcpTests` runs tests through `prepareCommand` like the user's own runs, but never saves files, opens a dialog or brings
a window forward. `TestsPanel::announce` numbers a run before its command is ready, because an upload can take longer than one
call may; `run` or `abandon` settles that number, and `get_test_results` may wait up to 45 seconds for it.

`ui/SharedDebug` decides who controls the one `DebugSession`: the client that announced it with `begin`, until the user takes over.
Every command a client sends asks `refusal()` first, while `describe()` always works. Anything the user does by hand goes through
`MainWindow::debugByHand()`, which takes control back. A client reads other frames with `inspectFrame`, so the frame the user
selected never moves. By default MCP stops scripts on uncaught exceptions. Test configurations also stop when an exception
leaves user code because the runner can catch the failure.

**Portable workflows.** `core/WorkflowDefinition` describes a checklist with explicit dependencies. A step
represents a manual decision, a role with a scope and criteria, or a request for a local check. A check names
a slot, never a program. Only the selected project can supply the recipient, command and evidence.
The [v1 format](plans/agent-workflows/format.md) keeps these bindings out of exported definitions.
`core/WorkflowFormat` validates strict JSON and a single restricted YAML document. The JSONPath reader
and libyaml events retain duplicate keys and line numbers until validation. Only validated definitions
have a canonical SHA-256 digest. Project path checks use the handoff rules on a worker, including for
new paths beneath existing directories. `WorkflowSensitive` detects common credential patterns before sharing.
`core/WorkflowSources` and `WorkflowLists` read selected text into position-aware candidates.
When reading project instructions or `SKILL.md`, `WorkflowSources` treats a tools section and all its
subsections as reference material. A heading at the same or a higher level ends the section.
Indented examples cannot change the current section or start a fenced block. Ordinary Markdown
checklists still allow manual steps under a tools heading.
`WorkflowImport` applies explicit selections and ID mappings to a copy. Static CI job dependencies can
become prerequisites. Other CI settings require review. Commands, instructions and JUnit reports never
start processes. Local source notes contain digests, line numbers and advisory counts only.

`core/WorkflowLibrary` stores immutable definitions by ID and digest under the settings folder. A
separate index points at the current and imported versions. Changing this pointer requires the
revision that the user saw. `WorkflowMerge` matches steps, inputs and criteria by ID, compares display
order separately and validates the entire merged graph. A chosen team folder is read on demand.
Import references are local sidecars with source digests, line numbers and report counts. They do
not change the portable version or provide evidence for a run.

`core/WorkflowRun` orders steps by their prerequisites and keeps each attempt under a unique id.
The caller saves the pending attempt before an external action and records the observed outcome once.
Only live proof for the same attempt and saved tree can satisfy a step. A newer prerequisite invalidates
dependent confirmations. Baseline trials may precede their dependencies but cannot complete the check.
`WorkflowRunFile` leases one run per writer under the project's settings key. It compares the previous
bytes before atomic replacement. A second window can inspect a run without taking the lease. Run files record
the starting tree, the tree for each attempt and the accepted tree. They contain no input values,
goals, command lines or test output.
`WorkflowSession` orders file operations on one worker. A pending entry authorizes a single live
callback. A duplicate report leaves the file unchanged. Contradictory live reports for the same
current attempt invalidate its result. Reopening the same file grants no callback. If saving an
observed result fails, the session
retains it for a save retry and refuses new actions.

`core/WorkflowAssignments` expands input values once in goals and criteria and checks the resulting
text for likely credentials. A template suggested from a draft can use selected relative file paths.
Comment text, failure output, node parameters and debug values stay in the local draft. An inferred scope
starts with a read-only review. A failed test also suggests a full check that requires local binding.
The module builds each stage on a
copy of an empty `HandoffTeam`. The original item rows bind steps to their current owners, including
after a partial transfer. Only the chosen recipient gets the selected draft context. Cross-window
drafts use a fresh `HandoffPackage` with optional `SequencePackage` orders and have no local receipt.
`WorkflowExchange` matches the last shared attempt, source ID, digest and item IDs. It rechecks
the selected files and compares corrections using the existing handoff reply format. Rematching
identical content replaces the previous path. A missing file affects only its step and dependents.
A reply can reopen a local decision but cannot make one.

`ui/WorkflowLink` ties a stage to the existing handoff dialog. A linked paste waits for the workflow
session and rechecks the draft, tree, recipient and turn at delivery. The callback records the actual
local receipt. `HandoffIntegration` samples checkpoints off the UI thread and uses the same per-owner
and per-item assessment for the workflow and the existing work plan. `checkIntegrationVersions`
reports freshness separately for both sources and the destination. Each exported assignment pins
the report items in its scope, including exact ranges, blobs, modes and decisions. Acceptance of
multiple shared edits requires a current comparison covering their scopes and both worktrees.
When retiring a stage, keep review rounds, sequence rules and receipt decisions in memory and
check them again on the next sample. Independent assignments have separate inbox destinations,
including when a shared gap groups them under one heading.

`ui/WorkflowPicker` keeps per-source selections and presents conversion decisions before handing the draft
to `ui/WorkflowEditor`. `core/WorkflowEdit` updates references when a step or input changes and computes
the preview. The editor rechecks source bytes and project paths on a worker at preview and acceptance.
The caller receives a reviewed definition and optional local notes only when the user accepts the draft.

`ui/AgentWorkflows` is created on demand from Agents, Review, a handoff draft or Tools. Its
`WorkflowShelf` lists templates and project runs. `WorkflowLifecycle` binds local inputs and
coordinates pause, resume, recovery and removal with the session. `WorkflowBoard` combines fresh
checkpoints, read-only reply files, work plan assessments and local checks. The same projection
drives the next actions and the Needs You list. `WorkflowActions` samples before and after each
human confirmation. `WorkflowDelivery` hands the durable permission to one paste or local check.
`WorkflowTransfer` handles handoff files and corrections. Hiding the board or switching steps
closes any active MCP share. No project scan, agent or test starts on opening a template.

**Agent state.** The files in `<config>/agents/`, one per agent, are the only source: every window and process reads the same ones.
Two writers exist. The agent's own hooks run `JEditorMcp --agent-event NAME`, which reads the event from stdin, prints nothing and
always succeeds, so that it can never stop the agent. `core/TerminalAgent` guesses from the title, OSC 9/777, the bell and Enter for
agents without hooks; a file written by hooks wins for the same terminal, which both know through `JEDITOR_TERMINAL`. The files hold no
prompts or answers. `ui/AgentMonitor` follows the folder with the window's shared `QFileSystemWatcher`, reads on a worker and says when
an agent waits or is done; the status bar, tabs, tray and worktree list only show it. The editor never edits an agent's settings.
The Needs You tab in `ui/AgentPanel` reads the same `AgentMonitor::needYou()` queue as the next-agent shortcut.
Opening a row passes the terminal and turn ID through `MainWindow::goToAgent` and, across processes, `LaunchRequest`.
The destination window rechecks the pending turn before taking focus. Older requests without a turn still address the terminal.

**Starting agents.** `GitWorktreesDialog` hands an `AgentRequest` (setup, command, prompt) to the worktree's window, which runs the setup
commands one after another in its terminal and then the agent. The setup is kept in the user's settings per main worktree and is never
read from the repository, so opening somebody else's project runs nothing. `core/AgentLaunch` finds the program outside the project and
passes the prompt as one argument. Batch files are never run, because `cmd.exe` would interpret the prompt; for npm's, the JavaScript
they name runs through node. The only thing added to the user's command is `--settings` with the status hooks for Claude Code.
Before that, `core/WorktreeFiles` copies the ignored files that `.worktreeinclude` names from the main worktree. Git lists what it ignores
without entering ignored folders, `IgnorePatterns` judges by the file, and every folder on the way is checked for links on both sides,
because Qt does not resolve junctions.

**Handing work to agents.** Tests, problems, the stopped debugger, review comments, refused commits and conflicts all end in
`MainWindow::sendToAgent`; `core/AgentHandoff` writes the texts of the last two and of the problems. It pastes into the
terminal of an agent of this window with bracketed paste and never presses Enter. `AgentMonitor::refreshThen` reads the hook state
again before `canReceive` checks project, turn, terminal and approval state. If the recipient is uncertain, the user can copy the text.
Direct messages typed in `ui/AgentPanel` still go through `TerminalWidget::submitText`.

`MainWindow` owns one lazy `AgentHandoffDialog` per project. `HandoffDraft` separates editable text from comment IDs and pytest node IDs.
Each successful terminal write adds a numbered receipt to `HandoffHistory`. The window retains the last five
plus one current receipt per active part, with a maximum of ten distinct receipts. Replacing or ending a plan
releases unreferenced test groups. Team checks query the checkpoint store for expired baselines.
The draft's source number stays fixed when the user browses another receipt. A second review excludes the first terminal and uses
open comments, verification status and changed paths. A return draft includes unresolved comments and confirmed failures from
the source rerun, plus remaining acceptance criteria. It inherits the selected test configuration before the oldest receipt expires.

`AgentInbox` filters the existing queue without changing its global order. Deferrals and explicit links use the local
turn identity. Linked actions resolve a receipt in the same terminal again before opening a review or a test tab.
`WorktreeComparison` maps both sets of hunks to ancestor positions. The dialog starts the cancellable analysis on demand.
`AgentHandoffWorkflow` keeps the two tree IDs and path pairs apart from editable text and checks the comparison again
on the checkpoint queue before asking the monitor to validate the recipient. Only the current window can paste.

`TestsPanel` keeps the command, node IDs and results by receipt number. It checks the rerun session before applying late results.
A targeted `TestSession` has `subset` set, so it cannot overwrite the worktree's configuration result. Switching projects clears
the handoffs and invalidates open test tabs as sources. `CheckpointQueue` samples the saved tree before and after the run and
on explicit rechecks. Incomplete samples and unsaved edits prevent a match. Sampling creates no visible checkpoint.

`HandoffTests` stores two observations per node. A partial run leaves older observations visible but cannot verify
the whole selection. `PytestResults` validates the clipboard list. The destination matches project-relative IDs against
its local report and groups them by test tab and command. Imported lists use negative keys, separate from receipt numbers.
`DebugHandoff` reads loaded values from `SharedDebug` without requesting evaluation. A resume invalidates the draft's stop.
Ending the session removes the stop and any remembered values. The same control owner remains in charge throughout.

`Checkpoint::Kind::Handoff` uses the existing retention policy. `ReviewRequest` identifies the baseline by tree and time.
`ReviewPanel` applies the comment filter only when the selected comparison loads. Finishing a handoff saves seen changes
and leaves the last completed project review unchanged. Review marks, comment edits and the completed review tree
run in order on the original checkpoint store even when the window closes or the user switches projects. A delayed
Git read and a completion callback both belong to the original project. Only a current panel announces the result
of saving handoff marks. While saving a completed review and waiting for the replacement comparison,
repeat keys cannot enqueue another checkpoint for the same tree. Only a handled comment that still matches
its value when the user finished the review is removed.
`ReviewCommentBar` holds one unfinished comment per project in window memory. Project switches clear editor undo
history and restore the original tree, location, text and selection. A visible review also reloads stored comments
when a project changes, without waiting for another show event.
`ReviewCommentStore` allocates positive ids across project restarts. The JSON array retains a single
`{"lastIssuedId": n}` entry only when all remaining ids are lower. It is committed with the same atomic write.
The metadata has no comment id or path so older readers skip it. Legacy arrays start at the highest surviving id.
The inbox records the id returned by insertion and cannot bind an unsuccessful insertion to a previous row.

`ReviewCommentFile` belongs to one project generation on the serial checkpoint queue. An absent file starts an empty list.
An unreadable file, invalid row, duplicate id or file above 8 MiB blocks edits until an explicit retry succeeds.
The worker takes a nonblocking lock, compares the bytes with the last accepted revision and checks again before
`QSaveFile` commits. Equal content is already saved. A failed write keeps a copy of the latest local JSON for explicit
copy or retry while the project stays open. Finishing a review must preserve unsaved replies. MCP reads report the
storage error and replies wait for their own write result. Switching projects drops callbacks from the old generation.
`MainWindow::confirmLeaveProject` checks before and after any modal questions. An outstanding write postpones
navigation until the final callback has run. The last requested destination wins. If a local recovery copy remains,
Cancel returns to Review and only Discard lets the window leave. A requested file opens after the destination
project has taken over, so cancelled navigation cannot open that file in the original project.

On the checkpoint worker, `locateReviewComments` groups open comments by path before reading the working tree.
It applies the handoff path rules and review limits (2,000 paths in first occurrence order, 1 MiB per file and
64 MiB total). Only one file is held at a time. MCP reconstructs the original order, marking unverifiable
locations with `changed_since` and preserving their original line numbers.

The first MCP reply closes the current round of a comment. Retrying identical text verifies the file without
sending a second notification. A different reply cannot overwrite the first one through MCP. Reopening from
Review keeps the item id and assigns a fresh UUID in `replyRevision`. The file stores this value across restarts.
`get_review_comments` includes it as `reply_revision` only for reopened comments. A stale or missing revision
leaves those comments open. The revision identifies a round and does not grant permissions.

`HandoffHistory` keeps a per-receipt confirmation from the loaded `Review::to`. Incremental review uses that tree
as the comparison base. Only the full review supplies the unseen count for acceptance. `AgentHandoffTerms` records
relative scope paths and links criteria to comment IDs or test nodes. `AgentHandoffAcceptance` samples the saved
tree on opening and again on save. Acceptance requires matching inspection, closed comments, verified test targets
and checked criteria. The decision records the tree, inspection and target revision for later rechecks.

**Splitting and transferring work.** The project window owns one `HandoffTeam`. `HandoffSplit` edits a copy of
assignments and prerequisites. Only a successful paste binds a part to a local receipt. `HandoffOpinions` records
independent replies and decisions against saved versions and receipt IDs. `HandoffIntegration` checks selected
parts, comments, local test evidence, decisions and the attached worktree report. It samples again before saving.
A return draft retains the evidence it was based on and checks it again before pasting.

`AssignmentReview` compares positive and protected paths by component. Agreements affect future drafts.
Previously pasted scopes stay attached to their receipts. A separate paste records delivery of the new agreement.
`HandoffReassign` previews changes on a copy. A successful terminal write or an explicit local takeover commits
ownership after checks of the plan revision, source identity, saved tree and evidence. Partial transfers keep
the original receipt indices for late replies. Only remaining criteria, tests and comments count for that owner.

`TestsPanel` separates local assignments from imports and rerun groups. A transfer resets dependent checks and
records the current run number for each required environment. `SequenceRule` checks the observed failure,
a later pass with matching order and configuration, and a full run. A newer counterexample blocks acceptance
even after its trial leaves the list. While a matching order remains, its trials share the latest failure session
for each of the last 20 saved versions with counterexamples. This retains only version IDs and run numbers.
Deleting the last matching trial or switching projects clears that history. The trial viewer can select a
surviving counterexample without replacing a prepared order or starting a process.
`HandoffInbox` derives outstanding issues from this evidence on demand.

`HandoffTransfer` keeps the import selection separate from the five recent receipts. `core/HandoffPackage`
validates versioned JSON, item links and size limits. `core/HandoffAnchors` searches user-selected local sources.
A confirmed range creates a new local comment. Imported observations cannot satisfy a test requirement.
`WorktreePairs` schedules comparisons by pair and calls `core/WorktreeComparison` to check selected changes
against a third saved tree. The report contains version references and decisions. Content panes stay in the dialog.

**Adopting selected ranges.** `IntegrationDraftDialog` samples only the open destination project.
`core/IntegrationDraft` checks the three saved versions and disk bytes, maps ancestor lines onto an immutable
editor snapshot, and groups touching ranges. When rechecking up to 20 files and 100 ranges,
`readAdoptionFiles` checks ancestry once, fetches the selected blobs per store and verifies each file
against its own bytes. These reads belong to that check alone. Manual resolutions belong to one selection and set of file
digests. Workers receive text and version references. The GUI checks each document, revision and dirty flag
again before displaying results. `CodeEditor::applyAdoption` uses a single undo block in the editable
primary document. Closing a tab cancels pending changes to that document. The dialog owns previews and
compares the saved result with its last edit. Only a refreshed integration report can reach acceptance.

**Evidence for one test.** `PytestResults` distinguishes assertion failures from execution errors.
`TestConditions` reads bounded local case metadata and samples test files, configuration and known fixture files.
`CaseComparison` associates two local runs with a complete pytest node ID. `CaseCoverage` links a single-case
measurement to the run, node, configuration and saved tree. Batch coverage cannot establish that a particular test ran a line.

**Replies and clarifications.** `core/HandoffReply` pairs a separate reply with a versioned handoff by ID,
content digest and original item ID. The digest detects changed content and does not authenticate an author.
`ui/HandoffReplies` groups up to eight replies in a project window. Competing revisions remain visible.
Each original item can refer to one local comment, criterion or test. Preparing a return rechecks the selected files,
evidence and destination before paste. `ReplyChecklist` persists references, manual matches and view state.
Saving question text requires opting in. Reopening requires local files and new bindings. `HandoffQuestions`
records delivery of each clarification revision per assignment only after a successful paste.

**Downstream checks.** `syntax/PythonInterfaceChanges` reads selected saved snapshots from
`WorktreeComparison` without importing project modules. It compares top-level functions with their common
ancestor and checks direct calls from the other side. Ambiguous calls remain open for review.
`core/HandoffImpact` identifies changes by tree versions, paths, ranges, modes and blobs. A fresh comparison can
suggest a replacement after the destination is saved. It pins the common ancestor, both sources and all three
worktree paths, branches and HEADs. Only a unique source range can move to a new destination blob or position.
For a current report, `outdatedLinks` finds absent and ambiguous links separately from unresolved content.
The integration dialog visits affected visible items and opens the Changes tab. Its count includes each
criterion that shares a link. `HandoffImpactView` previews one criterion at a time and leaves the original
order intact when the checked links are unchanged. Acceptance still requires exact matches.
`core/HandoffImpact` follows prerequisites from the owners of a draft item. The view retains each route
and lets the user select evidence and reruns. `HandoffIntegration` compares the last accepted details with current evidence and checks
the full report separately. Only checked differences enter the clipboard preview. `core/HandoffGaps` traces
a range to criteria, dependent assignments and trials. It prepares unchecked options for one chosen assignment.
`SequenceRuns` verifies each failed trial against the live configuration, the tree and the transfer boundary.
Before preparing a return or recording an integration decision, the checkpoint queue resamples the saved tree.
The dialog applies the proposed assignments and checks only if the project, tree, report, revision and reviewed
evidence still match. A late notification alone cannot invalidate a matching sample. Return drafts use the
original agent and terminal. A session inferred from a terminal requires explicit selection.

**Local reruns.** `RerunPlan` and `RerunDialog` use existing pytest reports in `TestsPanel` to group full node IDs
by local configuration. Partial results guide further runs. Acceptance still checks the original full targets and
required environments. `SharedDebug` keeps at most two explicitly selected sets of loaded fields in the session.
Resume invalidates sharing the previous stop. Ending the session clears both samples.

**What agents used.** `core/AgentUsage` adds up the records that 13 agents keep on this computer, on one low-priority thread and only while the
Agents window can be seen. `core/AgentLogs` knows where each agent keeps them (`UsageFolders`, by the agents' own variables) and reads one line;
`core/AgentStores` reads those that use a database: Antigravity (protobuf in SQLite, one file for each conversation), OpenCode, Kilo, Goose and
Crush. To add an agent: a row in `kFormats`, a `LogPlace` and a reader, plus a row in `kAgents` for its process.
Codex keeps a log open for a whole conversation without a new modification time, and Windows lists an open file with an old size.
`core/LogState` therefore asks the file itself and takes the time of the last entry, so `UsageSource::modified` can be trusted for every agent.
The first listing in a process reads the ends of the logs whose time is in doubt (0.23 s of CPU with 1,385 logs), and later ones cost what the folder
listing costs. Logs that rested for a day are asked once a minute at most.
`UsageLog` goes on at the byte where it stopped; databases and rewritten files are read again from the day before the last look, and running
totals add only the difference. `UsageLedger` keeps the sums in `<config>/agent-usage.json`, so numbers outlive logs that the agents delete. It
holds numbers, model names, days and folders, never text.
`core/SqliteReader` uses the operating system's SQLite (`winsqlite3`, `libsqlite3`), loaded on first use, so nothing is shipped or linked. It opens
read-only, and without any lock unless the database is in WAL mode, where readers never hold up the writer: an agent must never fail to write
because the editor looks. Without the library those agents have no cost.
Claude Code writes a reply as several lines with the usage of the whole reply, so the last one counts; Codex repeats its running total, which
counts once. The agent's own cost takes priority. Each scan uses a snapshot of `core/ModelPrices` with built-in rates for models missing
from the download. Models with no known price contribute only tokens. Each log stores a fingerprint of the rates used to estimate costs.
A rate change triggers a fresh read of affected logs in scope. Deleted logs and earlier increments of running totals keep their old amounts.

While the panel is visible, `core/PriceUpdates` uses system curl on a separate worker to fetch the public models.dev catalog every 24 hours
when `agents/updateApiPrices` is enabled. A lock coordinates windows, and failed checks wait an hour before retrying. The editor atomically
saves validated prices in `<config>/model-prices.json`. No local model or usage data goes into the request.
`JEDITOR_AGENT_HOME` replaces the home folder and defaults automatic price checks to off for isolated tests and measurements.

**Past conversations.** `core/AgentConversations` lists them from the same logs that the usage comes from (`ConversationReader`, on a worker, with a
cache by file) and knows each agent's command to go on with one (`resumeCommand`, which refuses an id that is not a plain word). Titles are shown
but never stored. `ui/AgentWatch` owns the scan for running agents: every 5 s while the Agents window is visible, otherwise only when an agent in
this window's terminals did something. `MainWindow::saveInterruptedAgents` therefore knows without scanning which conversations to offer again; it
stores the agent and the id only.

**Going to the next agent.** `MainWindow::goToNextAgent` (`ui/MainWindowAgentQueue.cpp`) takes the agents in the terminals of every editor window from the
shared state files, waiting ones first (`agentsThatNeedYou`). `arriveAtAgent` finds the window in this process, and `ProjectInstance` hands
`LaunchRequest::terminal` to another process. Turns that were seen are in `<config>/agents/seen`, shared by all windows, as `terminal@time` only.
The receiving window refreshes the agent state and checks the project, terminal and turn. Opening a completed turn for review
marks that turn as seen only when the panel is visible. Opening a general review leaves the queue unchanged.
The same file supplies the agents and worktrees of Search Everywhere. `lastAnswer` reads what an agent said last from the end of its log, only
after it has stopped, and it is never stored.

**What is left of the plans.** `core/AgentLimits` reads the limits from files: the end of Codex's newest logs, the `cachedUsageUtilization` part of
Claude Code's `.claude.json`, and what Claude Code's status line reported through `JEditorMcp --claude-limits` (`<config>/claude-limits.json`).
`MainWindow::connectClaudeLimits` adds that command to the user's `settings.json` after asking; `connectClaudeLimits` in core replaces only the
command's text, so the order and the format of the file stay. A command whose helper is gone counts as not connected
(`receivesClaudeLimits`), and connecting again puts this copy's helper in its place. For
each agent, pool and window the newest report counts, until its reset. Antigravity keeps nothing, so `core/AgentLimitWatch` runs its own
`agy usage` once the user agreed (`agents/askAntigravity`), every 10 minutes at most, in a `ProcessTree` that ends what it leaves behind, and keeps
the answer in `<config>/antigravity-limits.json` for the other windows. Each window has one watch, which reads every minute on a worker and skips
files that did not change. Both refresh buttons in `ui/AgentPanel` bypass quota file metadata checks and request
`UsageScan::RescanClaude` for the selected time range and active conversations. A manual request queued during a scan
takes priority over an automatic update. Each successful read replaces that log's totals. The ledger retains deleted logs.
`currentQuotas` marks reports older than 30 minutes so that the UI can show their age even when the file has not changed.
`ui/AgentLimitsView` (Agents window) and `AgentLimitStrip` (status bar) show the same quotas. To add an agent: a function that
returns `AgentLimit`s, called in `AgentLimitReader::read`.

**Resting agents.** `core/AgentLoad` adds up the private memory of an agent and everything it started, at every scan. "Let It Rest"
(`MainWindow::restAgent`) asks a worker first for the programs that would end with the terminal (`programsBesideAgent`: whatever began more than
5 s after the agent, and everything else in that terminal) and for the conversation. It closes the terminal only when there are no such programs
and the conversation can be continued. `AgentWatch` holds the resting ones; only the agent's name and the conversation's id are in the settings
(`restingAgents`), and a resting conversation that runs again leaves the list by itself.

**Finding running agents.** `core/RunningAgents` looks on a worker when `ui/AgentWatch` asks. Claude Code registers
each session in `<CLAUDE_CONFIG_DIR>/sessions/<pid>.json` (state, folder, name); its helpers have the same program name, so the process list
would not do. Others are recognized in the process list by program or, under node and Python, by script. Listing processes costs about 20 ms, so
it happens every 15 s, and only known ones are checked in between. Local ancestry ends at the editor, so launching the editor from another
agent still lets each terminal have an agent of its own. Memory totals follow the same boundary.
`AgentScanner::matchLogsOf` starts with the most recently updated conversation in a matching folder since launch. It remembers the PID and
start time of a match with a known folder. A different process can take over after the owner exits and the record changes. An agent without
a readable folder needs a single remaining candidate. The end of the record tells the state. Most records cannot tell waiting from
working, so a terminal's sign that an agent waits is kept.
`listAgents` joins the result with the reported states, one row for each agent: hooks win, then what was found, then what the terminal showed.
An agent is in one of this window's terminals when that terminal's process is itself or one above it, so it can be controlled without any
setup. Agents in WSL come from `core/WslAgents`: one `sh` script per distribution that runs already (`wsl.exe --list --running`), and no
`wsl.exe` at all unless the process list shows that WSL runs. It is asked every 30 s while it holds agents and otherwise every 60 s, which lets
an idle distribution go to rest. Their process numbers belong to Linux, so `ListedAgent::pid` stays 0; `WSLENV` carries the terminal's name in.
`UsageRow::conversation` links a row to its cost; sub-agents count for the conversation that started them. The window opens with the first
project unless `window/agentsOpen` says that it was closed.
Each project stores `agentsDockArea` and `agentsFloating` under `project-<hash>`. A floating panel
keeps the side it will return to when docked. Another project may have saved the shared window layout last, so the
project setting takes precedence when opening or switching projects. Welcome can already have an
Agents panel before the first project opens. Both the Welcome layout and a late `ToolWindows::addPanel`
apply the target project's position inside `ToolDock::restorePlacement` before showing a floating
window, so a previous layout cannot briefly open a separate window. Qt still supplies the tab group
and floating geometry. Older layouts use the shared position, except when an open editor tab left a
hidden floating dock behind. Leaving a focus mode or restoring a maximized tool keeps the current
Agents position even if the saved layout came from a different project. Restoring the default
layout bypasses the saved position. `AgentPanel` stacks its sections in a sidebar. A wide, shallow
panel puts limits and usage beside the agent tabs. The content scrolls when the controls no longer fit.

Every tool has a `McpAccess` level (read, run, change). The user chooses the level per project (`project-<hash>/mcpAccess`, read
by default, never exported). The helper lists only allowed tools, but `MainWindow::mcpBridge` makes the decision for each call.
The editor resolves paths inside the project only and reads files and searches on workers.

**AI Assistant.** Tools › AI Assistant streams a Claude model through the system `curl.exe`
(`core/ClaudeChat`), so the editor still links no network module. The model (`core/ClaudeModels`, setting
`assistant/claude/model`, default `claude-opus-5-5`) and agent mode are fixed when a question is sent. The OpenAI-compatible backend
(`core/OpenAiChat`) streams `/chat/completions` the same way; `OPENAI_API_KEY` reaches curl through the child's
environment and only for `https` endpoints, and the earlier exchanges are its conversation memory. The credential comes from
`ANTHROPIC_API_KEY`, `ANTHROPIC_AUTH_TOKEN` or `ant auth print-credentials --access-token`, resolved on a
worker, and reaches curl only through the child's environment (`--variable` and `--expand-header`).
Requests use adaptive thinking, effort `high`, automatic prefix caching and, for listed models that have them,
server-side refusal fallbacks (`fallbacks: "default"`). The SSE parser rebuilds content blocks, thinking signatures included, and
sends them back unchanged on the next turn. Two exceptions keep the request valid: thinking and tool calls from before
a mid-answer fallback are dropped, and all thinking is dropped once agent mode changes the system prompt and tools. The current file goes into the user message, not the system
prompt, so the cached prefix stays stable. Complete Line with AI sends 8,000 characters before and
2,000 after the caret at effort `low`, shows the answer in grey, and discards it when the text
revision or the caret changed while waiting.

**AI backends.** The panel's backend list (`core/AssistantBackends`, setting `assistant/backend`) is the
Claude API above or a local command-line tool: `claude -p`, `codex exec --skip-git-repo-check -`,
`gemini -p`, `agy -p {prompt}` or a custom command line (`assistant/command/<id>`, split with
`QProcess::splitCommand`). A tool is resolved on absolute `PATH` entries outside the project (`.exe`, then
`.cmd`/`.bat` for npm installs) and runs in the project folder with no credential from the editor. The
question goes in on stdin, or replaces `{prompt}` (at most 30,000 characters); a batch file runs through
`cmd.exe`, so an argument with a cmd metacharacter is refused. Tools keep no conversation, so earlier
questions and answers are prepended; output is decoded as UTF-8, stripped of ANSI escapes and capped at
8 MiB. Agent mode stays API-only. Complete Line with AI uses the same backend. `assistant/` keys are not in
the settings-transfer allowlist, so an imported or synced file cannot choose the program the editor runs.

**Embedded boards and Linux.** Raspberry Pi work reuses the SSH remote layer: `raspberryPiProfile()` fills a
profile (`pi@raspberrypi.local`, `python3`, `/home/<user>/<project>`); the bridge's `probe` action reports board
model, architecture, Python, debugpy, pytest and coverage; `install` runs pip for one of those three packages (`--user`
outside a venv) and recognises externally managed Pythons. Remote debugging needs no tunnel or local port: the bridge's `debug` action starts the program under
`debugpy.listen(("127.0.0.1", 0))` and relays its stdin/stdout to debugpy's adapter, so `DapClient` speaks DAP
through one ssh (or `docker exec -i`) process with `pathMappings` to the remote folder; closing ssh kills the remote
process group. MicroPython boards go through `<project python> -m mpremote` (no QtSerialPort): `core/MicroPython`
builds validated argument lists and parses `connect list` (known VIDs first) and `fs ls`; `MicroPythonPanel` runs
one bounded process at a time, uploads a project in batched `exec` + `fs cp` commands under 24,000 characters, and
opens the REPL in a Terminal tab. The editor builds on Linux x64 and ARM64 (`linux` presets, GCC `-Wall -Wextra`,
`_core.abi3.so`, aqt Qt bundled under `jeditor_native/lib` with `$ORIGIN` RPATH unless Qt is the system's):
`SecureChannel` uses OpenSSL EVP for the same AES-256-GCM wire format, `ProcessStats`/`ProcessList` read `/proc`,
helpers lose `.exe` and are found beside the module with `dladdr`, and batch-file handling is Windows only.
`.github/workflows/linux.yml` builds and tests both architectures. `sanitizer.yml` runs the C++ tests with
AddressSanitizer (`JEDITOR_SANITIZE`) for pushes to `dev`, apart from the release workflows so it never delays them.

**Window helpers.** `JEditorBrowser` and `JEditorWidgets` (Qt WebEngine, in `webview/`) and `JEditorMedia` (Qt
Multimedia and FFmpeg, in `media/`) are separate programs, so the editor process loads none of those modules.
`HelperProcess` starts one on demand, writes JSON lines to its stdin and closes stdin to end it; its environment drops
the editor's platform choice and any foreign `QT_PLUGIN_PATH`. A helper that ends abnormally within 30 seconds emits
`failed`: `BrowserClient` and `MediaPlayerClient` then stop using it and `MainWindow` opens the page or file with the
system's program. This covers a missing system library and systems that forbid WebEngine's sandbox (Ubuntu 23.10 and
later); the sandbox is never turned off. Windows gives each folder its own Qt through `windeployqt`. On Linux
`cmake/DeployQtLinux.cmake` puts their libraries into the shared `lib/` (`$ORIGIN/../lib`), WebEngine's process,
resources and locales into `webview/`, and a `qt.conf` naming `../qt_plugins` into each folder; `dist` has relative links
`lib` and `qt_plugins`, so both layouts resolve. macOS ships none of them. `exe/build_nuitka.py` fails when a Qt library
does not resolve inside the Linux package (`missing_elf_dependencies`, the counterpart of the DLL check on Windows) or
when a helper does not start and exit cleanly.

`HelperProcess` also reads JSON lines from a helper's stdout. The browser uses it for one thing: `ElementPicker` runs `webview/picker.js` in
an isolated JavaScript world, takes a trusted click and sends `{"element": …}`. `core/PageElement` treats all but the comment as the page's
text (limits, `textFromOthers`, a warning for the agent), and `sendToAgent` puts it into an agent's input without sending it.

**Menu layout.** Feature areas add their own menu items; `MainWindow::organizeMenus()` then applies one table
(`ui/MainWindowMenuLayout.cpp`, helper `ui/MenuLayout`) that gathers related items into PyCharm-style submenus
(Go To, Usages, Debugging Actions, Tool Windows…), matching translated texts so every interface language works, and
tidies separators. Items may be gathered from another top-level menu (comments and live templates into Code).
`test_menu_layout` fails when any menu level has more than 20 items. Find Action and the keymap walk submenus.

**More PyCharm tools.** Pinned tabs and a bounded reopen stack (`core/ClosedTabs`) live in `MainWindowTabs.cpp`;
focus modes (Distraction Free, Presentation, Zen, Full Screen) snapshot and restore the layout in
`MainWindowViewModes.cpp` and are never saved. Merge conflicts use a pure three-way merge (`core/MergeConflicts`) behind
`ConflictsDialog` and the three-pane `MergeDialog`, with git work on the write lane. Before-launch tasks
(`core/BeforeLaunch`) chain other configurations and shell-free commands asynchronously before every launch path.
Shelves (`core/GitShelf`) are named patches outside the repository, verified to reverse-apply before files are
reverted; Recent Changes groups Local History events. The Python Console runs Python's own REPL through
`ConsoleBridge.py`, which writes variable snapshots to files in a private temporary folder (never the terminal
stream) with repr limits and a time budget. Set Value in its variables pane sends a `set` request whose value the bridge
reads with `ast.literal_eval` and assigns only to a top-level name or an item of an exact `list` or `dict`. Python Packages queries PyPI's JSON API through curl (`core/PythonPackages`,
`PyPiClient`, at most four lookups at a time) and installs through the user's pip / uv choice.

**Interpreter discovery.** `PythonDiscovery` shares the installed interpreter list across windows in the
same process. The PATH and python.org results are available immediately. A pair of workers uses
`runClient` to query uv and the Python launcher. Each invocation gets six seconds, closed standard input and
a 1 MiB output budget. Discovery discards unsuccessful responses. An explicit refresh cancels a pending
scan and queues one replacement. The previous results cannot trigger a language server restart.

`InterpreterPage` also checks the project's virtual environment paths on refresh. It updates the editable
list under signal blockers and preserves the current text. `PythonPackagesPanel` tracks project changes
and separates output from a previous project. Both views take a `PackageEnvironment` snapshot before
listing packages and check it again when results arrive and before changing a package. They compare the
launch path and target, size, creation and modification times of the executable and the environment's
`pyvenv.cfg`. This detects common in-place replacements. It cannot detect a replacement preserving all
these attributes or a change after the final check. A confirmed install or uninstall can finish after a
project switch. Only pending listings are cancelled.

`PackageListing` uses a separate pool of two workers for the settings page and the package panel. Each job
checks the selected environment again after waiting in the queue. It runs pip or uv with closed standard
input, a 30-second timeout, a 4 MiB output limit and the project as its working directory. It parses the
response on the worker and rejects incomplete rows. Only a valid array can publish an empty list. The panel
requires a successful list to enable changes. It only caches matching PyPI names and reports unverifiable
versions separately from confirmed updates.

**Pull requests, Data View and context menus.** The Pull Requests window (`PullRequestsPanel`) drives a signed-in CLI
asynchronously: `gh` (`core/PullRequests`) or, for GitLab, `glab` (`core/MergeRequests`, mostly `glab api` so the JSON is
GitLab's documented REST format). `PullRequestsForge.cpp` picks one from the remotes' host names and falls back to the other
when the host says nothing. The panel renders PR text as Markdown without HTML or remote resources, and rebuilds before/after
text from diff hunks for the side-by-side view. `core/PullRequestFeedback` reads the logs of failed checks and the comments on
lines; `PullRequestFeedbackViews` shows them. Others wrote this text, so `textFromOthers` removes invisible characters, the user sees
the very text that `sendToAgent` offers, and everything handed over says that it is not the user's (`ReviewComment::source`, MCP
`written_by`). The Data View asks the
console bridge for a versioned `data` window (rows and columns on demand, clipped and time-limited) or evaluates a
self-contained expression in a paused debugpy frame. The editor context menu (`MainWindowContextMenu.cpp`) reuses the
main menu's actions; Settings pages carry PyCharm categories and the search box also matches the texts inside pages.

**Checkpoints.** `core/Checkpoints` keeps the whole project at one moment as a Git tree. It copies the repository's index into
`<config>/checkpoints/<hash of the root>/`, runs `git add` and `git write-tree` on the copy, writes new objects there
(`GIT_OBJECT_DIRECTORY`) and reads the existing ones through `GIT_ALTERNATE_OBJECT_DIRECTORIES`. Hooks, the split index, the file
monitor and LFS storage are redirected, so nothing in the user's repository changes; `test_checkpoints` compares every byte. A
project without Git gets a private repository in the same folder. The editor and headless processes
share a per-project lock while initializing it, including the Git settings and exclusions.
Before taking a file lock, `core/SharedDirectory` checks missing parents one at a time. A directory
created concurrently by another process is usable immediately. A file in its place blocks creation.
Workflow templates, run histories and MCP step shares use the same directory check.
A checkpoint is an empty file whose name holds the time, kind,
tree and label. `CheckpointQueue` runs all of it on one low-priority worker: a while after opening a project and after external
changes, at most once a minute and for no more than a twentieth of the time.

**One window per project.** Every window with a project holds a `QLockFile` in `<config>/instances/<hash of the root>/`
(`core/LaunchRequest`). Each registration writes a process ID and a fresh identifier to `receiver`. A sender chooses the
innermost project that owns the path, validates the request (up to 64 KiB) and prefixes the JSON filename with that
identifier. A matching window checks the path, renames the request to `.json.taken` and dispatches it. Only the sender
collects that receipt. Withdrawing the original file on timeout and accepting it compete for the same name. Reopening
the project discards unread requests while allowing outstanding receipts to be collected. Windows can report a change
before the file is readable, so a failed read gets one retry after 50 ms for the same registration.
Older senders use plain UUIDs. Only a missing `receiver` record selects the old deletion protocol when sending.
A command-line launch opens its own window if the existing one fails to answer within two seconds. Unattended runs
(`JEDITOR_PERF_SCRIPT`, `JEDITOR_EXIT_AFTER_MS`) never hand over. `exe/check_review.py` measures the time from launch to the
first difference in CI.

**Reviewing.** `core/Review` identifies text changes by path, content and starting line in the base tree. Reverting one of two
identical changes preserves the other change's id. A revert checks that the change still exists on disk. A rename reverts both
paths together after checking each for unsaved edits. The checkpoint folder stores seen ids. Finishing a review records
the tree on screen as the next starting point.
`readReview` already batches the source blobs. A comparison retains its first unseen text pair and up to 1 MiB
of additional UTF-16 buffers. `ReviewPanel` skips superseded selections within 16 ms and fetches a missing pair
by its two blob ids. Fast marks reuse the same texts even before the diff widget is ready.
`core/OwnEdits` leaves out what the user did. The contents before and after each save, each mark as seen and each revert are kept per
file in `own/` of the checkpoint folder. A review merges them into the version it compares with, and only what still differs needs a look.
The editor reports a save (`CodeEditor::ownChangesSaved`) only while the file on disk is still the one it knew, `ReplaceJob::written`
reports files that are not open, and whatever changes a buffer for an agent goes between `beginOthersChange` and `endOthersChange`.
Every doubt shows a change once too often instead of hiding it. The records are written through `CheckpointQueue::keep`, which finishes
even when the window closes.
`core/SpaceChanges` tells which changes are only whitespace, by the kind of file, and aligns the rows of `DiffView`: with whitespace
ignored, lines that merely moved face each other. The ids of the changes do not depend on it. `Review::isSeen` takes a `SeenRule`, which says what
counts as seen without a look (the user's own changes, whitespace), and the worktree overview uses the same saved rule.
`ui/ReviewPanel` owns the fold toggle. In a read-only review, `DiffView` hides matching ranges of text blocks on both sides.
The original aligned rows still map selections, hints and comments to source lines. Drafts keep every block visible.
`ReviewPanel` applies a newer review at once unless the file being read
changed. `core/ReviewComments` keeps the user's comments in the same folder; each one stores the content of its lines, to find its place
again, and the tree it was written on, so a handled comment opens the comparison with that tree. MCP clients read and answer them.
`core/ReviewHints` holds the rules for what deserves a second look; every hint has a reason and none has a score. Those that need
only the paths and the texts are worked out with the review, off the UI thread. For a valid `package.json`, review
compares the top-level dependency fields as JSON values. When a field changes, the JSONPath parser locates its lines
on both sides of the diff. This keeps formatting and unrelated fields out of the hints.
For `pyproject.toml` and `setup.cfg`, two forward scans carry the section and option across hunks, one scan per side.
In `setup.cfg`, a more deeply indented line continues the current option even if a version pin contains `==`.
For Python source and stubs,
`PythonScanner` tracks quoted strings across hunk boundaries on each side. It distinguishes skips, conditional imports and
literal pytest collection exclusions in test files. It looks for diagnostic suppressions only in comments.
Each old match cancels one identical match within the same hunk.
The test inventory uses the same scanner over string views. It ignores definitions inside strings and local to a function,
including methods of classes defined inside a function. Neither can account for a test that moved to another file.
Only a new statement at the same or lower indentation ends the enclosing function or class. Comments, blank lines,
open brackets and explicit line continuations preserve the scope. The scanner reads a declaration through
a separate view of the source so a name after a backslash still points to the first line.
Each open class contributes its name to a single prefix. Its indentation and the length of the parent prefix
let a dedent restore the enclosing path.
`TestInventory` remembers the tests in each completed sibling class. A class without bases at the top
level of a module or class body replaces earlier definitions of that name in the same scope, including
their nested methods. A base list containing only whitespace and comments counts as empty even when it
spans several lines. A conditional declaration or a subclass can leave earlier methods available.
Within a file, the full path distinguishes methods with the same name. Each file contributes unmatched
qualified names to the review. `lostTestHints` matches exact names across all files first. Among the remaining
tests with the same function name, a class rename in the same file takes priority over a move to another file.
If several local names fit, Review prefers the one used for the fewest moves so far. It breaks ties by full
name so that reordering the new declarations cannot change which file gets a warning.
Each added test cancels at most one removal. Warnings stay in source order within each file.
The scanner reads ASCII identifiers directly. On the first non-ASCII character, it checks the entire name
against Unicode identifier rules and applies [Python’s NFKC normalization](https://docs.python.org/3/reference/lexical_analysis.html#non-ascii-characters-in-names).
When a file defines the same qualified name more than once, only its last declaration counts. A repeated
definition cannot take the place of a removed method in another class.
When a string surrounds an unchanged definition, the removal hint uses the line offset after the preceding hunk.
For a missing test, a local declaration with the same normalized function name at that mapped line sets
`TestChanges::Lost::insideFunction`. When several losses could explain the same move, Review matches a loss
without that local declaration first. If no move accounts for the loss, Review suggests checking the indentation.
An unrelated local declaration leaves the usual removal or rename warning unchanged.
`ReviewPanel` visits the visible hints in either direction. Across files it searches the precomputed file hints.
The file read carries its own `HintTarget` (none, first or last). A later selection invalidates the read and its target together.
`ReviewHintList` keeps a selected warning through coverage and diagnostic updates on the same path. Switching to another file clears that selection even if the two warnings match.
Problems (`CodeQueries`) and lines that did not run
(`CoveragePanel::marks`) are looked up for the file on screen, and only used while they fit the text shown: the checked text must be
the same, and the file must not have changed since `CoverageSnapshot::measured`. A problem counts when the change wrote its line; the
earlier version is not analysed, because servers cannot resolve the relative imports of a file that is not on disk.

**Comparing two worktrees.** `ui/WorktreeComparisonDialog` requests two snapshots only when the user chooses a pair or
refreshes. On a worker, `core/WorktreeComparison` checks the two HEADs before and after capture and compares each snapshot
with the tree of the unique merge base. It pairs changes only when the old and new paths yield an unambiguous match in
both directions. Each side keeps its own `CheckpointStore`. Overlap analysis and integration checks read up to
eight rows per batch. `readBlobs` can check sizes first, so the UI can distinguish oversized text from
unavailable content. Missing objects leave the rest of the batch readable. Selecting a different file cancels
the previous preview. The dialog passes text to a read-only `DiffView` and never updates review marks or either Git index.

**Worktrees and submodules.** `core/GitWorktrees` builds the arguments and parses `git worktree list` and `git submodule
status`; `GitWorktreeDialogs` runs them on the repository's lanes. The worktree list doubles as the overview: while it is open,
`core/WorktreeOverview` reads one worktree after another on a worker of its own, through the same `readReview` as the review window,
at least ten seconds apart and for no more than a twentieth of the time. `MainWindow::recordTests` writes the last complete configuration run
to `tests.json` in the project's checkpoint folder, which is how other windows and processes see it. An agent's `report_progress` note is
kept the same way in `progress.json`. `core/WorktreeCleanup` asks the user's own `gh` or `glab` for each branch's request, at most every two
minutes, and judges whether a worktree is finished. Git workers share access to their working directory by normalized path.
`runGitWorker` uses `ProcessTree` to stop delegated index writers on read cancellation, read timeout or excessive
output before releasing the folder lock. Windows can restrict job assignment. In that case only the launcher is stopped.
`removeWorktree` waits on the worker thread for that folder's subprocesses to exit. New workers cannot enter the folder until removal
finishes. This prevents Windows from keeping the directory open during deletion. Both single and batch removal check the current worktree
record, including its branch and commit, before detaching junctions. Git on Windows could otherwise follow a junction outside the worktree.
`ProjectInstance::openProjects` reads project registrations in this settings directory, checking lock owners against their start times.
When the worktree or a project beneath it has an editor window or a recognized agent, both removal commands leave the folder alone.
For batch cleanup, `WorktreeCleanupDialog` offers a fresh listing without carrying over ticks. A worker checks again for active agents,
verified local merges and ignored files. The dialog keeps a digest of unique ignored entries. It covers names, sizes, modification times
and the contents of files up to 4 MiB within a 16 MiB total. It includes nested files beyond the 200 paths displayed.
Before deleting a branch, the worker checks for a new checkout and asks Git to compare the expected commit when deleting the ref.
These checks coordinate this editor's workers. Other processes can still change the repository between Git calls. Reviewing another worktree
uses the window that has it open, in this process or, through `ProjectInstance::handOver`, in another one. The status is read with `--ignore-submodules=dirty`, so a
submodule is a change only when its commit moved; rolling it back also runs `git submodule update` without `--force`. Submodules
are never updated automatically after a pull. In a linked worktree `.git` is a file, so only `GitRepository::gitDir()` may be
used to find Git's own files.

**Extra language servers, Run Anything, structural search and requirements.** `LspManager` keeps one
primary and a list of extra servers per language. The editor takes a registry snapshot and runs
`resolveProviders` on a worker to find extra servers and deduplicate commands. Switching projects
cancels pending discovery. The manager accepts a diagnostic batch only while its server, document
version and publication are current. `LinterLsp` sends each fix back to the server that offered it.
Run Anything (`core/RunAnything`, `RunAnythingPopup`) turns Python command lines
into ad-hoc run configurations and runs anything else through `planLaunch` without a shell.
`DoubleTapFilter` connects double Ctrl to Run Anything and double Shift to Search Everywhere. Each filter has its own
`DoubleTapDetector`. Qt can deliver a shortcut without a key press, so shortcut events also cancel a tap.
`syntax/StructuralSearch` copies the Tree-sitter trees of a `$var$` template and of each file into plain
trees so project scope runs on a worker, and replacements go through `ReplaceJob`. `core/Requirements`
parses requirements files and pyproject dependencies with PEP 440/508 comparisons; `RequirementsInspector`
reads the interpreter's packages with one asynchronous snippet and adds its warnings beside the language
servers' diagnostics.

**Tray, inline values, HTTP Client, rebase and fixtures.** `TrayIcon` owns one `QSystemTrayIcon` for
the process and turns run, test, task, debugger and agent events into rate-limited notifications
(`core/SystemNotifications`). Tray Quit lets modal dialogs cancel first. It then closes registered
editor windows before any remaining windows so a floating tool cannot close ahead of the session save.
`InlineDebugValuesController` paints `name: value` after line ends from the
Locals the Debug window already loaded (`core/InlineDebugValues` picks the names per line). The HTTP Client
parses `.http` files in `core/HttpRequests` and runs curl with an argument list and the body on stdin, so
the editor still links no network module; history lives under the config folder. Requests are filled in one at a
time just before they are sent, because `core/HttpHandlers` may have kept values from the response before. It reads
a fixed set of statements, runs nothing of a script it does not fully understand, and its values stay in the
panel's memory: notes and history name variables only. Interactive rebase
(`core/GitRebase`, `GitRebaseFlow`) writes its own todo and message files in the git directory and replaces
git's todo through a builtin-only sequence editor, so no editor ever opens. `syntax/PytestFixtures`
indexes fixtures with Tree-sitter; `PytestFixtureAssist` answers definition, hover, completion and usages
before or beside the language server.

**Notifications, frameworks, toolbar widgets and process trees.** `NotificationCenter` (one per window,
found with `NotificationCenter::of`) keeps the log from `core/Notifications`, shows balloons and feeds the
Notifications tool window and the status bar bell; callers fall back to the status bar when no centre
exists. `core/FrameworkRun` builds the Django, Flask and FastAPI commands and detects them on a worker.
`MainToolbarWidgets` reuse `GitIntegration`'s operations and the status it already reads. `ConsoleProcess`
puts each run in a `ProcessTree` (a Job Object on Windows, a new session elsewhere) so Stop ends the
children a reloader started.

**Tool choices and responsiveness.** New Project and Create .venv share `newProject/environmentTool`
(automatic, venv, uv, virtualenv, conda/mamba; programs found on a worker, conda's version from the base
interpreter); `Interpreter` also treats an environment root holding `python.exe` as a conda env (PATH gains
`Library/bin` and `Scripts`). Terminal shells (pwsh, powershell, cmd, Git Bash, WSL) are detected on a worker
for the settings combo and the Terminal tab's ▾ menu. Push without an upstream lists remotes asynchronously and
asks when there are several. TODO words come from `todo/words` (literal, whole word, at most 32). Find counts
and highlights synchronously up to 200,000 characters and otherwise on a worker after a 150 ms pause, dropping
stale results and highlighting at most 2,000 matches. Git Log loads details 150 ms after the selection settles;
the welcome page checks recent folders on a worker and greys out missing ones; Save as PNG paints a copied
`DiagramDrawing` on a worker; the fold column scales with the editor font. Python setup questions wait for
discovery asynchronously instead of a nested event loop, and opening or closing a project goes through
`leaveProject`, which stops runs (after asking), closes terminals and resets Git, bookmarks and breakpoints.
`closeProject` changes the working directory to the user's home. If access fails, it tries the executable's
folder and then the temporary directory. New terminals use the process's resulting directory.

**Notebook widgets.** The kernel bridge forwards `comm_open`, `comm_msg` and `comm_close` for the
`jupyter.widget` target as `{"comm": …}` lines, also while the kernel is idle so callbacks after a cell
are seen, and sends the editor's `comm_msg` back on the shell channel. `NotebookKernel` now reads one
packet per line and keeps their order when a large one is parsed on a worker. `core/NotebookWidgets`
keeps the models: `update` changes values or, for `children` and `outputs`, the structure, and
`echo_update` (the kernel confirming our own change) is stored without redrawing, so a slider being
dragged is not rebuilt. `ui/NotebookWidgetView` draws the views found in the current cell's
`application/vnd.jupyter.widget-view+json` outputs with native controls, refreshes a single control on a
value change, and sends user changes as `update` and button clicks as `custom` click events. HTML widgets
show text only. Widgets with their own JavaScript get Open Interactive View when `webview/JEditorWidgets.exe` is
installed. That helper is the only program linking Qt WebEngine and WebChannel, lives with its WebEngine
files in its own `webview` folder (about 240 MB) and starts on first use, so the editor never loads it. The
kernel exports the widget's manager state with `ipywidgets.embed.embed_data`; the helper's page runs the
`@jupyter-widgets/html-manager` 1.0.15 AMD bundle and require.js 2.3.4, both downloaded at build time with
pinned SHA-256 and embedded, and loads custom modules such as bqplot from jsDelivr. After `set_state` each
model gets a comm whose messages, binary buffers included as base64, go through `WidgetHostClient` to the
kernel, and kernel comm messages are forwarded back. Links open in the system browser. CMake builds the helper
only when Qt WebEngine is installed. Widgets with their own JavaScript also get an Open in Browser button: the kernel
runs a silent, history-free helper (`runSilently`) that calls `ipywidgets.embed.embed_minimal_html` for that
model id (hexadecimal only) into the temporary folder, and the page opens in the system browser.

**Local line completion.** Tools › Complete Line Locally learns `core/LineModel` from the project's `.py`
files on a worker the first time it is used (at most 5,000 files and 16 MiB) and relearns after ten minutes.
Tokens get integer ids (60,000 at most); each context of one to three tokens is a 64-bit hash that keeps its
four most frequent next tokens with Misra–Gries counters, so the model stays under about 25 MB with
200,000 contexts. Completion backs off from three tokens to two, needs a context seen at least twice and a
next token with at least 40 % of it, stops at the end of the line, and joins tokens with Python spacing.

**Images and media.** `openFile` sends images to `ImageViewer` and audio and video to `MediaPlayerClient`
before anything is read as text. The viewer decodes with `QImageReader` on a worker, asks the decoder to
scale anything over 4096 pixels per side instead of decoding it whole, rasterizes SVG at twice its size for
sharp zoom, and plays GIFs with `QMovie` in `CacheNone` mode; closing the tab frees the image. A review shows an image that
changed with `ImageComparison`, two viewers that read the versions from Git's objects. The editor
package now ships the image format plugins (SVG bringing Qt6Svg, PDF still excluded), which Qt loads only for
a matching file. `JEditorMedia` links Qt Multimedia and FFmpeg in its own `media` folder (about 48 MB), starts
with the first media file, opens one window per file from `{"open": path}` lines and exits when the editor
closes its input; without it the file goes to the system's default program.

**Settings sync and performance scripts.** Sync Settings Automatically runs `syncSettingsRepository` on a
worker shortly after start and every ten minutes: it pulls (a remote with no branch counts as empty), hashes
the local and the repository's settings export and compares both with the hash stored after the last sync.
Only-remote changes are written and applied without a dialog, only-local changes are pushed, both-changed keeps
and pushes the local settings, and a computer without a stored hash adopts the repository. Help › Run Performance
Script parses `core/PerfScript` and `ui/PerfRunner` runs each step in the real window, typing with real key
events, triggering actions by menu text and polling `BackgroundTasks` for `%waitForBackground`, and records the
wall time and `currentMemoryUsage()` after each step.

**Local model completion.** Complete Line with Local Model posts fill-in-the-middle requests (`prompt`
and `suffix`, stop at the end of the line, 128 tokens) to Ollama's `/api/generate` or an OpenAI-compatible
`/v1/completions` through the system `curl.exe` with `--noproxy *`, so the editor still loads no network
module. `core/LocalModel` accepts only `localhost`, `127.0.0.0/8` and `::1`, checked without QtNetwork. The
answer is inserted and selected like Complete Line with AI.

**AI agent mode.** With Agent mode ticked the request carries five client tools (`core/AgentTools`):
`read_file`, `list_files` and `search_text` reuse the MCP server's handlers, and `edit_file` (one exact,
unique replacement) and `create_file` change files. Tools use `eager_input_streaming`; `ClaudeStream`
assembles each `input_json_delta` and marks a call whose JSON is incomplete or not an object, and every
input is checked against its schema before it runs. Tools run only on a `tool_use` stop, one at a time,
and the results go back in one user turn; a loop stops after 30 rounds. `MainWindow::runAgentTool` shows
each edit in a Review dialog (Reject is the default), applies an approved edit to the editor buffer as one
undoable change without saving, refuses hidden paths such as `.git` and paths leaving the project through
a link, and writes new files through `QSaveFile` on a worker. A failure, refusal or Stop truncates the
history back to the question, so no tool call is left without a result.

**Application icon.** `runApplication` sets an explicit AppUserModelID before any window exists, so
a `python -m jeditor_native` launch is not grouped under `python.exe` on the taskbar. It then sets
the window icon from PNG copies of `exe/JEditorNative.ico` (`ui/appicon/`); the release has no
image-format plugin to read `.ico` or SVG. The Nuitka build still embeds the `.ico` in the executable.

**Language features.** `EditorLsp` sends requests through `LspClient::request(method, params,
context, handler)`; the handler is dropped if `context` (the tab) is gone. Workspace edits — from
rename, code actions or the server's `workspace/applyEdit` — go to `ReplaceJob`. Unsupported resource
operations and non-local URI edits are rejected. The server receives the outcome only after files finish.
Workers validate UTF-16 ranges, preserve UTF-8 BOMs and original line endings and recheck hashes before
committing. The GUI checks the editor identity, text revision and any specified LSP version before
making an undoable change. Commits are atomic per file.
Whole-document formatting (`EditorLsp::format` and `formatWithTool`) always ends with
`formattingFinished(changed)`, also when nothing could start. Reformat on save uses it: `MainWindow::saveWithActions`
starts the built-in formatter and a `FormatThenSave` waiter saves on that signal (queued) or after 35 seconds, so an
explicit save is never lost. Plugin formatters do not report an end and are not run on save.

**Run and debug.** A `RunConfig` (script, module or pytest; `.env`; parameters) becomes a
`RunCommand` (`buildRunCommand`, adding content and source roots to `PYTHONPATH`, plus the Plots
backend environment). `RunPanel` runs it in a tab per configuration with ANSI colours, `\r`
handling and stdin; pytest configurations also feed `TestsPanel` through JUnit XML. Debugging maps the
same configuration to a `DebugLaunch` for `DebugSession` (debugpy adapter over DAP, or attach).

**Run and test output.** Each launch has its own `ConsoleProcess`. One Qt event loop outside the GUI
handles command startup, input, exit, UTF-8 decoding, ANSI and progress lines for all consoles. A bounded
queue retains recent output on overload and posts at most one wake-up. `ConsoleOutput` consumes small
batches and limits visible history by characters as well as lines. Each test configuration has a separate
tab and result file. Workers stream JUnit XML and filter all cases. The view inserts 128 tests at a time,
in pages of 4,096. Services and the task menu can independently cancel runs and tests. A shared temporary
directory lease keeps each report alive through process shutdown and background reading.

**Coverage.** A `CoverageRun` observes one exact process and owns a fresh data file, including on rerun.
The exporter uses the selected interpreter and environment. A worker reads up to 8 MiB of JSON and builds
an indexed tree of up to 50,000 rows and a bounded map of gutter marks. The active `CoverageTreeModel`
only formats requested cells. The panel retains the four most recent configurations and switches marks
with the selection. A project switch retires outstanding jobs and clears the reports.

**Inspections.** `InspectionRunner` starts one cancellable worker with a private event loop for local
Python analysis and any requested Ruff or Pyright processes. It reads a ready file index or scans on
the worker. Current-file checks use an editor snapshot when supported. Cancellation or an intervening
edit invalidates the result. The Problems panel navigates file and notebook cell positions.

**Terminal.** `TerminalPanel` starts shells lazily through `PtyProcess` (ConPTY on Windows; on Linux
`posix_openpt` + `fork`/`execve` from the argument list with one `poll()` loop, pidfd exit detection,
`TIOCSWINSZ` resize and SIGHUP then SIGKILL on stop; `$SHELL` else `/bin/bash`; the
project's venv activated). Each session coordinates resize and termination off the UI thread. A reader
feeds `VtScreen` and publishes coalesced snapshots with shared immutable scrollback. Rows remember
whether they wrapped automatically (a wide character that did not fit leaves a `kCellWrapPad` cell), so a
width change rewraps the normal screen and scrollback with `TerminalReflow`; mouse and focus reports
are encoded by the pure functions in `TerminalMouse`. A separate writer
drains a bounded input queue so a child waiting on output cannot block typing or closing a tab. Retired
sessions have their own generation and are joined at application exit. The child receives its own
pseudoconsole handles even when the launcher redirects its standard streams.

**Appearance.** Feather is the default theme for new profiles. `ThemeManager` owns the UI theme, the editor colour
scheme, the widget style wrapped in `AdaptiveStyle` (sizes derived from the UI font) and the fonts; widgets read
colours at paint time or refresh on `themeChanged` / `editorFontChanged`. A theme gives six base colours;
`core/UiTones` derives every other tone (borders, hover, controls, status colours) with a checked contrast, so plugin
themes get the whole look. Over Fusion, `AdaptiveStyle` hands painting to `FlatPainter` / `FlatControls`; other base
styles keep their own painting. `Icons` is the only source of interface icons: line paths in `IconPaths` on a 24×24
grid, drawn at run time in a theme tone, so no image files ship. File icons come from `core/FileKinds`.

**Main window layout.** One header row (the `RunToolbar` tool bar) holds ☰, the project and branch widgets, the run controls, search and
settings. `MainMenuBar` folds to zero height, stays visible so its shortcuts and mnemonics work, and opens over the
left of the header, up to the run configuration, with menus that do not fit behind »; it takes its own row by setting and on
the welcome screen. While open it hides its unchanged size from `QMenuBar`, which would otherwise ask for a new main window
layout each time and never come to rest. `ToolWindows` owns the two icon stripes and registers one
`QDockWidget` per tool. `addPanel(id, …)` wraps a panel in a `ToolDock` named from the stable id.
`addDock(id, …)` registers an existing dock. `link(id, …)` connects the menu action that can create a tool
on first use. `QMainWindow` saves the dock positions, tab groups, visibility and floating geometry.
At startup `MainWindow` checks whether a project will open. When the saved layout includes an open
Agents panel, it creates the dock before `restoreState` so Qt knows which tab was selected. Welcome
and closed panels still use lazy creation. Restore the dock layout before `restoreGeometry`. Otherwise
Qt can replay a maximized or full-screen layout on first show, losing a late dock or referring to a
dock entry that changed when the project applied its own position. For a maximized or full-screen project,
`InitialDockLayout` lets Qt fit the saved sizes on the first visible resize or paint. This keeps the
normal window's smaller dimensions from permanently shrinking wide docks. The filter then removes itself.
Screens smaller than the layout minimum use the normal order so the platform can fit the window last.
A floating `ToolDock` waits for its main window to be visible and out of the minimized state.
It hides with that window, while an explicit close cancels the pending show. On exit with a hidden
or minimized window, `window/deferredDocks` lists tools waiting for the window to return. This lets
the editor reopen them even though Qt recorded them as hidden. The Agents panel uses its requested
open state because the editor creates it later, when opening the project.
A tool created after startup calls `restoreDockWidget` when first opened. Without a saved position, it
joins a tab group on its default side. `core/ToolWindowLayout` defines stripe order, side and pinning.
The stripe menu saves overrides under `window/toolWindows`. Moving a panel into an editor tab hides its
dock and keeps the live widget. A floating dock returns to its slot before Qt saves the empty dock.
`takeBack` returns the panel to that dock. `ToolDock` and `IslandFrame` paint
the rounded panels. `TabPageRow` puts the find bar between a tab row and its pages and follows the active split group.

**Plugin discovery.** After QApplication starts, a worker builds the registries, translated labels and
appearance catalogue before the first document opens. Marketplace refreshes validate a staged clone.
Install and removal jobs share a serial queue and publish fresh snapshots after a successful swap.

**Editor analysis.** Spelling, embedded languages and Code Vision share cancellable snapshots.
A tab or caret change invalidates pending editing actions. A Code Vision header does not alter the text.
Split views share a single queue of reference requests. Each response must match the active server
session and document. Usage counts exclude the definition even when Find Usages includes declarations.

**Tool tabs.** Moving a tool between the bottom dock and the editor reparents the existing widget.
`MainWindow` keeps the original tool order so closing a lifted tab returns it to the dock. A terminal
or debugger keeps its session. The editor list, save prompts and tab limit only count code documents.
A quick action captures its current panel and rejects a selection if that panel has since changed.

**Memory readout.** Windows process enumeration and working set reads run in a worker. The status bar
shows decimal MB for the editor and its accessible descendants. Parent creation times exclude stale
process IDs. Shared pages can occur in more than one working set. The tooltip reports the breakdown
and any inaccessible process. Other systems fall back to the editor counter when available.

**Process lifetimes.** A disappearing tab or dialog hands a running child to `retireProcess`, disconnecting
callbacks to the old owner before a nonblocking kill. The event loop collects the finished child. A
failed launch must leave both Run and Tests in the stopped state, including a synchronous Windows failure.

**Protocol I/O.** `RpcProcess` owns a separate session for each language server or debug adapter. A
shared background event loop launches and stops the child, frames JSON messages and dispatches replies
to the owning client. Timers belong to the initiating session. Closing a project never joins the I/O
thread. The process-wide I/O loops are joined when the application is destroyed.

**Background jobs.** `BackgroundTasks` registers a job with an owner, progress and an individual cancellation
callback. The status bar `TaskIndicator` lists active jobs. A new scan invalidates the previous generation.
`ReplaceJob` prepares changes using open document revisions or disk fingerprints. It applies undoable editor
changes on the GUI thread and sends checked atomic file writes to workers. Opening a document invalidates a
pending disk write to that path. Cancellation leaves already committed changes in place.

**Run preparation.** A two-worker pool reads shared run configurations, resolves interpreters and
packages, loads environment files and initialises the optional Matplotlib backend. Run, Debug and
Coverage use the same prepared command. A project change cancels pending launches even if the user
switches back immediately. An unreadable environment file or one exceeding 1 MiB prevents launch.
The initial PyCharm import recognises `.idea/workspace.xml`, `.idea/runConfigurations/*.xml` and
`.run/*.run.xml`. It reads up to 8 MiB per file, 16 MiB in total and 512 files or configurations.

**Test reruns.** A private temporary directory holds each report and the UTF-8 target list.
A small pytest hook records the effective root without overriding project configuration. During
streaming XML import a worker maps paths back to the launch directory, reconstructs class and
method selectors and stores failed IDs only once. Selected and failed reruns pass their target
file to pytest or the bundled unittest and doctest runner. Report paths and filter jobs belong to
one console, so switching to a different run cannot redirect a pending operation.

**Workflow checks.** `WorkflowCheckPlan` expands local before-launch tasks on a worker and builds a
read-only preview. Module discovery checks both the opened project path and its canonical spelling,
then verifies that every sampled file resolves inside the canonical root. `WorkflowChecks` keeps slot
choices and report references in the owning window.
Confirmation requests a saved attempt. `WorkflowCheckJob` then rechecks the configuration, executables,
scripts, mapped tests and saved tree before each launch and after completion. Local commands use
`ConsoleProcess`. Test checks use the exact session in `TestsPanel`. An ordered check looks up nodes in
its own full pytest report and uses `SequenceRuns::review` for the failure, rerun, changes and counterexamples.
Only a later full run authorized for the same step can complete its proof. Reopening clears the local authority.

**Profiler and charts.** The Tools and Run menus instantiate their panels lazily. Profiling starts
the project interpreter with the profiler chosen in Run › Profile With (`profile/profiler`: cProfile, yappi wall
or CPU clock, pyinstrument). `ProfileRunner.py` converts each into one version-2 report; sampled reports
(pyinstrument) carry no call counts and the Calls column is hidden. A missing profiler is checked on a worker
and offered for install. A worker accepts a bounded JSON report (2 MiB, 1,200 functions
and 4,800 call edges). Benchmarking requires confirmation and launches 2 to 10 separate processes,
timing each from startup to exit. The CSV/TSV reader accepts 2 MiB, 20,000 rows, 64 columns and
120,000 cells. Sampling preserves extrema in at most 1,200 displayed points. Charts use QPainter.

**Several debugged processes.** `DebugSession` keeps one `DebugTarget` (a `DapClient` and its stop state) per process. The
first is the program. With `subProcess` on, debugpy holds every Python child until a client attaches and announces it with
`debugpyAttach`; `DebugTargets.cpp` answers with a new connection to the given port. The editor has no sockets, so
`core/DebugBridge` runs a few lines of Python that join a process's pipes to the port. Attach to Process uses the same bridge.
Breakpoints go to every process. One process is on screen at a time: another that stops waits in the thread list and is shown
when the first continues, or when a step has not stopped after 700 ms. Turning **Debug Child Processes** off cannot simply
turn `subProcess` off where fork exists: a forked child inherits the breakpoints but no debugger that would resume it, so the
program hangs. There `releaseChild` attaches to each child and disconnects at once. Remote sessions keep child processes off,
because their single SSH connection carries one DAP stream; `RemoteBridge.py` removes the tracing in each forked child instead.

**JavaScript debugging.** A Node.js process (`debug/nodeExecutable`, else `node` from absolute PATH entries
outside the project; Run › Node.js Interpreter…) runs a bundled adapter written to a private temporary folder
created by this process, named by content hash and verified on a worker before each start (the 25 KB script
no longer rides on the command line, and `require` cannot resolve from the project). The adapter translates between DAP and
the inspector protocol over a local WebSocket. It starts only on an explicit Run action. It launches
a Node.js script or attaches to a specified Chrome page on loopback. The Chrome target must have
a local origin or a file inside the open project. The adapter handles the main thread only. Python
and JavaScript share the Debug panel. The DAP inbox bounds pending output independently of control
messages, so a print loop cannot displace a breakpoint event.

**Markdown and notebook previews.** Two low-priority workers share the layout work. Each pane
allows one render in flight and keeps only the most recent pending input. Markdown limits a snapshot
to 256 Ki UTF-16 code units and 20,000 lines. Images must resolve inside the document folder, with a
budget of 12 requests, 4 MiB per file and 4 million decoded pixels overall. For large documents a
read-only layout forwards painting and hit testing to the prepared text document. This preserves
selection and scroll position on resize without repeating the whole layout when attaching the view.
A hidden pane releases its large preview immediately.
Notebook outputs prefer PNG, then HTML, then plain text. HTML is limited to 256 KiB per output and
512 KiB per cell, and `<script>` and `<style>` blocks are removed before layout. The output document
never loads resources, and links do not open. A cell's `input()` reaches the editor through the
bridge's stdin channel; the reply is limited to 64 Ki characters, and cancelling sends an empty line.

**Plots.** A serial worker holds the temporary directory alive while it scans files, decodes and
scales previews, deletes expired plots and saves copies. Resize events coalesce and only the current
request may replace the visible pixmap. The newest 50 plots are kept. A PNG can contain up to
8 megapixels (8,192 pixels per side) in at most 16 MiB. Export validates the source again and uses
an atomic file replacement, preserving the destination if the source has changed to an invalid PNG.

**JSON and JSONC.** A single reader validates local formatting input, collects symbols and folds
for JEditorDocs and builds source ranges for JSONPath. Validation walks the source without a DOM.
The document server retains up to 4,096 keys and 4,096 multiline folds. It displays decoded key names
and uses the original UTF-16 span for navigation, including escapes and duplicate keys. Queries use a
preorder index with sibling and subtree boundaries on demand. The depth limit is 128. The JSONPath
panel cancels queries on a source or expression change. A query accepts 4 Mi UTF-16 units, 200,000
values, a 2,048-unit expression and at most 1,000 results. It returns no partial matches after
cancellation or an error. Decimal filters compare the original digits without conversion to double.

**Formatting.** A cancellable job handles the server response, local JSON formatter or a Python formatter
CLI (`format/python`: ruff, black, autopep8 or yapf, stdin to stdout, from the project venv first).
It observes the shared mirror for edits in any split and invalidates replies on a rename or server
session change. Formatting workers validate the whole edit set before replacing a buffer. Ruff shares
two process slots and the bounded output reader with plugin commands. Full replacements at 128 Ki
UTF-16 units enter the large document path and are applied in slices with one undo step.

**Remote hosts.** A project can store up to 32 SSH or Docker profiles. A local CLI starts a short
Python helper in the remote directory. The helper takes a structured request on stdin and uses
descriptor-relative file operations on POSIX. Jobs check both the selected root and the active
buffer before copying. The UI requests confirmation before transfers and execution. Each job
owns its CLI process. Cancelling a script started from this window stops that process, but the remote script may continue.

**Tool output.** Opening the scratch picker schedules a file scan. The picker retains the 10,000 most
recent entries and formats only visible rows. A new scratch reserves its empty filename with exclusive
creation. Text export reads short slices from the live Qt model or document. An isolated I/O thread
encodes one slice at a time and commits a QSaveFile. A model change, cancellation or closing the source
during collection discards the incomplete export.

**Indexing and search.** Workers receive immutable path lists and cancellation flags. Rebuilding an index or
replacing a query detaches the previous watcher without waiting for disk I/O. Project changes clear pending
searches and previews. File masks are compiled once per query on the worker. Long-line previews keep a
bounded excerpt and the original UTF-16 position for navigation. Quick Open shares file and symbol
snapshots through `QuickSource`. Large lists are ranked on a worker using a heap bounded to 300 hits.
Only selected rows need absolute paths, widgets or action payloads. Edits cancel obsolete rankings,
and remote symbol and project text responses must match the exact query revision. `UsageSearch`
resolves references and previews on a worker, preferring the document mirrors for open files. It
retains only snippets when scanning disk files. Both the Usages tree and quick popup use this service.
Keyboard handling for the grouping and filtering menus is local to the Usages tree.

**Large files and history.** From 128 KiB, two background readers resolve EditorConfig before decoding
files and computing line hashes. Smaller files discover rules separately and retain any subsequent edit,
encoding change or line separator selection.
`LargeFileEditor` applies bounded text slices, yielding to the event loop between them. The shared
64 MiB estimate for editable large documents counts text, byte buffers and line blocks. Inputs over
4 MiB, 100,000 lines, 32,768 columns or the available budget use read-only pages. The retry action
keeps the source location. Save All resumes dependent actions only after successful saves in the same
workspace. Growing files switch to the same reader on reload. Editor buffers reaching 131,072
UTF-16 units switch on save. The transition closes document language services and Git markers
in all splits before applying large edits, and they come back once the text is complete if it has at most
`kLanguageFeatureChars` (1 MiB) and is not paged. For documents above 128 Ki characters `SyntaxTree` parses in
8 ms slices between events: `tree()` may meanwhile be the previous tree moved along with the edits, `isParsing()`
says so, and code that acts on exact positions calls `completeTree()`, which finishes first. Above 1,000 lines
`TreeSitterHighlighter` colours in slices too. A cancelled read restores the previous state. A Windows
sharing conflict at commit retries on a worker and rechecks the disk version before every attempt.
A separate serial queue stores, prunes and reads local history in save order. A large restore
computes one Unicode-safe replacement range on a worker and joins the GUI slices into one undo
entry. Restored content is unsaved and retains the original disk fingerprint.

**Notebook and database tools.** Opening an nbformat 4 file routes to `NotebookWindow` before text
loading. The central cell editor reuses its document. The cell list and cell output have separate docks,
with interactive widgets above the output. The View menu reopens either dock. Closing the notebook saves
the layout under `notebook/windowState` for the next notebook window. The file model retains unknown JSON fields.
Load and save run on workers. Explicit execution starts a per-window Python kernel bridge. Cells share
that kernel until it is stopped. The database tool is constructed on demand. Each console owns its
own `DatabaseRunner` and a short-lived isolated Python process for a request. This process embeds
`DatabaseBridge.py`, uses sqlite3, psycopg or PyMySQL (dialect-specific SQL from one dispatch table; remote
MySQL requires verified TLS; read-only runs accept only read statements), and returns bounded results. Parsing and CSV export run
on workers. Connection settings exclude passwords.

**File comparison.** `CompareDialog` reads snapshots and compares folder content hashes on workers.
`DiffView` stages text edits in a draft and verifies the source revision before applying a single
undoable editor change. Directory copies verify snapshots at both ends and use atomic replacement
per file. Cancellation prevents subsequent copies and preserves completed ones. Oversized, binary and
ambiguous comparisons cannot drive a text-hunk rollback.

**Project layout and changes.** `ProjectLayout` is a value snapshot used by `FileIndex`, the structure settings,
the project tree and Python run/debug. Exclusions win over nested marks. Each file is indexed once. Until the user marks a folder
here, `ProjectLayout::load` takes the exclusions from PyCharm's `.iml` file. `MainWindowExclusions` offers to exclude folders that
hold 5,000 files or more and that Git ignores (`core/CrowdedFolders`). LSP clients
notify supporting servers of workspace-folder changes or restart and replay their document snapshots.
`ProjectFileChange` validates paths and links on a serial worker. Its result belongs to one project generation.
The Commit panel stores `ChangeLists` independently from Git. `GitCommit` builds a private index, checks
the staged content and rechecks the branch before synchronizing the user's index.
`RefactorJobs` captures an immutable preview. `RefactorPlan` checks disk versions and guarded rollback on a
worker. Only open-buffer revisions that survived validation can be applied on the GUI thread.

**Python builds.** Ctrl+F9 resumes after Save All. `InspectionRunner` scans a fresh layout and
runs the bundled `PythonBuild.py` under the selected isolated interpreter. It writes checked-hash
bytecode under the application's configuration directory, keyed by interpreter and source path.
It does not import project modules. The worker sends bounded UTF-16 diagnostics to Problems.

**Python navigation.** The UI snapshots open document mirrors and the last complete file index.
`PythonRelations` parses source in a cancellable job and resolves imported classes by qualified name.
It links the nearest method per inheritance branch, breaks cycles and prefers .py implementations.
The hierarchy expands from that immutable result. A cursor, revision, editor or workspace change
invalidates pending navigation. Ctrl+U can ask the language server about an external base.
The Alt+Home picker lists one directory at a time on a worker. Its file tab reads a copied Tree-sitter
tree paired with the same buffer revision. Closing the picker cancels pending directory reads.

Local pytest runs record bounded collection, deselection, start, phase and finish events next to the temporary
JUnit report. A case filter from project settings leaves the observed order usable but prevents a full pass.
`CaseSequence` reconciles node occurrences with report indices. `SequenceTrial` compares requested and actual
orders, saved versions, conditions and failure locations. `TestsPanel` owns `SequenceRuns` for one project window.
A trial uses an ordered subset and an independent session. It never updates a handoff's target evidence or
coverage. The window retains 20 summaries with up to two pins. Drafts refer to a local session number and
require another version check before paste. Switching projects discards pending callbacks and summaries.

`SequencePackage` defines the optional `jeditor-sequence/1` attachment. Its independent ID, canonical content
digest, original handoff ID and digest, and criterion ID identify an observation. The format permits three
orders of up to 50 steps and 64 KiB total. Targets are one-based on disk. Each name is an alias or a full
project-relative pytest node. `loadSequenceFiles` reads only the selected sequence and optional handoff
on a worker. It identifies the sequence by decoding its contents and checks the handoff against the project.
`SequenceTransfer` accepts a pair through the file picker or a local copy drop. It checks any required
criterion before replacing the preview. A failed selection leaves the old preview disabled for trial
preparation. A new attachment clears the previous aliases. The user can inspect the task, scope and tests,
resolve the whole order against one local report and prepare a trial after a final check of both files. Reply v1 stores the observation as plain text. No code reads execution
instructions from a reply.

`SequenceDebug` checks local files, control and the saved tree before requesting a breakpoint. The launched
pytest process reports its current step through the session directory. `SharedDebug` reads only expanded
values selected by the user. Its two-stop comparison expires when the debugger ends.

## 5. Extension points

The PyCharm comparison these features follow is in `docs/pycharm-feature-map.md` and
`docs/pycharm-inspections.md`; `JEDITOR_DUMP_ACTIONS=<file>` regenerates the action list it is based on.


- **Plugins** (`docs/plugins.md`): a folder with `plugin.json` adds languages (extensions, comments,
  servers, regex rules, TextMate or a Tree-sitter grammar DLL), translations, themes, colour schemes and
  live templates. The TextMate importer copies inspected grammar files to a plugin and keeps any
  existing language's server. Two syntax workers share immutable compiled grammars through a weak
  cache. A scan consumes a UTF-16 snapshot and returns token styles and an optional native syntax
  tree. The editor checks the revision and installs the result in short batches. Template files load
  lazily on the plugin I/O pool. Format 2 adds commands, formatters, file templates, settings and second
  language servers. The marketplace installs plugins from a git repository's `index.json` (default:
  the private `Jeffrey-Plugin-Repos/JEditorNative_Plugins`).
- `LspManager` checks the explicit `lsp/<language id>` command first. Windows releases then use
  `servers/ty.exe server` for Python. For other languages and source builds, active
  `primaryLanguageServers` contributions precede the language definition's `servers` list.
  A Python server learns the project's interpreter from the `workspace/configuration` answer
  (`pythonServerConfiguration`) and is restarted by `refreshPythonInterpreter()` when it changes.
  `languageServers` adds a separate diagnostics provider. The packaged app leaves Ruff off until selected.
  The language server starts when its first matching document opens.
- Colour schemes: `.icls` or JSON in the user `colors` folder (`docs/color-schemes.md`).
- Shortcuts: `keymap/<Action>` settings, edited on the Keymap settings page.
- Settings: implement a `SettingsPage` and add it in `MainWindow::showSettings`.
- Tool windows: add the id, side and pinning to `core/ToolWindowLayout`, its icon in `ToolWindows`, then call
  `addPanel` and `link`.
- Icons: append to `IconId` and add the matching path in `IconPaths.cpp`; the two lists share one order.

## 6. Cross-project contracts

The marketplace repository uses the format 2 fields documented in `docs/plugins.md`.
The Windows packaging script checks the pinned ty wheel against its SHA-256 digest and
ships the server and license under `servers/`. The build cache lives in `build/servers/`.

- Tree-sitter 0.27.3 C API and tree-sitter-python 0.25.0's `queries/highlights.scm`, pinned in
  `cmake/Dependencies.cmake`; plugin grammar DLLs must use ABI 13–15.
- libyaml 0.2.5 supplies the static event reader for workflow imports. Its license ships at
  `:/licenses/libyaml/License`. MCP-only builds omit the reader.
- Qt 6.10 (Core, Gui, Widgets, Concurrent, Test); `windeployqt` for the runtime.
- CPython's stable ABI from 3.11, and `python3.dll` beside the executable in Nuitka builds.
- Nuitka 4.4 picking up `_core.pyd` and its DLLs through `--include-package=jeditor_native`.
- Any LSP 3.17 server speaking UTF-16 positions over stdio; debugpy's DAP adapter; git and pytest
  command lines; matplotlib's `module://` backend API for the Plots panel.
- PyCharm's `.idea/workspace.xml` run-configuration format and IntelliJ `.icls` colour schemes (read only).

JEditor (the PySide6 editor) and PyBreeze continue alongside this editor (decided 2026-12-22): they keep their own code and releases, and this project neither replaces them nor becomes a dependency of theirs.
