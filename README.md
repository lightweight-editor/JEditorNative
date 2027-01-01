# JEditor Native

Review an agent's changes, debug a failing test and finish the fix in one Python editor for Windows, Linux and macOS.
JEditor Native remembers the changes you have seen, even across commits. It uses PyCharm's default shortcuts.

**[User guide](https://lightweight-editor.github.io/JEditorNative/)** ·
[Download](https://github.com/lightweight-editor/JEditorNative/releases/latest) ·
[繁體中文](README/README_zh-TW.md) · [简体中文](README/README_zh-CN.md)

[![Review an AI edit, debug a shipping fee and fix a refund across worktrees](Promo/Tour/JEditor-Native-en.jpg)](Promo/Tour/JEditor-Native-en.md)

Follow a $50 order through review and debugging, then combine changes from two Git worktrees to fix a refund.

[Read the tour step by step, with shortcuts](Promo/Tour/JEditor-Native-en.md)

[Windows commands in English, 繁中 and 简中](Promo/Commands/JEditor-Native-Commands-zh-TW.md) · [Try the examples](#examples) · [Import a workflow](#turn-a-checklist-into-a-workflow) · [Headless MCP](#connect-an-mcp-client-without-opening-the-editor)

## Download

Get the file for your system from the **[latest release](https://github.com/lightweight-editor/JEditorNative/releases/latest)**.
The editor runs on its own. To run Python code, select a Python interpreter in your project.

| System | File | Start |
| --- | --- | --- |
| Windows 10 or 11, x64 | `…-windows-x64.zip` | Unzip and run `JEditorNative.exe` |
| Linux x64 | `…-linux-x64.tar.gz` | Extract and run `JEditorNative/install.sh` |
| Linux ARM64, Raspberry Pi 4 and 5 | `…-linux-arm64.tar.gz` | The same |
| macOS 15 or later, Apple silicon | `…-macos-arm64.zip` | Move the app to Applications. It is not notarised, so allow it once in Privacy & Security. |

The Linux packages need glibc 2.38 or newer, such as Ubuntu 24.04 or Debian 13. [Install](docs/install.md) has the details,
the optional programs and the differences between systems.

## Examples

The workflow and headless MCP examples use features added after `v0.1.0.141`.
[Choose a development build or build the server separately](docs/install.md#agent-workflows-and-headless-mcp).

### Review a change in a Git project

Open a project with changes and press `Ctrl+Alt+Shift+K`. If `JEditorNative` is on your PATH, you can also
run `JEditorNative --review` in the project folder. The first review compares your files with the latest commit.

1. Press `H` to move between hints, such as a test that someone skipped.
2. To leave a comment on a line, press `C`, type “What happens if the coupon has expired?” and press `Ctrl+Enter`.
3. Press `M` to mark the current change as seen. The next unseen change opens automatically.

[Review changes and send comments to an agent](docs/review-ai-changes.md)

### Run and debug a discount calculation

Choose **New Project…**, select a Python interpreter in **Settings › Python Interpreter** and save this as `main.py`.

```python
def discount(amount, code):
    if code == "WELCOME10":
        return amount * 0.10
    return 0.0


print(discount(80, "WELCOME10"))
print(discount(80, "EXPIRED"))
```

Press `Ctrl+Shift+F10`. The **Run** window shows `8.0` and then `0.0`. Click the gutter beside `if code`
and press `Ctrl+Shift+F9`. At the first stop, `code` is `"WELCOME10"`. Press `F9` to see it change to `"EXPIRED"`.
The editor may offer to install `debugpy` on the first run. [First project walkthrough](docs/first-project.md)

### Turn a checklist into a workflow

Open a project. Choose **Tools › Agent Workflows… › Templates › Import…**. Choose **Paste text…**, select **Markdown** and paste these lines.

```markdown
- [x] Check the refund currency
- [ ] Review the test for two customers
```

1. Choose **Select available items**. Leave **Chain list items in the order selected** checked, then choose **Continue to editor**.
2. Enter `refund-check` as the ID and `Refund review` as the name. Choose **Review definition**.
3. Check the two stages. The second step waits for the first. Verify the first step again, even though the checklist marked it `[x]`.
   Choose **Use definition** and confirm to save a personal template, or cancel to discard it.

| Select the steps to import | Check the order before saving |
| --- | --- |
| [![Two selected Markdown items with their original text](docs/assets/images/workflow-import-en.png)](docs/assets/images/workflow-import-en.png) | [![The refund review has two manual steps in separate stages](docs/assets/images/workflow-preview-en.png)](docs/assets/images/workflow-preview-en.png) |

Previewing a workflow leaves project files untouched and starts no agent or command.
Try the [independent review](plans/agent-workflows/review.workflow.json) or [two assignments](plans/agent-workflows/refund.workflow.yaml)
with the [refund exercise](#reproduce-a-test-that-fails-only-in-a-suite). The examples use Traditional Chinese for the instructions.

### Connect an MCP client without opening the editor

Save your changes. In a trusted project, with `JEditorMcp` on your PATH, run the following command.

```sh
JEditorMcp --headless --project . --access read
```

The server waits for MCP messages on standard input. A client can start it with an absolute project path and
call `list_files` to check the connection. See the [client configuration](docs/collaboration-ai.md#run-mcp-without-the-editor)
and [tools by permission](docs/mcp-tools.md).

### Reproduce a test that fails only in a suite

With Git, Python and pytest installed, run this from the JEditor Native source folder. Use a new destination.

```sh
python exe/agent_rehearsal.py ../refund-practice
cd ../refund-practice/integration
python -m pytest -q test_order.py -k test_refund
python -m pytest -q test_order.py
```

The refund test passes alone. In the full file, the first test sets another customer's currency to JPY.
The refund then returns JPY instead of TWD. The [three-worktree exercise](docs/collaboration-ai.md#practice-with-three-worktrees)
shows how to apply the fix and a regression test from the two other worktrees. The exercise runs locally without an agent.

## What it does

- **[Review what AI changed](docs/review-ai-changes.md)**: read everything that changed since your last review with a few keys, also when it was
  committed or you never opened the file. Hints mark skipped tests, new dependencies and new lines that no test ran.
- **Work with several agents**: start Claude Code, Codex or another agent in a worktree of its own, see which one is working, waiting for
  you or done, and send it your review comments, failed tests, problems or the state of the debugger.
  [Reproduce a pytest failure in order](docs/run-debug-test.md#reproduce-a-failure-in-order),
  [split the work](docs/collaboration-ai.md#split-a-handoff-and-check-the-combined-result) and
  [bring selected changes into the editor](docs/git.md#bring-selected-changes-into-the-editor) with one undo per file.
  [Practice with three worktrees](docs/collaboration-ai.md#practice-with-three-worktrees) offline and check both assignments before handing them off.
- **[Use your own workflow](docs/agent-workflows.md)** to combine checklists, `SKILL.md` or `AGENTS.md` instructions and local tests.
  [Import](docs/workflow-import.md) JSON, restricted YAML, scripts or selected CI steps. Review what transfers, connect the checks
  to local configurations and resume a run from its history. You decide when to accept the result.
- **See every agent and what it costs**: more than 20 coding agents, among them Claude Code, Codex, Gemini CLI, Antigravity CLI, Copilot CLI
  and OpenCode, are found on this computer without any setup. Most show their tokens and estimated cost, by model, agent, project or day.
- **Choose what agents can do over MCP** for each project. They can query language servers, run tests and share a debugging session.
  [Share one workflow step](docs/collaboration-ai.md#share-one-workflow-step) to collect progress reports.
  Close the sharing dialog to revoke access. You still verify the result.
- **Commit with Git**: compare side by side, commit or undo parts of a file, changelists, history graph, interactive rebase, three-way merge,
  shelf, submodules, GitHub pull requests and GitLab merge requests.
- **Run and debug**: run configurations, including PyCharm's; breakpoints, watches and values in the code; pytest and unittest;
  coverage and profiling. Django, Flask and FastAPI are recognised.
- **Ask an assistant**: chat and line completion use Claude, Codex, Gemini or a model on your computer, and you approve each change that
  agent mode makes.
- **Edit**: completion, multiple carets, live and postfix templates, folding, split views, a minimap, bookmarks, local history.
- **Understand code**: go to declaration, find usages, call and class hierarchies, diagrams, structural search, live problems.
- **Refactor**: rename, change signature, extract, inline, move, safe delete and more, always with a preview.
- **Tools**: terminal, Python console, Jupyter notebooks with widgets, databases, HTTP requests, Docker and Podman.
- **Work elsewhere**: projects on SSH hosts and in containers, debugging on a Raspberry Pi, MicroPython boards.
- **Collaborate**: edit a file together over the local network.
- **Make it yours**: nine themes, PyCharm colour schemes, any shortcut, four languages, more than 80 plugins.

| Review what AI changed | Debug, with values in the code |
| --- | --- |
| ![The Review window with a hint about a skipped test](docs/assets/images/review-en.png) | ![The debugger paused at a breakpoint](docs/assets/images/debug-en.png) |
| **Compare and commit** | **Nine themes** |
| ![A file compared with its last commit](docs/assets/images/commit-en.png) | ![The editor in the Feather Light theme](docs/assets/images/light-en.png) |

Coming from PyCharm? The [feature map](docs/pycharm-feature-map.md) says what is the same, what differs and what is missing.

## Why

When AI writes most of the code, you open an editor to look at it, not to type all day, and that should cost very little. From starting the
program to the first difference on screen, and the private memory with everything the editor started, such as language servers:

| | First difference | One worktree | Three worktrees |
| --- | --- | --- | --- |
| **JEditor Native** | **1.1 s** | **72 MiB** | **211 MiB** |
| VS Code, as installed | 2.7 s | 1,054 MiB | 1,997 MiB |
| VS Code with the Python extension | 2.8 s | 1,616 MiB | 3,536 MiB |
| PyCharm, without a Pro subscription | 3.9 s | 2,077 MiB | 2,005 MiB |

*Windows 11, December 2026, median of up to five launches. The others do more with that memory: PyCharm indexes the whole project, and VS Code has
far more extensions. The [comparison](docs/comparison.md) has the method, the script and where JEditor Native does worse.*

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

| Goal | Guides |
| --- | --- |
| Begin | [Install](docs/install.md) · [Your first project](docs/first-project.md) · [The window](docs/interface.md) · [Shortcuts](docs/shortcuts.md) |
| Write code | [Editing](docs/editing.md) · [Navigation and search](docs/navigation.md) · [Code intelligence](docs/code-intelligence.md) |
| Run and share it | [Run, debug and test](docs/run-debug-test.md) · [Git](docs/git.md) |
| Work with agents | [Workflows](docs/agent-workflows.md) · [Import sources](docs/workflow-import.md) · [Local checks](docs/workflow-checks.md) · [Share a step](docs/collaboration-ai.md#share-one-workflow-step) · [MCP tools](docs/mcp-tools.md) |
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
