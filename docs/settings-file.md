---
title: Settings file and environment
parent: Reference
nav_order: 1
---

# Settings file and environment

Change settings in **File › Settings…** (`Ctrl+Alt+S`). This page is for scripts, for copying settings between computers and
for the few options that have no page of their own.

## Where it is

| System | Folder |
| --- | --- |
| Windows | `%APPDATA%\JEditorNative` |
| Linux and macOS | `~/.config/JEditorNative` |

| Name | Contents |
| --- | --- |
| `JEditorNative.ini` | Editor preferences and per-project settings, including the saved MCP permission |
| `workflows/templates/` | [Personal workflows](agent-workflows.md), versions and import summaries |
| `workflows/runs/` | Project-specific history and attempts. Re-enter inputs and bind checks when you reopen a run. |
| `workflow-shares/` | Temporary [MCP step summaries](collaboration-ai.md#share-one-workflow-step) and the latest item reports. Copying these files cannot grant access. |
| `snippets.json` | [Your own live templates](plugins.md#live-templates) |
| `plugins` | [Your own plugins](plugins.md) |
| `colors` | [Your own colour schemes](color-schemes.md) |

Close the editor before you edit the file. A key such as `editor/fontSize` is the line `fontSize=` in the section
`[editor]`.

## Programs the editor starts

Command lines are split into arguments by the usual quoting rules and never go through a shell.

| Key | Meaning |
| --- | --- |
| `lsp/<language>` | The language server's command, for example `lsp/python=pylsp` |
| `linter/python` | The command of the checker that runs beside the language server; `none` turns it off |
| `format/<language>` | `server`, `ruff`, `black`, `autopep8`, `yapf` or `plugin:<id>`; empty chooses automatically |
| `run/interpreter` | The Python for projects that have none of their own |
| `terminal/shell` | The shell for new terminal tabs |
| `vcs/gitExecutable` | The Git program; empty uses `PATH` |
| `debug/justMyCode` | Stop and step only in your own code; `true` by default |
| `debug/childProcesses` | Also debug the Python processes that a program starts; `true` by default |
| `debug/nodeExecutable` | The Node.js for debugging JavaScript; empty uses `PATH` |
| `python/packageManager` | `pip` or `uv`; empty chooses automatically |
| `newProject/environmentTool` | `auto`, `venv`, `uv`, `virtualenv` or `conda` |
| `docker/engine` | `auto`, `docker` or `podman` |

The editor asks before imported or synchronised settings change a language server, a checker, the Git program, the shell or
Node.js.

## AI and completion

| Key | Meaning |
| --- | --- |
| `assistant/backend` | Who answers in the AI Assistant: `api`, `openai`, `claude`, `codex`, `gemini`, `agy` or `custom` |
| `assistant/command/<backend>` | The command line of that program, if you changed it |
| `assistant/claude/model` | The Claude model ID, if it is not the default `claude-opus-5-5` |
| `assistant/openai/baseUrl`, `assistant/openai/model` | The address and model of an OpenAI-compatible server |
| `completion/localUrl`, `completion/localModel` | The address and model for completion with a local model |

Keys and passwords are never stored in this file.

## Appearance and editor

| Key | Meaning | Default |
| --- | --- | --- |
| `ui/language` | `en`, `zh_TW`, `zh_CN`, `ja` or a language from a plugin | The system's |
| `appearance/theme`, `appearance/colorScheme` | Theme and editor colours | Feather |
| `appearance/uiScale` | Size of the interface | The system's |
| `appearance/menuBarRow` | Show the main menu in its own row | `false` |
| `editor/fontFamily`, `editor/fontSize` | The font for code | |
| `editor/tabLimit` | How many tabs stay open | `10` |
| `editor/rightMargin` | Column of the margin line | `120` |
| `editor/visualGuides` | More columns with a line | None |
| `editor/stickyLineLimit` | How many enclosing lines stay at the top | `5` |
| `editor/softWrapFiles` | Files whose long lines wrap | `*.md; *.txt; *.rst; *.adoc` |
| `editor/stripTrailingSpaces` | Which lines lose trailing spaces on save | `modified` |
| `editor/semanticColors` | Colour names by what the language server knows about them | `true` |
| `problems/wholeProject` | List problems in files that are not open. The Python language server then keeps the whole project in memory. | `false` |
| `editor/reformatOnSave` | Format on `Ctrl+S` | `false` |
| `editor/autoSaveOnDeactivate` | Save when you switch to another program | `true` |
| `editor/autoSaveIdleSeconds` | Also save after this many idle seconds; `0` is off | `0` |
| `keymap/<command>` | The shortcut of a command, for example `keymap/DeleteLine=Ctrl+Y`; empty removes it | PyCharm's |

## Other

| Key | Meaning | Default |
| --- | --- | --- |
| `project/openMode` | Where a project opens: `ask`, `new` (window) or `this` (window) | `ask` |
| `vcs/updateMethod` | How **Git › Update Project…** joins the commits: `ff-only`, `rebase` or `merge` | `ff-only` |
| `vcs/commitMessageMargin` | Column of the margin in commit messages | `72` |
| `todo/words`, `todo/caseSensitive` | The words that the **TODO** window collects | `TODO`, `FIXME` |
| `updates/check` | Ask GitHub for a new version once a day | `true` |
| `agents/updateApiPrices` | Download public API prices from models.dev daily while **Agents** is visible | `true` |
| `mcp/port` | The port of the [MCP server](collaboration-ai.md#mcp-server) | `64342` |
| `plugins/repository` | The Git repository of the plugin marketplace | The official one |

## Environment variables

| Variable | Meaning |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | Use this folder instead of the settings folder, for example for a portable installation |
| `JEDITOR_MCP_TOKEN` | Required for [headless HTTP](collaboration-ai.md#run-mcp-without-the-editor). Use a fresh random value of at least 32 visible ASCII characters in the server environment. Keep it out of configuration files and logs. |
| `JEDITOR_FONT_ENGINE=directwrite` | Windows only: draw text with DirectWrite, which has colour emoji. Uses about 35 MB more memory with Chinese, Japanese or Korean text. |
| `ANTHROPIC_API_KEY`, `OPENAI_API_KEY` | Keys for the [AI Assistant](collaboration-ai.md#choose-who-answers) |
| `JIRA_API_TOKEN`, `YOUTRACK_TOKEN` | Tokens for [issue trackers](tools.md#tasks-and-contexts) |

For automated checks of the editor itself:

| Variable | Meaning |
| --- | --- |
| `JEDITOR_EXIT_AFTER_MS` | Exit after this many milliseconds, without saving the session |
| `JEDITOR_AGENT_HOME` | Look for the agents' records in this folder instead of your home folder |
| `JEDITOR_SCREENSHOT` | Save a picture of the window to this file before that exit |
| `JEDITOR_DUMP_ACTIONS` | Write all commands and their shortcuts to this file |
| `JEDITOR_PERF_SCRIPT`, `JEDITOR_PERF_REPORT` | Run this [performance script](tools.md#performance-scripts), write a JSON report to the second file and exit |
