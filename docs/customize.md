---
title: Customize
nav_order: 12
---

# Customize

Open **Settings** with `Ctrl+Alt+S` (**File › Settings…**). Pages are grouped as in PyCharm (Appearance & Behavior,
Editor, Project, Languages & Frameworks, Tools), and the search box at the top matches page names and the options
inside each page, so typing an option shows the pages that have it.

| Page | What you set |
| --- | --- |
| General | Interface language, open projects in this or a new window, editor tab limit, auto-save when idle or when switching apps, indent pasted lines |
| Appearance | UI theme, editor colour scheme, widget style (Fusion or Windows 11), UI scale, fonts |
| Editor | Line numbers, whitespace, indent guides, right margin, soft-wrap and other display options |
| Code Style and Templates | Indentation per language, live templates, file templates |
| Keymap | Every shortcut |
| Python Interpreter | The project's interpreter, `.venv`, packages (package manager: Automatic, pip or uv), Python download |
| Python Integrated Tools | Test runner, docstring format and similar tools |
| Languages | The language server command and the formatter per language (Python: ruff, black, autopep8, yapf) |
| Run and Terminal | Terminal shell (detected shells or any command line), Plots window |
| Version Control | Git options |
| Remote Interpreters | SSH and Docker profiles (see [Remote work](remote.md)) |
| Database | SQLite, PostgreSQL and MySQL / MariaDB connections |
| Plugins | Installed plugins and the marketplace |

**View › Tool Windows › Project Structure…** (`Ctrl+Alt+Shift+S`) adds content roots and marks source, test and excluded folders.

## Themes and colours

- UI themes: Feather (default), Feather Light, Islands Dark, Dark, Darcula, High Contrast, Islands Light, Light, Paper,
  or **sync with the operating system**. Icons, buttons and scroll bars take their colours from the theme.
- **View › Appearance › Main Menu in a Separate Row** shows the main menu all the time instead of behind ☰.
- Editor colour schemes: PyCharm's built-ins, Monokai, GitHub, Solarized and more; import an IntelliJ `.icls` file
  from **Settings › Appearance**. ``Ctrl+` `` (**View › Appearance › Quick Switch Scheme…**) changes the theme or colour scheme from a popup.
  See [Colour schemes](color-schemes.md) for the file format.
- Fonts, UI scale and zoom: every size follows the UI font. Zoom the IDE with `Alt+Shift+=` / `Alt+Shift+-`.

## Focus modes

**View › Appearance** has **Toggle Distraction Free Mode** (tool windows, toolbars, status bar, tabs and gutter
hidden, the text centred at the right-margin width), **Toggle Zen Mode** (the same in full screen), **Toggle
Presentation Mode** (Zen with a large font for showing code) and **Toggle Full Screen**. Choose the same item again
to return to your exact previous layout; modes are not kept after a restart.

**Settings › Appearance & Behavior › System Settings** can show an icon in the system tray (with **Minimize to
tray**) and system notifications: while the window is in the background you hear when a run or tests finish, a long
task ends or the debugger pauses, and clicking the notification opens the related tool window.

Inside the editor, events such as Git push, update and fetch, failures, language server crashes and package installs
show a balloon at the bottom right and stay in **View › Tool Windows › Notifications**; the bell at the end of the
status bar shows how many are unread. **Settings › Appearance & Behavior › Notifications** chooses **Balloon**, **No
popup** or **Tool window only** for each group.

## Keymap

**Settings › Keymap** lists every action. Select one, press the new shortcut and apply; **Remove Shortcut** unbinds
it and **Reset to Default** restores PyCharm's key. When the new shortcut already belongs to other actions, the editor
asks whether to **Remove** it from them, **Leave** both (Qt then runs neither while both are active) or **Cancel**.
Shortcuts are stored as `keymap/<Action>` in the settings file.

## Interface language

English, 繁體中文, 简体中文 and 日本語 are built in; plugins add more, such as Korean. Change it in
**Settings › General** or on the welcome screen; it takes effect at the next start.

## Plugins

**Settings › Plugins › Marketplace** installs plugins from the
[JEditorNative_Plugins](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins) catalogue: about 80 plugins
for 31 programming languages, language server integrations (TypeScript, Rust, Go, C/C++ and more), frameworks
(Django, Flask, FastAPI, React, Vue, Angular), formatters and linters (Prettier, ESLint, Stylelint), Docker, the HTTP
client and colour schemes. Each plugin's page lists the program it needs, which you install separately.

TextMate grammars and bundles can be imported from the same page. To write your own plugin, see
[Plugin format](plugins.md).

## Move settings between computers

- **File › Manage IDE Settings › Export Settings…** writes appearance, editor, keymap, language server, tool and
  plugin settings, live templates and colour schemes to one JSON file; **Import Settings…** reads it back. Window
  layout, projects, interpreters, database connections and commit history are never included.
- **Settings Repository…** keeps that file in a Git repository you cloned: **Push Settings to Repository** and
  **Pull Settings from Repository** keep several computers in step. git handles sign-in.
- **Sync Settings Automatically** does it for you, like JetBrains Settings Sync: shortly after start and every ten
  minutes the editor pulls the repository, takes its settings when only the repository changed, pushes when only
  this computer changed, and when both changed keeps this computer's settings, pushes them and tells you. A computer
  that has never synced takes the repository's settings first. Results appear in the status bar.
- When imported or synchronized settings would add or change a program the editor runs (language and lint
  servers, git, the terminal shell, the Node.js for JavaScript debugging), you are asked first. **Keep Current
  Programs** is the default and still applies every other setting. Automatic sync waits until you are back in the
  editor before asking, and does not ask again for the same declined change.

## The settings file

Everything is stored in `%APPDATA%\JEditorNative\JEditorNative.ini`. A few keys you might edit directly:

| Key | Meaning |
| --- | --- |
| `lsp/<language id>` | Language server command, for example `lsp/python=pylsp`. Split by quoting rules, never through a shell. |
| `keymap/<Action>` | Shortcuts for an action; empty unbinds it |
| `run/interpreter` | Default Python when a project has none |
| `terminal/shell` | Default terminal command, for example `cmd.exe` |
| `format/<language id>` | Formatter: empty (automatic), `server`, `ruff`, `black`, `autopep8`, `yapf` or `plugin:<id>` |
| `python/packageManager` | `pip` or `uv`; empty chooses automatically |
| `newProject/environmentTool` | `auto`, `venv`, `uv`, `virtualenv` or `conda` |
| `assistant/backend` | The AI Assistant's backend: `api`, `claude`, `codex`, `gemini`, `agy` or `custom` |
| `assistant/command/<id>` | An edited command line for that AI tool |
| `docker/engine` | `auto`, `docker` or `podman` |
| `profile/profiler` | The profiler for Run › Profile |
| `debug/nodeExecutable` | The Node.js for JavaScript debugging; empty uses `node` from `PATH` |
| `todo/words`, `todo/caseSensitive` | The words the TODO window looks for |
| `ui/language` | `en`, `zh_TW`, `zh_CN`, `ja` or a plugin's locale; empty follows the system |
| `mcp/port` | The MCP server's port (default 64342) |

| Environment variable | Meaning |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | Use another folder for settings, plugins and schemes (portable installs) |
| `JEDITOR_FONT_ENGINE=directwrite` | Use DirectWrite instead of GDI, for colour emoji (GDI saves about 35 MB with CJK text) |
