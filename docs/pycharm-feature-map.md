# PyCharm feature map

繁中摘要：這份對照表依 PyCharm Community 的原始碼（`JetBrains/intellij-community`，commit `a07a8c3`）整理：
平台與 Python 外掛註冊的 1120 個動作、預設鍵盤配置的 398 個快捷鍵、114 個 Python 檢查、41 個 Python 意圖動作，
以及工具視窗、執行組態類型與設定頁。每一項標出 JEditor Native 的對應功能；預設鍵盤配置的 398 個快捷鍵中，
原始盤點有 272 個按鍵相同、101 個由編輯器或清單處理、25 個待核對。按鍵相同只代表有綁定，
仍要核對作用範圍與實際行為。下表已另列後續實作。檢查的對應見 [pycharm-inspections.md](pycharm-inspections.md)。

How it was made: the action, keymap, intention and inspection registrations were read from a sparse
checkout of PyCharm Community's source (`platform/**/actions.xml`, `platform/platform-resources/src/keymaps/$default.xml`,
`python/**/resources/*.xml`, the message bundles). JEditor Native's actions come from the real build:
`JEDITOR_DUMP_ACTIONS=<file>` writes every menu action and its shortcuts, so the comparison below is
mechanical, not from memory. The user's own keymap ("Windows Proper Redo") wins where it differs:
`Ctrl+Y` redoes and Delete Line is unbound.

## Summary

| Area | PyCharm | JEditor Native |
| --- | --- | --- |
| Default keymap shortcuts | 398 | The baseline dump matched 272 keys and classified 101 contextual handlers and 25 gaps. The 2026-12-18 dump leaves one gap, the .NET NuGet window. Shared keys can invoke different commands. See the table for scope. |
| Python inspections | 114 | 25 local checks (12 enabled by default), a picker for 100 Ruff and 38 Pyright codes, and live diagnostics from ty. The [rule map](pycharm-inspections.md) describes overlap and gaps. |
| Python intentions (`Alt+Enter`) | 41 | 39 existing actions plus editable signature annotations (review object placeholders) and alias prompts for simple imports with server-provided highlights |
| Refactorings | Rename, Change Signature, Move, Copy, Safe Delete, Extract Method, Introduce Variable / Constant / Field / Parameter, Inline, Pull Members Up / Push Members Down, Make Function from Method, Convert to Python Package / Module | Rename via LSP, signature changes, move, copy, safe delete, extract, introduce and inline. Pull Up and Push Down support ordinary Python methods between resolvable parent and child classes, including across files with single inheritance. Type Migration targets explicit annotations and directly resolvable uses. Make Function retains a bound class alias. Module conversion requires a single-file package and absolute imports. |
| Run configurations | Python (script / module), Python tests (pytest, unittest, Nosetest, Twisted Trial, doctest), Python Docs, tox, Shell Script | Script, module, pytest, unittest, doctest, Python tests (autodetect), Nose, Trial, Sphinx docs and tox (Run console, modules installed separately). Shell scripts run with an explicit interpreter such as pwsh or bash. Debug, coverage and PyCharm XML import are unavailable for shell scripts. |
| Debugger | Breakpoints (conditions, hit counts, log, temporary), stepping incl. Smart Step Into, Run to Cursor, frames, variables, watches, Evaluate, exception breakpoints, attach to process | All of these through debugpy; Force Step Into / Over behave like Step Into / Over (debugpy cannot ignore justMyCode per request) |

## Tool windows

| PyCharm | JEditor Native |
| --- | --- |
| Project (`Alt+1`), Bookmarks (`Alt+2`), Find (`Alt+3`), Run (`Alt+4`), Debug (`Alt+5`), Problems (`Alt+6`), Structure (`Alt+7`), Git log (`Alt+9`), Commit (`Alt+0`), Terminal (`Alt+F12`), TODO, Python Console, Python Packages, Coverage, Tests | All present; Python Packages is Settings › Python Interpreter; Hierarchy, Plots, Usages and Log are extra windows |
| Services (`Alt+8`) | Run and test status, concurrent configurations, individual cancellation, edit configurations. A Docker page lists local containers grouped by Compose project and starts, stops, restarts or shows the last 500 log lines of a container or a whole project through the `docker` or `podman` CLI (the toolbar chooses Automatic, Docker or Podman). Images, Volumes and Networks tabs list those resources and remove one after confirmation; the built-in bridge, host and none networks stay. Compose Up and Compose Down run the project root's `compose.yaml` or `docker-compose.yml`, with confirmation before down. Tools › Deployment uploads changed project files or the current file to a Remote Interpreters host and can upload on save. A record of size and modification time per host decides what changed. The remote project folder must exist; folders below it are created. It uploads at most 500 files per run, each up to 4 MiB, and skips hidden files and links. SFTP or FTP servers without Python and remote-to-local sync are not supported. Move any bottom tool to the editor area with Alt+Shift+Enter. Closing the tab returns the live session to its dock. |
| Coverage | Background export, line and branch marks, folder summary and four recent configurations. Parallel runs have separate data files. The report preview accepts up to 8 MiB and 50,000 tree rows. |
| Database | Tools › Database opens separate SQLite, PostgreSQL and MySQL / MariaDB consoles. Browse schema and tables, query, cancel, export CSV and explicitly confirm writes. Diagram draws tables, columns, primary keys and foreign keys as an entity-relationship diagram. SQLite uses the Python standard library. PostgreSQL needs psycopg 3 and MySQL / MariaDB needs PyMySQL; remote MySQL hosts need a trusted TLS certificate. |
| Notebooks | File › New Jupyter Notebook or open an .ipynb. Edit nbformat 4 cells, run one or all in a persistent Python kernel, stop the kernel, view Markdown, text and PNGs. Requires jupyter_client and ipykernel to run. HTML outputs such as DataFrames render as static tables and text, with scripts, styles, links and external resources disabled. `input()` and `getpass()` in a cell open an input dialog, masked for passwords. Interactive widgets (ipywidgets) are drawn as native controls through the Jupyter comm protocol, without a browser engine: sliders, progress bars, number and text fields, text areas, checkboxes, toggle buttons, dropdowns, radio buttons, selects, buttons, labels, HTML (as text), HBox / VBox and Output; changes run the kernel's observers and callbacks. Widgets that bring their own JavaScript (bqplot, ipyleaflet maps and similar) show Open Interactive View, a separate `JEditorWidgets` window on Qt WebEngine whose models stay connected to the kernel, so selections, sliders and callbacks work as in JupyterLab; their JavaScript modules load from the jsDelivr CDN. Open in Browser shows a static snapshot in the system browser instead. |
| Remote hosts | Tools › Remote Hosts stores up to 32 SSH or Docker profiles per project. It browses the remote folder, copies files and runs the remote copy of a script through the local `ssh` or `docker` CLI after confirmation. Nothing uploads automatically. |
| Profiler, Charts | Run › Profile runs the project interpreter under cProfile, yappi (wall clock or CPU time) or pyinstrument (Run › Profile With) and shows functions and call edges; a missing profiler is offered for install. Benchmarking times 2 to 10 separate runs. Tools › Charts plots a CSV or TSV file. |
| JSONPath | Tools › JSONPath queries the current JSON or JSONC buffer, highlights results in the source and copies values exactly. |
| Diagrams | Tools › Show Diagram (`Ctrl+Alt+Shift+U`) draws a UML class diagram of the current Python file or its folder: fields, methods and inheritance, with bases outside the scope as dashed boxes. Module imports shows a folder's modules with their top-level classes and functions and dashed import arrows, or one module with the modules it imports and those that import it. Double-click opens a class or module. Zoom and Save as PNG are on the toolbar. Bases match by name, and imports are not resolved. A diagram covers 500 files and 300 classes. |
| Endpoints | View › Endpoints lists Flask and FastAPI route decorators and Django `path`/`re_path` entries with their methods and handlers, and opens the handler on double-click. It reads source only. Prefixes come from a `Blueprint` or `APIRouter` in the same file; Django `include()` and routers mounted elsewhere are not followed. The scan covers 20,000 Python files of up to 512 Ki UTF-16 units and lists at most 5,000 endpoints. |

## Navigation and change review

- Python method navigation uses a cancellable Tree-sitter scan of project files and unsaved buffers. It resolves
  explicit imports, aliases and the nearest override in each inheritance branch. It cannot infer dynamic bases,
  monkey patches or arbitrary re-exports. Related tests use file and symbol naming conventions.
- The Commit panel groups files and hunks into named changelists. Staging and committing a selection use a
  private Git index. Conflicting staged edits can prevent the operation. Review HEAD and the index if a concurrent
  change interrupts synchronization. Hunk selection is limited to 2 MiB and 2,000 hunks.
- Rope previews run in the project interpreter. Applying one validates the previewed file versions again.
  If a write fails, recovery attempts to restore only the versions written by that operation.

## Editor

Done: Tree-sitter and regex highlighting for 21 languages, completion, parameter info, quick
documentation, inlay hints, usages highlighting, multiple carets and column selection, Extend /
Shrink Selection, code folding (syntax, LSP, indentation, `# region` custom regions), live templates
and postfix templates, Surround With / Unwrap, Complete Current Statement, split editors, breadcrumbs,
sticky lines, right margin and visual guides, indent guides, whitespace, soft wraps, run markers in the
gutter, Git change markers and blame, breakpoints and bookmarks in the gutter, coverage colours,
Markdown preview, Local History, scratch files, file templates, encodings and line separators,
reload on external change, auto-save, indent to caret on paste, paste from history, macros.

Emmet expands a standalone abbreviation at the end of a line with Tab. HTML covers children, siblings, climbing, groups, repetition with `$` numbering, IDs, classes, attributes and text. CSS, SCSS and Less cover property abbreviations with units, colours and `!important`. An HTML expansion is limited to 256 input characters, 100 elements, 12 levels and 32 Ki UTF-16 units of output.

Under View, spelling checks cover 418 common English misspellings, with replacements, ignore and a personal dictionary.
Language injection can highlight and edit selected Python SQL, JSON and regular expression strings and Markdown
fences through Alt+Enter. Python f-strings, bytes and concatenated strings are skipped. The analysis covers up to
128 Ki UTF-16 units per document and 16 Ki per fragment. Code Vision is opt-in and requests usage counts for up
to 48 visible Python definitions per view. Clicking a count lists references without the declaration. Standard Find Usages
keeps its own declaration and scope settings. There is no minimap.

Find Usages uses server-provided locations. The panel groups and filters them with local shortcuts. Read, write, declaration, import and Python container labels are inferred from nearby syntax. They are hints, especially for multiline statements or non-Python code. Previews use unsaved buffers when available and are limited to 20,000 hits.

File › Compare Files and Compare Folders use background readers. Text previews are limited to 1 MiB and 30,000 lines. Folder scans cover up to 50,000 files. Confirmed sync copies files individually and skips links. It never deletes files. Stopping sync keeps completed copies.

Code › Build Project checks Python sources up to 8 MiB per file. Compiled files are cached under
`cache/python-build` in the editor configuration directory. Errors appear in Problems. The build uses
the current project interpreter and runs no project entry point.

## Settings pages

General, Appearance (themes, colour schemes, widget style, fonts, UI scale), Editor (display options),
Code Style and Templates, Keymap, Python Interpreter (packages), Python Integrated Tools, Languages
(servers), Run and Terminal, Version Control, Plugins. Project Structure (`Ctrl+Alt+Shift+S`) adds content roots, source folders, test folders and exclusions.
Run and debug use the configured Python import paths. Servers accepting multiple workspace folders receive
the configured roots and changes. Project tree file operations are limited to the primary root. Remote
Interpreters stores SSH and Docker profiles with a remote project folder and Python executable. Remote runs have
no debugger, coverage or test runner.

File › Manage IDE Settings exports and imports appearance, editor, keymap, language server, tool and plugin
settings with user live templates and color schemes as one JSON file. Each chosen category replaces the
current one on import. Window layout, projects, interpreters, database connections and commit history are
never included. Settings Repository keeps that file in a Git repository you cloned: Push commits and pushes
it, Pull fast-forwards and imports it, and git with its credential manager handles sign-in, as in PyCharm's
Settings Repository plugin. Sync Settings Automatically does what JetBrains-account Settings Sync does, through
that repository instead of a JetBrains account.

## Plugins

PyCharm Professional 2025.3 bundles about 119 plugins, and the user installed 16 more. Their features are covered in
three ways:

| How | PyCharm plugins |
| --- | --- |
| Built into JEditor Native | Git, GitHub/GitLab (Git only), Terminal, Markdown, JSON, YAML, TOML, INI, Shell, XML/HTML, CSS/SCSS/Less, reStructuredText, Bookmarks, TODO, Structure, Problems, Recent Files, Test Runner, Search Everywhere, Nav Bar (breadcrumbs), EditorConfig, Japanese and Chinese localisation, GitHub/Monokai colour schemes, Python/Python CE, Python DAP, JSONPath, Charts, the JavaScript debugger and Chrome Connect, TextMate grammar and bundle import (Settings › Plugins), AI Assistant (Tools › AI Assistant: chats about the current file with Claude Opus 5.5 through curl.exe, signed in with ant auth login or ANTHROPIC_API_KEY, or with a local CLI the user is signed in to: `claude -p`, `codex exec`, `gemini -p`, `agy -p` or a custom command line), AI agents as the Assistant's Agent mode (Claude reads, searches and edits project files, each edit approved in a review dialog and applied as an undoable, unsaved change), Full Line completion three ways: Tools › Complete Line Locally (`Ctrl+Alt+\`, an offline n-gram model learned from the project's Python files on first use, about 25 MB at most, nothing leaves the computer), Tools › Complete Line with Local Model (`Ctrl+Alt+Shift+\`, a neural code model the user runs with Ollama or an OpenAI-compatible server such as llama.cpp or LM Studio, loopback addresses only, through curl.exe) and Tools › Complete Line with AI (`Alt+Shift+\`, Claude at low effort), MCP server (Tools › MCP Server: a local Streamable HTTP endpoint for AI clients with read-only project tools and open_file, token per session), Features Trainer (Help › Learn IDE Features: five interactive lessons that advance when the step's action runs), Tasks and time tracking (Tools › Tasks & Contexts: Open Task lists issues assigned to you from Jira or YouTrack over REST, or through `gh` for GitHub or `glab` for GitLab, each task keeps its own context, and foreground time accumulates per context), Code With Me (Tools › Code With Me: share the current tab on the LAN through the separate `JEditorShare.exe`; guests join with an invitation code, edits merge by operational transformation and the connection is AES-256-GCM encrypted with a per-session key), Remote Development (Tools › Remote Development: open a project on an SSH host as a local mirror that uploads on save, synchronise from the remote without overwriting local edits, a remote terminal, and the Python language server running on the host through a path-mapping relay), Settings Sync (File › Manage IDE Settings › Sync Settings Automatically: pulls at start and every ten minutes, applies the repository's settings when only it changed, pushes when only this computer changed, keeps and pushes local settings when both changed, and adopts the repository on a computer's first sync), Performance Testing (Help › Run Performance Script: `%openFile`, `%goto`, `%type`, `%action`, `%wait` and `%waitForBackground` steps run in the real window with real key events, each timed with the editor's memory after it), Images (PNG, JPEG, GIF with animation, BMP, ICO, WebP, TIFF, TGA, ICNS and SVG open in a viewer tab with zoom and fit, decoded on a worker and reduced to 4096 pixels per side while decoding when larger; SVG can be edited as text), and beyond PyCharm an audio and video player (MP3, WAV, FLAC, OGG, M4A, MP4, MKV, WebM… in the separate `JEditorMedia` program on Qt Multimedia and FFmpeg) and a tabbed web browser (View › Web Browser: address bar with search, back, forward, reload, find in page and downloads, in the separate `JEditorBrowser` program on Qt WebEngine, running only while its window is open) |
| Plugins in [JEditorNative_Plugins](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins) (installed from Settings › Plugins › Marketplace) | dotenv, editorconfig (language), Vue.js, Angular, React and styled-components, Next.js, Node.js and JavaScript, ESLint and JSHint, Prettier, Stylelint, Tailwind CSS, Sass/Less/PostCSS, webpack and Vite, Karma, Web Components, Docker and Compose, Swagger/OpenAPI, HTTP Client, Database Tools (SQLite), Mermaid, GNU GetText, Properties, Copyright, Mercurial, Subversion, Perforce, Web Deployment, SSH, Django, Flask, FastAPI, Grazie (spelling through codespell), Twilight and Warm Neon colour schemes, Groovy, Korean localisation, Java (the Eclipse JDT language server for completion, navigation, rename and its refactoring code actions, Maven and Gradle tasks, JShell, google-java-format), Kotlin (kotlin-lsp, Gradle and Maven tasks, ktlint), Scala (Metals, sbt and scala-cli) |

## Deliberately left out

- Only what depends on JetBrains' own servers or binaries: the JetBrains account behind Settings Sync (Sync Settings
  Automatically uses your Git repository instead), shipping JetBrains' own neural completion model (Complete Line with
  Local Model runs any code model you serve with Ollama or llama.cpp instead) and the Gateway thin client protocol (Tools › Remote Development runs
  the language server on the host and mirrors the files instead). The editor process itself still links no
  QtWebEngine, QtNetwork or QML; the helpers that need them run as separate programs.


## Default keymap, action by action

| PyCharm action | Default keys | JEditor Native |
| --- | --- | --- |
| Copy (`$Copy`) | Ctrl+C / Ctrl+Ins | ✓ handled inside the editor, list or popup (same keys) |
| Cut (`$Cut`) | Ctrl+X / Shift+Del | ✓ handled inside the editor, list or popup (same keys) |
| Delete (`$Delete`) | Del | ✓ handled inside the editor, list or popup (same keys) |
| Paste (`$Paste`) | Ctrl+V / Shift+Ins | ✓ handled inside the editor, list or popup (same keys) |
| Redo (`$Redo`) | Ctrl+Shift+Z / Alt+Shift+Backspace | ✓ Ctrl+Shift+Z: 重做 |
| Select All (`$SelectAll`) | Ctrl+A | ✓ handled inside the editor, list or popup (same keys) |
| Undo (`$Undo`) | Ctrl+Z / Alt+Backspace | ✓ Ctrl+Z: 復原 |
| ActivateBookmarksToolWindow (`ActivateBookmarksToolWindow`) | Alt+2 | ✓ Alt+2: 書籤 |
| ActivateCommitToolWindow (`ActivateCommitToolWindow`) | Alt+0 | ✓ Alt+0: 提交工具視窗 |
| ActivateDebugToolWindow (`ActivateDebugToolWindow`) | Alt+5 | ✓ Alt+5: 偵錯 |
| Find (`ActivateFindToolWindow`) | Alt+3 | ✓ Alt+3: 尋找 |
| ActivateNuGetToolWindow (`ActivateNuGetToolWindow`) | Alt+Shift+7 | — not applicable or not done (see notes) |
| ActivateProblemsViewToolWindow (`ActivateProblemsViewToolWindow`) | Alt+6 | ✓ Alt+6: 問題 |
| ActivateProjectToolWindow (`ActivateProjectToolWindow`) | Alt+1 | ✓ Alt+1: JEditorNative |
| Run (`ActivateRunToolWindow`) | Alt+4 | ✓ Alt+4: 執行 |
| ActivateServicesToolWindow (`ActivateServicesToolWindow`) | Alt+8 | ✓ Services for runs and tests |
| ActivateStructureToolWindow (`ActivateStructureToolWindow`) | Alt+7 | ✓ Alt+7: 結構 |
| ActivateTerminalToolWindow (`ActivateTerminalToolWindow`) | Alt+F12 | ✓ Alt+F12: 終端機 |
| ActivateUnitTestsToolWindow (`ActivateUnitTestsToolWindow`) | Alt+Shift+8 | ✓ Alt+Shift+8: 測試 |
| ActivateVersionControlToolWindow (`ActivateVersionControlToolWindow`) | Alt+9 | ✓ Alt+9: Git 記錄 |
| Auto-Indent Lines (`AutoIndentLines`) | Ctrl+Alt+I | ✓ Ctrl+Alt+I: 自動縮排行 |
| Back (`Back`) | Ctrl+Alt+Left | ✓ Ctrl+Alt+Left: 返回 |
| Jump Outside Current Bracket/Quote (`BraceOrQuoteOut`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Call Hierarchy (`CallHierarchy`) | Ctrl+Alt+H | ✓ Ctrl+Alt+H: 呼叫階層 |
| Change Signature… (`ChangeSignature`) | Ctrl+F6 | ✓ Ctrl+F6: 變更簽章… |
| Type Migration… (`ChangeTypeSignature`) | Ctrl+Shift+F6 | ✓ Migrate explicit Python type annotations with a preview. |
| Directory (`ChangesView.GroupBy.Directory`) | Ctrl+Alt+P | ✓ Ctrl+Alt+P: 引入參數… |
| Module (`ChangesView.GroupBy.Module`) | Ctrl+Alt+M | ✓ Ctrl+Alt+M: 擷取方法… |
| Move to Another Changelist… (`ChangesView.Move`) | Alt+Shift+M | ✓ Alt+Shift+M in Commit moves the selected changes. |
| Edit Changelist… (`ChangesView.Rename`) | F2 / Shift+F6 | ✓ F2 or Shift+F6 in Commit renames a changelist. |
| Rollback… (`ChangesView.Revert`) | Ctrl+Alt+Z | ✓ Ctrl+Alt+Z: 還原檔案… |
| Set Active Changelist (`ChangesView.SetDefault`) | Ctrl+Space | ✓ Ctrl+Space in Commit makes the selected changelist active. |
| Show Commit Options (`ChangesView.ShowCommitOptions`) | Ctrl+O | ✓ Ctrl+O: 覆寫方法… |
| Debug… (`ChooseDebugConfiguration`) | Alt+Shift+F9 | ✓ Alt+Shift+F9: 偵錯… |
| Run… (`ChooseRunConfiguration`) | Alt+Shift+F10 | ✓ Alt+Shift+F10: 執行… |
| Second Basic Completion (`ClassNameCompletion`) | Ctrl+Alt+Space | ✓ Ctrl+Alt+Space: 第二次基本補全 |
| Close Active Tab (`CloseActiveTab`) | Ctrl+Shift+F4 | ✓ Ctrl+Shift+F4: 關閉使用中的分頁 |
| Close Tab (`CloseContent`) | Ctrl+F4 | ✓ Ctrl+F4: 關閉分頁 |
| Close Got It Tooltip (`CloseGotItTooltip`) | Esc | ✓ handled inside the editor, list or popup (same keys) |
| Basic (`CodeCompletion`) | Ctrl+Space | ✓ handled inside the editor, list or popup (same keys) |
| Go to Next Toolbar Menu (`CodeFloatingToolbar.GotoNextMenu`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Go to Previous Toolbar Menu (`CodeFloatingToolbar.GotoPrevMenu`) | Shift+Tab | ✓ handled inside the editor, list or popup (same keys) |
| Inspect Code with Editor Settings (`CodeInspection.OnEditor`) | Alt+Shift+I | ✓ Alt+Shift+I: 檢查程式碼… |
| Collapse All (`CollapseAll`) | Ctrl+- / Ctrl+- | ✓ Ctrl+-: 摺疊; Ctrl+-: 摺疊 |
| Collapse All (`CollapseAllRegions`) | Ctrl+Shift+- / Ctrl+Shift+- | ✓ Ctrl+Shift+-: 全部摺疊; Ctrl+Shift+-: 全部摺疊 |
| Fold Code Block (`CollapseBlock`) | Ctrl+Shift+. | ✓ Ctrl+Shift+.: 摺疊程式碼區塊 |
| Collapse Component (`CollapseExpandableComponent`) | Shift+Return / Ctrl+- / Ctrl+- | ✓ Ctrl+-: 摺疊; Ctrl+-: 摺疊 |
| Collapse (`CollapseRegion`) | Ctrl+- / Ctrl+- | ✓ Ctrl+-: 摺疊; Ctrl+-: 摺疊 |
| Collapse Recursively (`CollapseRegionRecursively`) | Ctrl+Alt+- / Ctrl+Alt+- | ✓ Ctrl+Alt+-: 遞迴摺疊; Ctrl+Alt+-: 遞迴摺疊 |
| Fold Selection / Remove Region (`CollapseSelection`) | Ctrl+. | ✓ Ctrl+.: 摺疊選取範圍 |
| Collapse Tree Node (`CollapseTreeNode`) | - | ✓ handled inside the editor, list or popup (same keys) |
| Comment with Block Comment (`CommentByBlockComment`) | Ctrl+Shift+/ / Ctrl+Shift+/ | ✓ Ctrl+Shift+/: 以區塊註解加上註解; Ctrl+Shift+/: 以區塊註解加上註解 |
| Comment with Line Comment (`CommentByLineComment`) | Ctrl+/ / Ctrl+/ | ✓ Ctrl+/: 以行註解加上註解; Ctrl+/: 以行註解加上註解 |
| Compare with Same Repository Version (`Compare.SameVersion`) | Ctrl+D | ✓ Ctrl+D: 重複行或選取範圍 |
| Compare Files (`CompareTwoFiles`) | Ctrl+D | ✓ Ctrl+D: 重複行或選取範圍 |
| Rebuild (`Compile`) | Ctrl+Shift+F9 | ✓ Ctrl+Shift+F9: 偵錯目前檔案 |
| Build Project (`CompileDirty`) | Ctrl+F9 | ✓ Compiles .py and .pyw files in the project interpreter after Save All and reuses unchanged bytecode. |
| Execute Current Statement in Console (`Console.Execute`) | Return | ✓ handled inside the editor, list or popup (same keys) |
| Execute Current Statement in Multiline Console (`Console.Execute.Multiline`) | Ctrl+Return | ✓ handled inside the editor, list or popup (same keys) |
| Browse Query History (`Console.History.Browse`) | Ctrl+Alt+E | ✓ handled inside the editor, list or popup (same keys) |
| Open Console (`Console.Open`) | Ctrl+Shift+F10 | ✓ Ctrl+Shift+F10: 執行目前檔案 |
| Context Help (`ContextHelp`) | F1 | ✓ F1: 內容說明 |
| Copy… (`CopyElement`) | F5 | ✓ handled inside the editor, list or popup (same keys) |
| Copy Paths (`CopyPaths`) | Ctrl+Shift+C | ✓ Ctrl+Shift+C: 複製絕對路徑 |
| Copy Reference (`CopyReference`) | Ctrl+Alt+Shift+C | ✓ Ctrl+Alt+Shift+C: 複製路徑/參考… |
| Debug (`Debug`) | Shift+F9 | ✓ Shift+F9: 偵錯選取的組態 |
| Accept Left Side (`Diff.ApplyLeftSide`) | Ctrl+Alt+R | ✓ Stage the left hunk in an editable working diff. Apply to Editor commits the draft with one undo. |
| Accept Right Side (`Diff.ApplyRightSide`) | Ctrl+Alt+A | ✓ Ctrl+Alt+A: 將檔案加入 VCS |
| Select Opposite Diff Pane (`Diff.FocusOppositePane`) | Ctrl+Shift+Tab | ✓ Focus the opposite comparison pane |
| Compare Next File (`Diff.NextChange`) | Alt+Shift+Right | ✓ Alt+Shift+Right: 下一個編輯器分頁 |
| Compare Previous File (`Diff.PrevChange`) | Alt+Shift+Left | ✓ Alt+Shift+Left: 上一個編輯器分頁 |
| Show Diff (`Diff.ShowDiff`) | Ctrl+D | ✓ Ctrl+D: 重複行或選取範圍 |
| Show Diff Settings Popup… (`Diff.ShowSettingsPopup`) | Ctrl+Shift+D | ✓ Open diff settings |
| Synchronize Selected (`DirDiffMenu.SynchronizeDiff`) | Return | ✓ Preview selected folder copies, then confirm |
| Synchronize All (`DirDiffMenu.SynchronizeDiff.All`) | Ctrl+Return | ✓ Preview all folder copies, then confirm |
| Dump Lookup Element Weights to Log (`DumpLookupElementWeights`) | Ctrl+Alt+Shift+W | ✓ Ctrl+Alt+Shift+W: 將補全候選項目的權重寫入記錄 |
| DuplicatesForm.SendToLeft (`DuplicatesForm.SendToLeft`) | Ctrl+1 | ✓ Ctrl+1: 書籤 1 |
| DuplicatesForm.SendToRight (`DuplicatesForm.SendToRight`) | Ctrl+2 | ✓ Ctrl+2: 書籤 2 |
| Edit Breakpoint (`EditBreakpoint`) | Ctrl+Shift+F8 | ✓ Ctrl+Shift+F8: 檢視中斷點… |
| Jump to Source (`EditSource`) | F4 | ✓ F4: 跳至原始碼 |
| Open Tab in New Window (`EditSourceInNewWindow`) | Shift+F4 | ✓ Shift+F4: 在新視窗中開啟 |
| Add Carets to Ends of Selected Lines (`EditorAddCaretPerSelectedLine`) | Alt+Shift+G | ✓ Alt+Shift+G: 在選取行的結尾加入游標 |
| Backspace (`EditorBackSpace`) | Backspace / Shift+Backspace | ✓ handled inside the editor, list or popup (same keys) |
| Choose Lookup Item (`EditorChooseLookupItem`) | Return | ✓ handled inside the editor, list or popup (same keys) |
| Choose Lookup Item and Insert Dot (`EditorChooseLookupItemDot`) | Ctrl+. | ✓ Ctrl+.: 摺疊選取範圍 |
| Choose Lookup Item Replace (`EditorChooseLookupItemReplace`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Code Block End (`EditorCodeBlockEnd`) | Ctrl+] | ✓ Ctrl+]: 將游標移至程式碼區塊結尾 |
| Move Caret to Code Block End with Selection (`EditorCodeBlockEndWithSelection`) | Ctrl+Shift+] | ✓ Ctrl+Shift+]: 選取至程式碼區塊結尾 |
| Move Caret to Code Block Start (`EditorCodeBlockStart`) | Ctrl+[ | ✓ Ctrl+[: 將游標移至程式碼區塊開頭 |
| Move Caret to Code Block Start with Selection (`EditorCodeBlockStartWithSelection`) | Ctrl+Shift+[ | ✓ Ctrl+Shift+[: 選取至程式碼區塊開頭 |
| Complete Current Statement (`EditorCompleteStatement`) | Ctrl+Shift+Return | ✓ Ctrl+Shift+Return: 完成目前陳述式 |
| Context Info (`EditorContextInfo`) | Alt+Q | ✓ Alt+Q: 內容資訊 |
| Decrease Font Size in All Editors (`EditorDecreaseFontSizeGlobal`) | Alt+Shift+, | ✓ Alt+Shift+,: 縮小 |
| Delete Line (`EditorDeleteLine`) | Ctrl+Y | ✓ Ctrl+Y: 重做 |
| Delete to Word End (`EditorDeleteToWordEnd`) | Ctrl+Del | ✓ handled inside the editor, list or popup (same keys) |
| Delete to Word Start (`EditorDeleteToWordStart`) | Ctrl+Backspace | ✓ handled inside the editor, list or popup (same keys) |
| Down (`EditorDown`) | Down | ✓ handled inside the editor, list or popup (same keys) |
| Down with Selection (`EditorDownWithSelection`) | Shift+Down | ✓ handled inside the editor, list or popup (same keys) |
| Duplicate Line or Selection (`EditorDuplicate`) | Ctrl+D | ✓ Ctrl+D: 重複行或選取範圍 |
| Enter (`EditorEnter`) | Return | ✓ handled inside the editor, list or popup (same keys) |
| Escape (`EditorEscape`) | Esc | ✓ handled inside the editor, list or popup (same keys) |
| Focus Gutter (Accessibility) (`EditorFocusGutter`) | Alt+Shift+6 | ✓ handled inside the editor, list or popup (same keys) |
| Increase Font Size in All Editors (`EditorIncreaseFontSizeGlobal`) | Alt+Shift+. | ✓ Alt+Shift+.: 放大 |
| Indent Selection (`EditorIndentSelection`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Join Lines (`EditorJoinLines`) | Ctrl+Shift+J | ✓ Ctrl+Shift+J: 合併行 |
| Left (`EditorLeft`) | Left | ✓ handled inside the editor, list or popup (same keys) |
| Left with Selection (`EditorLeftWithSelection`) | Shift+Left | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Line End (`EditorLineEnd`) | End | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Line End with Selection (`EditorLineEndWithSelection`) | Shift+End | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Line Start (`EditorLineStart`) | Home | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Line Start with Selection (`EditorLineStartWithSelection`) | Shift+Home | ✓ handled inside the editor, list or popup (same keys) |
| Lookup Down (`EditorLookupDown`) | Ctrl+Down | ✓ handled inside the editor, list or popup (same keys) |
| Lookup Up (`EditorLookupUp`) | Ctrl+Up | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Matching Brace (`EditorMatchBrace`) | Ctrl+Shift+M | ✓ Ctrl+Shift+M: 將游標移至對應的括號 |
| Move Caret to Page Bottom (`EditorMoveToPageBottom`) | Ctrl+PgDown | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Page Bottom with Selection (`EditorMoveToPageBottomWithSelection`) | Ctrl+Shift+PgDown | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Page Top (`EditorMoveToPageTop`) | Ctrl+PgUp | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Page Top with Selection (`EditorMoveToPageTopWithSelection`) | Ctrl+Shift+PgUp | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Next Word (`EditorNextWord`) | Ctrl+Right | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Next Word with Selection (`EditorNextWordWithSelection`) | Ctrl+Shift+Right | ✓ handled inside the editor, list or popup (same keys) |
| Page Down (`EditorPageDown`) | PgDown | ✓ handled inside the editor, list or popup (same keys) |
| Page Down with Selection (`EditorPageDownWithSelection`) | Shift+PgDown | ✓ handled inside the editor, list or popup (same keys) |
| Page Up (`EditorPageUp`) | PgUp | ✓ handled inside the editor, list or popup (same keys) |
| Page Up with Selection (`EditorPageUpWithSelection`) | Shift+PgUp | ✓ handled inside the editor, list or popup (same keys) |
| Paste as Plain Text (`EditorPasteSimple`) | Ctrl+Alt+Shift+V | ✓ Ctrl+Alt+Shift+V: 以純文字貼上 |
| Move Caret to Previous Word (`EditorPreviousWord`) | Ctrl+Left | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Previous Word with Selection (`EditorPreviousWordWithSelection`) | Ctrl+Shift+Left | ✓ handled inside the editor, list or popup (same keys) |
| Right (`EditorRight`) | Right | ✓ handled inside the editor, list or popup (same keys) |
| Right with Selection (`EditorRightWithSelection`) | Shift+Right | ✓ handled inside the editor, list or popup (same keys) |
| Scroll Down (`EditorScrollDown`) | Ctrl+Down | ✓ handled inside the editor, list or popup (same keys) |
| Scroll to Center (`EditorScrollToCenter`) | Ctrl+M | ✓ handled inside the editor, list or popup (same keys) |
| Scroll Up (`EditorScrollUp`) | Ctrl+Up | ✓ handled inside the editor, list or popup (same keys) |
| Extend Selection (`EditorSelectWord`) | Ctrl+W | ✓ Ctrl+W: 擴大選取範圍 |
| Show Gutter Icon Tooltip (Accessibility) (`EditorShowGutterIconTooltip`) | Alt+Shift+6 | ✓ handled inside the editor, list or popup (same keys) |
| Split Line (`EditorSplitLine`) | Ctrl+Return | ✓ handled inside the editor, list or popup (same keys) |
| Start New Line (`EditorStartNewLine`) | Shift+Return | ✓ handled inside the editor, list or popup (same keys) |
| Start New Line Before Current (`EditorStartNewLineBefore`) | Ctrl+Alt+Return | ✓ handled inside the editor, list or popup (same keys) |
| Tab (`EditorTab`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Text End (`EditorTextEnd`) | Ctrl+End | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Text End with Selection (`EditorTextEndWithSelection`) | Ctrl+Shift+End | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Text Start (`EditorTextStart`) | Ctrl+Home | ✓ handled inside the editor, list or popup (same keys) |
| Move Caret to Text Start with Selection (`EditorTextStartWithSelection`) | Ctrl+Shift+Home | ✓ handled inside the editor, list or popup (same keys) |
| Toggle Case (`EditorToggleCase`) | Ctrl+Shift+U | ✓ Ctrl+Shift+U: 切換大小寫 |
| Column Selection Mode (`EditorToggleColumnMode`) | Alt+Shift+Ins | ✓ Alt+Shift+Ins: 欄選取模式 |
| Toggle Insert/Overwrite (`EditorToggleInsertState`) | Ins | ✓ handled inside the editor, list or popup (same keys) |
| Shrink Selection (`EditorUnSelectWord`) | Ctrl+Shift+W | ✓ Ctrl+Shift+W: 縮小選取範圍 |
| Unindent Line or Selection (`EditorUnindentSelection`) | Shift+Tab | ✓ handled inside the editor, list or popup (same keys) |
| Up (`EditorUp`) | Up | ✓ handled inside the editor, list or popup (same keys) |
| Up with Selection (`EditorUpWithSelection`) | Shift+Up | ✓ handled inside the editor, list or popup (same keys) |
| Evaluate Expression… (`EvaluateExpression`) | Alt+F8 | ✓ Alt+F8: 評估運算式… |
| Expand All (`ExpandAll`) | Ctrl++ / Ctrl+= | ✓ Ctrl+=: 展開 |
| Expand All (`ExpandAllRegions`) | Ctrl+Shift++ / Ctrl+Shift+= | ✓ Ctrl+Shift++: 全部展開 |
| 1 (`ExpandAllToLevel1`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup (same keys) |
| 2 (`ExpandAllToLevel2`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup (same keys) |
| 3 (`ExpandAllToLevel3`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup (same keys) |
| 4 (`ExpandAllToLevel4`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup (same keys) |
| 5 (`ExpandAllToLevel5`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup (same keys) |
| Expand Component (`ExpandExpandableComponent`) | Shift+Return / Ctrl++ / Ctrl+= | ✓ Ctrl+=: 展開 |
| Expand Live Template by Tab (`ExpandLiveTemplateByTab`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Expand (`ExpandRegion`) | Ctrl++ / Ctrl+= | ✓ Ctrl+=: 展開 |
| Expand Recursively (`ExpandRegionRecursively`) | Ctrl+Alt++ / Ctrl+Alt+= | ✓ Ctrl+Alt+=: 遞迴展開 |
| 1 (`ExpandToLevel1`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup (same keys) |
| 2 (`ExpandToLevel2`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup (same keys) |
| 3 (`ExpandToLevel3`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup (same keys) |
| 4 (`ExpandToLevel4`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup (same keys) |
| 5 (`ExpandToLevel5`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup (same keys) |
| Expand Tree Node (`ExpandTreeNode`) | + | ✓ handled inside the editor, list or popup (same keys) |
| Export to Text File (`ExportToTextFile`) | Alt+O | ✓ Alt+O: 匯出至文字檔… |
| Type Info (`ExpressionTypeInfo`) | Ctrl+Shift+P | ✓ Ctrl+Shift+P: 型別資訊 |
| External Documentation (`ExternalJavaDoc`) | Shift+F1 | ✓ Shift+F1: 外部文件 |
| Extract Method… (`ExtractMethod`) | Ctrl+Alt+M | ✓ Ctrl+Alt+M: 擷取方法… |
| Parent Directory (`FileChooser.GoToParent`) | Backspace | ✓ handled inside the editor, list or popup (same keys) |
| Root Directory (`FileChooser.GoToRoot`) | Ctrl+\ | ✓ handled inside the editor, list or popup (same keys) |
| Desktop Directory (`FileChooser.GotoDesktop`) | Ctrl+D | ✓ Ctrl+D: 重複行或選取範圍 |
| Home Directory (`FileChooser.GotoHome`) | Ctrl+1 | ✓ Ctrl+1: 書籤 1 |
| Module Directory (`FileChooser.GotoModule`) | Ctrl+3 | ✓ Ctrl+3: 書籤 3 |
| Project Directory (`FileChooser.GotoProject`) | Ctrl+2 | ✓ Ctrl+2: 書籤 2 |
| New Directory… (`FileChooser.NewFolder`) | Alt+Ins / Ctrl+N | ✓ Alt+Ins: 產生…; Ctrl+N: 前往類別… |
| Show/Hide Path Input Field (`FileChooser.TogglePathBar`) | Ctrl+P | ✓ Ctrl+P: 參數資訊 |
| File Structure (`FileStructurePopup`) | Ctrl+F12 | ✓ Ctrl+F12: 檔案結構… |
| Find… (`Find`) | Ctrl+F / Alt+F3 | ✓ Ctrl+F: 尋找… |
| Find in Files… (`FindInPath`) | Ctrl+Shift+F | ✓ Ctrl+Shift+F: 在檔案中尋找… |
| Find Next / Move to Next Occurrence (`FindNext`) | F3 / Ctrl+L | ✓ F3: 尋找下一個 |
| Previous Occurrence of the Word at Caret (`FindPrevWordAtCaret`) | Ctrl+Shift+F3 | ✓ Ctrl+Shift+F3: 游標處單字的上一個相符項目 |
| Find Previous / Move to Previous Occurrence (`FindPrevious`) | Shift+F3 / Ctrl+Shift+L | ✓ Shift+F3: 尋找上一個 |
| Find Usages (`FindUsages`) | Alt+F7 | ✓ Alt+F7: 尋找使用處 |
| Find Usages in File (`FindUsagesInFile`) | Ctrl+F7 | ✓ Ctrl+F7: 在檔案中尋找使用處 |
| Next Occurrence of the Word at Caret (`FindWordAtCaret`) | Ctrl+F3 | ✓ Ctrl+F3: 游標處單字的下一個相符項目 |
| Focus Editor (`FocusEditor`) | Esc | ✓ handled inside the editor, list or popup (same keys) |
| Force Refresh (`ForceRefresh`) | Ctrl+Shift+F5 | ✓ Rebuild project indexes and refresh Git status without replacing unsaved buffers |
| Force Run to Cursor (`ForceRunToCursor`) | Ctrl+Alt+F9 | ✓ Ctrl+Alt+F9: 強制執行至游標處 |
| Force Step Into (`ForceStepInto`) | Alt+Shift+F7 | ✓ Alt+Shift+F7: 強制逐步執行 |
| Force Step Over (`ForceStepOver`) | Alt+Shift+F8 | ✓ Alt+Shift+F8: 強制不進入函式 |
| Forward (`Forward`) | Ctrl+Alt+Right | ✓ Ctrl+Alt+Right: 前進 |
| Fully Expand Tree Node (`FullyExpandTreeNode`) | * | ✓ handled inside the editor, list or popup (same keys) |
| Generate… (`Generate`) | Alt+Ins | ✓ Alt+Ins: 產生… |
| Git.CreateNewBranch (`Git.CreateNewBranch`) | Ctrl+Alt+N | ✓ Ctrl+Alt+N in the branch list creates a branch. |
| Git.New.Branch.In.Log (`Git.New.Branch.In.Log`) | Ctrl+Alt+N | ✓ Ctrl+Alt+N in Git Log branches from the selected revision. |
| Git.Rename.Local.Branch (`Git.Rename.Local.Branch`) | F2 / Shift+F6 | ✓ F2 or Shift+F6 in the branch list renames a local branch. |
| Git.Reword.Commit (`Git.Reword.Commit`) | F2 / Shift+F6 | ✓ F2 or Shift+F6 in Git Log can reword HEAD. Earlier history is unchanged. |
| Find Action… (`GotoAction`) | Ctrl+Shift+A | ✓ Ctrl+Shift+A: 尋找動作… |
| GotoBookmark0 (`GotoBookmark0`) | Ctrl+0 | ✓ Ctrl+0: 書籤 0 |
| GotoBookmark1 (`GotoBookmark1`) | Ctrl+1 | ✓ Ctrl+1: 書籤 1 |
| GotoBookmark2 (`GotoBookmark2`) | Ctrl+2 | ✓ Ctrl+2: 書籤 2 |
| GotoBookmark3 (`GotoBookmark3`) | Ctrl+3 | ✓ Ctrl+3: 書籤 3 |
| GotoBookmark4 (`GotoBookmark4`) | Ctrl+4 | ✓ Ctrl+4: 書籤 4 |
| GotoBookmark5 (`GotoBookmark5`) | Ctrl+5 | ✓ Ctrl+5: 書籤 5 |
| GotoBookmark6 (`GotoBookmark6`) | Ctrl+6 | ✓ Ctrl+6: 書籤 6 |
| GotoBookmark7 (`GotoBookmark7`) | Ctrl+7 | ✓ Ctrl+7: 書籤 7 |
| GotoBookmark8 (`GotoBookmark8`) | Ctrl+8 | ✓ Ctrl+8: 書籤 8 |
| GotoBookmark9 (`GotoBookmark9`) | Ctrl+9 | ✓ Ctrl+9: 書籤 9 |
| Go to Class… (`GotoClass`) | Ctrl+N | ✓ Ctrl+N: 前往類別… |
| Custom Folding… (`GotoCustomRegion`) | Ctrl+Alt+. | ✓ Ctrl+Alt+.: 自訂摺疊區段… |
| Go to Declaration or Usages (`GotoDeclaration`) | Ctrl+B | ✓ Ctrl+B: 前往宣告 |
| Go to File… (`GotoFile`) | Ctrl+Shift+N | ✓ Ctrl+Shift+N: 前往檔案… |
| Go to Implementation(s) (`GotoImplementation`) | Ctrl+Alt+B | ✓ Ctrl+Alt+B: 前往實作 |
| Go to Line:Column… (`GotoLine`) | Ctrl+G | ✓ Ctrl+G: 前往行… |
| Next Highlighted Error (`GotoNextError`) | F2 | ✓ F2: 下一個醒目提示的錯誤 |
| Previous Highlighted Error (`GotoPreviousError`) | Shift+F2 | ✓ Shift+F2: 上一個醒目提示的錯誤 |
| Related Symbol… (`GotoRelated`) | Ctrl+Alt+Home | ✓ Ctrl+Alt+Home lists Python test and stub matches, base methods and overrides. |
| Go to Super Method (`GotoSuperMethod`) | Ctrl+U | ✓ Ctrl+U: 前往父類別方法 |
| Go to Symbol… (`GotoSymbol`) | Ctrl+Alt+Shift+N | ✓ Ctrl+Alt+Shift+N: 前往符號… |
| Go to Test (`GotoTest`) | Ctrl+Shift+T | ✓ Ctrl+Shift+T: 新增終端機分頁 |
| Go to Type Declaration (`GotoTypeDeclaration`) | Ctrl+Shift+B | ✓ Ctrl+Shift+B: 前往型別宣告 |
| Hide Active Tool Window (`HideActiveWindow`) | Shift+Esc | ✓ Shift+Esc: 隱藏工具面板 |
| Hide All Tool Windows (`HideAllWindows`) | Ctrl+Shift+F12 | ✓ Ctrl+Shift+F12: 隱藏所有工具視窗 |
| Highlight Usages in File (`HighlightUsagesInFile`) | Ctrl+Shift+F7 | ✓ Ctrl+Shift+F7: 醒目提示檔案中的使用處 |
| Cyclic Expand Word (Backward) (`HippieBackwardCompletion`) | Alt+Shift+/ | ✓ Alt+Shift+/: 循環展開單字 (反向) |
| Cyclic Expand Word (`HippieCompletion`) | Alt+/ | ✓ Alt+/: 循環展開單字 |
| Implement Methods… (`ImplementMethods`) | Ctrl+I | ✓ Ctrl+I: 實作方法… |
| Inline… (`Inline`) | Ctrl+Alt+N | ✓ Ctrl+Alt+N: 內嵌… |
| Insert Live Template… (`InsertLiveTemplate`) | Ctrl+J | ✓ Ctrl+J: 插入即時範本… |
| Introduce Constant… (`IntroduceConstant`) | Ctrl+Alt+C | ✓ Ctrl+Alt+C: 引入常數… |
| Introduce Field… (`IntroduceField`) | Ctrl+Alt+F | ✓ Ctrl+Alt+F: 引入欄位… |
| Introduce Parameter… (`IntroduceParameter`) | Ctrl+Alt+P | ✓ Ctrl+Alt+P: 引入參數… |
| Introduce Variable… (`IntroduceVariable`) | Ctrl+Alt+V | ✓ Ctrl+Alt+V: 引入變數… |
| Last Edit Location (`JumpToLastChange`) | Ctrl+Shift+Backspace | ✓ Ctrl+Shift+Backspace: 上次編輯位置 |
| Jump to Last Tool Window (`JumpToLastWindow`) | F12 | ✓ F12: 跳至上一個工具視窗 |
| Show Collapsed Main Menu (`MainMenuButton.ShowMenu`) | Alt+\ | ✓ Show Main Menu |
| MaximizeToolWindow (`MaximizeToolWindow`) | Ctrl+Shift+' | ✓ Ctrl+Shift+': 最大化工具視窗 |
| Next Method (`MethodDown`) | Alt+Down | ✓ Alt+Down: 下一個方法 |
| Method Hierarchy (`MethodHierarchy`) | Ctrl+Shift+H | ✓ Ctrl+Shift+H explores Python base methods and overrides. |
| Next Method Overload (`MethodOverloadSwitchDown`) | Ctrl+Down | ✓ handled inside the editor, list or popup (same keys) |
| Previous Method Overload (`MethodOverloadSwitchUp`) | Ctrl+Up | ✓ handled inside the editor, list or popup (same keys) |
| Previous Method (`MethodUp`) | Alt+Up | ✓ Alt+Up: 上一個方法 |
| Move… (`Move`) | F6 | ✓ F6: 移動… |
| Move Element Left (`MoveElementLeft`) | Ctrl+Alt+Shift+Left | ✓ Ctrl+Alt+Shift+Left: 將元素左移 |
| Move Element Right (`MoveElementRight`) | Ctrl+Alt+Shift+Right | ✓ Ctrl+Alt+Shift+Right: 將元素右移 |
| Move Line Down (`MoveLineDown`) | Alt+Shift+Down | ✓ Alt+Shift+Down: 下移行 |
| Move Line Up (`MoveLineUp`) | Alt+Shift+Up | ✓ Alt+Shift+Up: 上移行 |
| Move Statement Down (`MoveStatementDown`) | Ctrl+Shift+Down | ✓ Ctrl+Shift+Down: 下移陳述式 |
| Move Statement Up (`MoveStatementUp`) | Ctrl+Shift+Up | ✓ Ctrl+Shift+Up: 上移陳述式 |
| Open as Editor Tab (`MoveToolWindowTabToEditorAction`) | Alt+Shift+Return | ✓ Toggle the current bottom tool between the dock and the editor area. |
| New… (`NewElement`) | Alt+Ins | ✓ Alt+Ins: 產生… |
| New in This Directory… (`NewElementSamePlace`) | Ctrl+Alt+Ins | ✓ Ctrl+Alt+Ins: 在此目錄中新增… |
| Scratch File (`NewScratchFile`) | Ctrl+Alt+Shift+Ins | ✓ Ctrl+Alt+Shift+Ins: 新增草稿檔案… |
| Next Difference (`NextDiff`) | F7 | ✓ F7: 逐步執行 |
| Select Next Tab in Multi-Editor File (`NextEditorTab`) | Alt+Shift+Right | ✓ Alt+Shift+Right: 下一個編輯器分頁 |
| Next Occurrence (`NextOccurence`) | Ctrl+Alt+Down | ✓ Ctrl+Alt+Down: 結果中的下一個出現處 |
| Next Parameter (`NextParameter`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Next Project Window (`NextProjectWindow`) | Ctrl+Alt+] | ✓ Ctrl+Alt+]: 下一個專案視窗 |
| Select Next Tab (`NextTab`) | Alt+Right | ✓ Alt+Right: 下一個分頁 |
| Next Template Variable or Finish In-Place Refactoring (`NextTemplateVariable`) | Tab / Return | ✓ handled inside the editor, list or popup (same keys) |
| Open in Right Split (`OpenInRightSplit`) | Shift+Return | ✓ handled inside the editor, list or popup (same keys) |
| Optimize Imports (`OptimizeImports`) | Ctrl+Alt+O | ✓ Ctrl+Alt+O: 最佳化匯入 |
| Override Methods… (`OverrideMethods`) | Ctrl+O | ✓ Ctrl+O: 覆寫方法… |
| Parameter Info (`ParameterInfo`) | Ctrl+P | ✓ Ctrl+P: 參數資訊 |
| Paste from History… (`PasteMultiple`) | Ctrl+Shift+V / Ctrl+Shift+Ins | ✓ Ctrl+Shift+V: 從歷史記錄貼上… |
| Configure Current File Analysis… (`PopupHector`) | Ctrl+Alt+Shift+H | ✓ Choose local rules, save the per-file profile and inspect |
| Prev Parameter (`PrevParameter`) | Shift+Tab | ✓ handled inside the editor, list or popup (same keys) |
| Previous Difference (`PreviousDiff`) | Shift+F7 | ✓ Shift+F7: 智慧逐步執行 |
| Select Previous Tab in Multi-Editor File (`PreviousEditorTab`) | Alt+Shift+Left | ✓ Alt+Shift+Left: 上一個編輯器分頁 |
| Previous Occurrence (`PreviousOccurence`) | Ctrl+Alt+Up | ✓ Ctrl+Alt+Up: 結果中的上一個出現處 |
| Previous Project Window (`PreviousProjectWindow`) | Ctrl+Alt+[ | ✓ Ctrl+Alt+[: 上一個專案視窗 |
| Select Previous Tab (`PreviousTab`) | Alt+Left | ✓ Alt+Left: 上一個分頁 |
| Previous Template Variable (`PreviousTemplateVariable`) | Shift+Tab | ✓ handled inside the editor, list or popup (same keys) |
| Show Quick Actions Popup (`QuickActionPopup`) | Ctrl+Alt+Return | ✓ Show available actions for the current bottom tool or a lifted tool tab. In code, insert a line above. |
| Quick Switch Scheme… (`QuickChangeScheme`) | Ctrl+` | ✓ Ctrl+`: 快速切換配置… |
| QuickEvaluateExpression (`QuickEvaluateExpression`) | Ctrl+Alt+F8 | ✓ Ctrl+Alt+F8: 快速計算運算式 |
| Quick Definition (`QuickImplementations`) | Ctrl+Shift+I | ✓ Ctrl+Shift+I: 快速定義 |
| Quick Documentation (`QuickJavaDoc`) | Ctrl+Q | ✓ Ctrl+Q: 快速文件 |
| Recent Files (`RecentFiles`) | Ctrl+E | ✓ Ctrl+E: 最近的檔案… |
| Recent Locations (`RecentLocations`) | Ctrl+Shift+E | ✓ Ctrl+Shift+E: 最近的位置… |
| Reformat Code (`ReformatCode`) | Ctrl+Alt+L | ✓ Ctrl+Alt+L: 重新格式化程式碼 |
| Refresh (`Refresh`) | Ctrl+F5 | ✓ Ctrl+F5: 重新執行 |
| Rename… (`RenameElement`) | Shift+F6 | ✓ Shift+F6: 重新命名… |
| Replace… (`Replace`) | Ctrl+R | ✓ Ctrl+R: 取代… |
| Replace in Files… (`ReplaceInPath`) | Ctrl+Shift+R | ✓ Ctrl+Shift+R: 在檔案中取代… |
| Rerun (`Rerun`) | Ctrl+F5 | ✓ Ctrl+F5: 重新執行 |
| Rerun Tests (`RerunTests`) | Alt+Shift+R | ✓ Alt+Shift+R: 重新執行測試 |
| Reset IDE Scale (`ResetIdeScaleAction`) | Alt+Shift+0 | ✓ Alt+Shift+0: 重設 IDE 縮放 |
| Stretch to Bottom (`ResizeToolWindowDown`) | Ctrl+Alt+Shift+Down | ✓ Ctrl+Alt+Shift+Down: 下一個變更 |
| Stretch to Left (`ResizeToolWindowLeft`) | Ctrl+Alt+Shift+Left | ✓ Ctrl+Alt+Shift+Left: 將元素左移 |
| Stretch to Right (`ResizeToolWindowRight`) | Ctrl+Alt+Shift+Right | ✓ Ctrl+Alt+Shift+Right: 將元素右移 |
| Stretch to Top (`ResizeToolWindowUp`) | Ctrl+Alt+Shift+Up | ✓ Ctrl+Alt+Shift+Up: 上一個變更 |
| Restore Current Layout (`RestoreDefaultLayout`) | Shift+F12 | ✓ Shift+F12: 還原預設版面配置 |
| Resume Program (`Resume`) | F9 | ✓ F9: 繼續執行程式 |
| Run (`Run`) | Shift+F10 | ✓ Shift+F10: 執行選取的組態 |
| RunClass (`RunClass`) | Ctrl+Shift+F10 | ✓ Ctrl+Shift+F10: 執行目前檔案 |
| RunInspection (`RunInspection`) | Ctrl+Alt+Shift+I | ✓ Select an inspection by name or code, then run it on the current file or project |
| Run to Cursor (`RunToCursor`) | Alt+F9 | ✓ Alt+F9: 執行至游標處 |
| Safe Delete… (`SafeDelete`) | Alt+Del | ✓ Alt+Del: 安全刪除… |
| Save All (`SaveAll`) | Ctrl+S | ✓ Ctrl+S: 儲存 |
| Save As… (`SaveAs`) | Ctrl+Shift+S | ✓ Ctrl+Shift+S: 全部儲存 |
| Complete Command (`SearchEverywhere.CompleteCommand`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Next Group Element (`SearchEverywhere.NavigateToNextGroup`) | PgDown / Ctrl+Down | ✓ handled inside the editor, list or popup (same keys) |
| Prev Group Element (`SearchEverywhere.NavigateToPrevGroup`) | PgUp / Ctrl+Up | ✓ handled inside the editor, list or popup (same keys) |
| Next Tab (`SearchEverywhere.NextTab`) | Tab | ✓ handled inside the editor, list or popup (same keys) |
| Prev Tab (`SearchEverywhere.PrevTab`) | Shift+Tab | ✓ handled inside the editor, list or popup (same keys) |
| Select Item (`SearchEverywhere.SelectItem`) | Enter | ✓ handled inside the editor, list or popup (same keys) |
| Select All Occurrences (`SelectAllOccurrences`) | Ctrl+Alt+Shift+J | ✓ Ctrl+Alt+Shift+J: 選取所有相符項目 |
| Select In… (`SelectIn`) | Alt+F1 | ✓ Alt+F1: 選取於… |
| Add Selection for Next Occurrence (`SelectNextOccurrence`) | Alt+J | ✓ Alt+J: 將下一個相符項目加入選取 |
| Show Options Popup for In-place Refactoring (`SelectVirtualTemplateElement`) | Alt+Shift+O | ✓ Open options for an in-progress Python extraction. |
| Send EOF (`SendEOF`) | Ctrl+D | ✓ Ctrl+D: 重複行或選取範圍 |
| Group Services by Type (`ServiceView.GroupByContributor`) | Ctrl+Alt+T | ✓ Ctrl+Alt+T: 環繞… |
| Show Services Tree (`ServiceView.ShowServices`) | Ctrl+Shift+T | ✓ Ctrl+Shift+T: 新增終端機分頁 |
| Unshelve… (`ShelveChanges.UnshelveWithDialog`) | Ctrl+Shift+U | ✓ Ctrl+Shift+U: 切換大小寫 |
| Rename… (`ShelvedChanges.Rename`) | F2 / Shift+F6 | ✓ F2: 下一個醒目提示的錯誤; Shift+F6: 重新命名… |
| Show Bookmarks… (`ShowBookmarks`) | Shift+F11 | ✓ Shift+F11: 顯示書籤… |
| Show List of Tabs (`ShowContent`) | Alt+Down | ✓ Alt+Down: 下一個方法 |
| Error Description (`ShowErrorDescription`) | Ctrl+F1 | ✓ Ctrl+F1: 錯誤描述 |
| Show Execution Point (`ShowExecutionPoint`) | Alt+F10 | ✓ Alt+F10: 顯示執行點 |
| File Path (`ShowFilePath`) | Ctrl+Alt+F12 | ✓ Ctrl+Alt+F12: 檔案路徑… |
| ShowFilterPopup (`ShowFilterPopup`) | Ctrl+Alt+F | ✓ Ctrl+Alt+F: 引入欄位… |
| Show Context Actions (`ShowIntentionActions`) | Alt+Return | ✓ Alt+Return: 顯示意圖動作 |
| ShowNavBar (`ShowNavBar`) | Alt+Home | ✓ Navigate directories and the open file's syntax outline with ← →, Backspace and Enter. |
| Show Context Menu (`ShowPopupMenu`) | CONTEXT_MENU | ✓ handled inside the editor, list or popup (same keys) |
| Project Structure… (`ShowProjectStructureSettings`) | Ctrl+Alt+Shift+S | ✓ Ctrl+Alt+Shift+S: 專案結構… |
| Reformat File… (`ShowReformatFileDialog`) | Ctrl+Alt+Shift+L | ✓ Ctrl+Alt+Shift+L: 重新格式化檔案… |
| Show Search History (`ShowSearchHistory`) | Alt+down | ✓ handled inside the editor, list or popup (same keys) |
| ShowSettings (`ShowSettings`) | Ctrl+Alt+S | ✓ Ctrl+Alt+S: 設定… |
| Find Usages Settings… (`ShowSettingsAndFindUsages`) | Ctrl+Alt+Shift+F7 | ✓ Choose project, open files, current file or all files and optionally include declarations |
| Go to Mnemonic… (`ShowTypeBookmarks`) | Ctrl+Shift+F11 | ✓ Ctrl+Shift+F11: 前往助憶鍵… |
| Show Usages (`ShowUsages`) | Ctrl+Alt+F7 | ✓ Ctrl+Alt+F7: 顯示使用處… |
| Smart Step Into (`SmartStepInto`) | Shift+F7 | ✓ Shift+F7: 智慧逐步執行 |
| Type-Matching (`SmartTypeCompletion`) | Ctrl+Shift+Space | ✓ Ctrl+Shift+Space: 型別比對補全 |
| Step Into (`StepInto`) | F7 | ✓ F7: 逐步執行 |
| Step Out (`StepOut`) | Shift+F8 | ✓ Shift+F8: 跳離函式 |
| Step Over (`StepOver`) | F8 | ✓ F8: 不進入函式 |
| Stop (`Stop`) | Ctrl+F2 | ✓ Ctrl+F2: 停止 |
| Stop Background Processes… (`StopBackgroundProcesses`) | Ctrl+Shift+F2 | ✓ Ctrl+Shift+F2: 停止背景處理程序… |
| Surround With… (`SurroundWith`) | Ctrl+Alt+T | ✓ Ctrl+Alt+T: 環繞… |
| Surround with Live Template… (`SurroundWithLiveTemplate`) | Ctrl+Alt+J | ✓ Ctrl+Alt+J: 用即時範本包圍… |
| Show Code Coverage Data (`SwitchCoverage`) | Ctrl+Alt+F6 | ✓ Ctrl+Alt+F6: 顯示程式碼涵蓋範圍資料 |
| SwitchHeaderSource (`SwitchHeaderSource`) | F10 | ✓ Switch Header/Source |
| Switcher (`Switcher`) | Ctrl+Tab / Ctrl+Shift+Tab | ✓ Ctrl+Tab: 切換器 |
| Iterate Recent Files (`SwitcherIterateItems`) | Ctrl+E | ✓ Ctrl+E: 最近的檔案… |
| Toggle Changed Only Files (`SwitcherRecentEditedChangedToggleCheckBox`) | Ctrl+E | ✓ Ctrl+E: 最近的檔案… |
| Reload All from Disk (`Synchronize`) | Ctrl+Alt+Y | ✓ Ctrl+Alt+Y: 全部從磁碟重新載入 |
| Text… (`TextSearchAction`) | Ctrl+Alt+Shift+E | ✓ Ctrl+Alt+Shift+E: 在專案中搜尋文字… |
| TodoViewGroupByFlattenPackage (`TodoViewGroupByFlattenPackage`) | Ctrl+Alt+C | ✓ Ctrl+Alt+C: 引入常數… |
| TodoViewGroupByShowModules (`TodoViewGroupByShowModules`) | Ctrl+Alt+M | ✓ Ctrl+Alt+M: 擷取方法… |
| TodoViewGroupByShowPackages (`TodoViewGroupByShowPackages`) | Ctrl+Alt+P | ✓ Ctrl+Alt+P: 引入參數… |
| Toggle Bookmark (`ToggleBookmark`) | F11 | ✓ F11: 切換書籤 |
| ToggleBookmark0 (`ToggleBookmark0`) | Ctrl+Shift+0 | ✓ Ctrl+Shift+0: 書籤 0 |
| ToggleBookmark1 (`ToggleBookmark1`) | Ctrl+Shift+1 | ✓ Ctrl+Shift+1: 書籤 1 |
| ToggleBookmark2 (`ToggleBookmark2`) | Ctrl+Shift+2 | ✓ Ctrl+Shift+2: 書籤 2 |
| ToggleBookmark3 (`ToggleBookmark3`) | Ctrl+Shift+3 | ✓ Ctrl+Shift+3: 書籤 3 |
| ToggleBookmark4 (`ToggleBookmark4`) | Ctrl+Shift+4 | ✓ Ctrl+Shift+4: 書籤 4 |
| ToggleBookmark5 (`ToggleBookmark5`) | Ctrl+Shift+5 | ✓ Ctrl+Shift+5: 書籤 5 |
| ToggleBookmark6 (`ToggleBookmark6`) | Ctrl+Shift+6 | ✓ Ctrl+Shift+6: 書籤 6 |
| ToggleBookmark7 (`ToggleBookmark7`) | Ctrl+Shift+7 | ✓ Ctrl+Shift+7: 書籤 7 |
| ToggleBookmark8 (`ToggleBookmark8`) | Ctrl+Shift+8 | ✓ Ctrl+Shift+8: 書籤 8 |
| ToggleBookmark9 (`ToggleBookmark9`) | Ctrl+Shift+9 | ✓ Ctrl+Shift+9: 書籤 9 |
| Toggle Bookmark Mnemonic… (`ToggleBookmarkWithMnemonic`) | Ctrl+F11 | ✓ Ctrl+F11: 切換助憶鍵書籤… |
| Search in Selection Only (`ToggleFindInSelection`) | Ctrl+Alt+E | ✓ handled inside the editor, list or popup (same keys) |
| Toggle Line Breakpoint (`ToggleLineBreakpoint`) | Ctrl+F8 | ✓ Ctrl+F8: 切換行中斷點 |
| Toggle Rendered View (`ToggleRenderedDocPresentation`) | Ctrl+Alt+Q | ✓ Toggle Markdown Preview (Markdown only) |
| Toggle Temporary Line Breakpoint (`ToggleTemporaryLineBreakpoint`) | Ctrl+Alt+Shift+F8 | ✓ Ctrl+Alt+Shift+F8: 切換暫時行中斷點 |
| Type Hierarchy (`TypeHierarchy`) | Ctrl+H | ✓ Ctrl+H: 型別階層 |
| Unselect Occurrence (`UnselectPreviousOccurrence`) | Alt+Shift+J | ✓ Alt+Shift+J: 取消選取相符項目 |
| Unwrap/Remove… (`Unwrap`) | Ctrl+Shift+Del | ✓ Ctrl+Shift+Del: 解除包裝/移除… |
| UsageFiltering.Imports (`UsageFiltering.Imports`) | Ctrl+I | ✓ Usages tree toggles import rows |
| UsageFiltering.ReadAccess (`UsageFiltering.ReadAccess`) | Ctrl+R | ✓ Usages tree toggles reads |
| UsageFiltering.WriteAccess (`UsageFiltering.WriteAccess`) | Ctrl+W | ✓ Usages tree toggles writes |
| UsageGrouping.DirectoryStructure (`UsageGrouping.DirectoryStructure`) | Ctrl+Alt+D | ✓ Usages tree groups by folders |
| UsageGrouping.FileStructure (`UsageGrouping.FileStructure`) | Ctrl+Alt+F | ✓ Usages tree groups Python references by enclosing class and function |
| UsageGrouping.FlattenModules (`UsageGrouping.FlattenModules`) | Ctrl+Alt+O | ✓ Usages tree flattens module directories |
| UsageGrouping.Module (`UsageGrouping.Module`) | Ctrl+Alt+M | ✓ Usages tree groups by top-level directory |
| UsageGrouping.UsageType (`UsageGrouping.UsageType`) | Ctrl+Alt+T | ✓ Usages tree groups by access category |
| Include (`UsageView.Include`) | Ins | ✓ Reinclude an excluded result in the Usages tree |
| Move Lines to Another Changelist… (`Vcs.MoveChangedLinesToChangelist`) | Alt+Shift+M | ✓ Alt+Shift+M moves the hunk at the caret or hunks covered by the selection. |
| VCS Operations Popup… (`Vcs.QuickListPopupAction`) | Alt+` | ✓ Alt+`: VCS 操作快顯視窗… |
| Rollback Lines (`Vcs.RollbackChangedLines`) | Ctrl+Alt+Z | ✓ Ctrl+Alt+Z: 還原檔案… |
| Commit Message History (`Vcs.ShowMessageHistory`) | Ctrl+M | ✓ handled inside the editor, list or popup (same keys) |
| Amend Commit (`Vcs.ToggleAmendCommitMode`) | Alt+M | ✓ handled inside the editor, list or popup (same keys) |
| Show All Affected Files (`VcsHistory.ShowAllAffected`) | Alt+Shift+A | ✓ Alt+Shift+A in Git Log shows the files affected by the selected revision. |
| Next Change (`VcsShowNextChangeMarker`) | Ctrl+Alt+Shift+Down | ✓ Ctrl+Alt+Shift+Down: 下一個變更 |
| Previous Change (`VcsShowPrevChangeMarker`) | Ctrl+Alt+Shift+Up | ✓ Ctrl+Alt+Shift+Up: 上一個變更 |
| View Breakpoints… (`ViewBreakpoints`) | Ctrl+Shift+F8 | ✓ Ctrl+Shift+F8: 檢視中斷點… |
| Show Source (`ViewSource`) | Ctrl+Return | ✓ handled inside the editor, list or popup (same keys) |
| XDebugger.AttachToProcess (`XDebugger.AttachToProcess`) | Ctrl+Alt+F5 | ✓ Ctrl+Alt+F5: 附加至處理程序… |
| XDebugger.JumpToTypeSource (`XDebugger.JumpToTypeSource`) | Shift+F4 | ✓ Shift+F4: 在新視窗中開啟 |
| XDebugger.NewWatch (`XDebugger.NewWatch`) | Ins | ✓ handled inside the editor, list or popup (same keys) |
| XDebugger.SetValue (`XDebugger.SetValue`) | F2 | ✓ F2: 下一個醒目提示的錯誤 |
| Zoom In IDE (`ZoomInIdeAction`) | Alt+Shift+= | ✓ Alt+Shift+=: 放大 IDE |
| Zoom Out IDE (`ZoomOutIdeAction`) | Alt+Shift+- | ✓ Alt+Shift+-: 縮小 IDE |
