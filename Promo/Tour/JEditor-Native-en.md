# JEditor Native · Feature tour

[Watch the video](JEditor-Native-en.mp4) · [All videos](../README.md) · [Download JEditor Native](https://github.com/lightweight-editor/JEditorNative/releases/latest)

The video uses on-screen explanations and instrumental music. The shortcuts below use the default Windows keymap.

If you have the full `Promo` folder on your computer, open the [English tour in the offline player](../index.html?lang=en).
Search for a feature or shortcut and choose a result to play that scene.
Pause the video and use Previous and Next to step through the examples at your own pace.
With a search active, the buttons move between matches. Replay starts the current scene again.

## 00:00 · Review and debug

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 00:00 | Free shipping. Why the $5 fee? | `Python IDE` | Review an AI edit in JEditor Native. Find out what happened to a $50 order. |
| 00:06 | A missing equals sign | `Ctrl + Alt + Shift + K` | Compare against your last review. Even committed edits appear here. |
| 00:12 | A skipped test | `H` | Press H to visit each hint. This test checked the exact shipping threshold. |
| 00:18 | What else changed? | `M` | Check dependencies, CI and diagnostics. Press M to mark a change as reviewed. |
| 00:24 | Leave an inline comment | `C` / `Ctrl + Enter` | Press C and save your comment. Press T to paste it in the agent terminal. |
| 00:30 | Run the missing test | `R` / `U` | Press R to revert the skip. U undoes it. Run again. Expected $0, got $5. |
| 00:36 | Pause on the rule | `Ctrl + F8` | Set a breakpoint and debug the failure. The inline value shows exactly $50. |
| 00:42 | Include $50 again | `pytest` | Restore the equals sign and run again. All three tests pass. |

## 00:48 · Work with agents

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 00:48 | Who needs you? | `Ctrl + Alt + Shift + A` | Resume a chat or put idle agents to sleep. Jump to the next agent waiting for you. |
| 00:54 | Check the cost | `Tokens` | Filter usage by model, project or day. Estimates depend on available logs. |
| 01:00 | Give each job a branch | `Git worktree` | Start agents in separate worktrees. Compare changes and take selected hunks. |
| 01:06 | Hand off a failure | `pytest` | Combine comments and tests in a draft. Save a checkpoint before pasting. |
| 01:12 | Divide the work | `Work plan` | Set scope, dependencies and checks. Follow up and retest the combined result. |
| 01:18 | Set project permissions | `MCP` | Decide whether MCP clients can read, run tests, share a debugger or edit. |
| 01:24 | Ask about this file | `AI Assistant` | Use hosted or local chat and completion. Approve each edit in Claude API agent mode. |
| 01:30 | Edit a file together | `Code With Me` | Invite someone on your local network. Guests can save their own copy. |

## 01:36 · Edit and navigate

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 01:36 | Choose your Python | `.venv` | Create a project and pick an interpreter. Check the environment before installing. |
| 01:42 | Find a file by part of its name | `Shift Shift` | Press Shift twice to find files, symbols, actions and agents. Jump to a line. |
| 01:48 | Map the file | `Ctrl + F12` | Jump to a function with File Structure. Return via bookmarks or recent edits. |
| 01:54 | Trace a call | `Ctrl + B` / `Alt + F7` | Visit the declaration and find usages. Explore call and type hierarchies. |
| 02:00 | Search across files | `Ctrl + Shift + F` | Find and replace with regular expressions. Use structural search to match code patterns. |
| 02:06 | Complete the expression | `Ctrl + Space` | Pick a member and look up its parameters. Read docs and inline type hints. |
| 02:12 | Type on several lines | `Alt + Shift` | Hold Alt and Shift, then click to add carets. Type the same change at each one. |
| 02:18 | Expand a template | `Tab` | Use a live template or add .print after an expression and press Tab. |

## 02:24 · Refactor and test

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 02:24 | Keep the test in sight | `Ctrl + Shift + F12` | Split tabs and hide tool windows. Fold code, turn on sticky lines or open the minimap. |
| 02:30 | Recover a saved edit | `Local History` | Restore a version from Local History. Try scratch files and record macros. |
| 02:36 | Fix a problem in place | `Alt + Enter` | F2 jumps to the next issue. See quick fixes, format with Ruff and optimize imports. |
| 02:42 | Preview a refactor | `Shift + F6` | Rename, change signatures, extract or move. Preview the files before you apply changes. |
| 02:48 | Save a run configuration | `Shift + F10` | Import PyCharm run configurations. Run Django, Flask or FastAPI projects. |
| 02:54 | Step through the code | `F8` / `F7` / `Shift + F8` | Step over, into or out of a function. Inspect frames, watches and expressions. |
| 03:00 | Only fails in a suite? | `pytest + unittest` | Replay pytest cases in order. Trim the list, compare results and rerun across configs. |
| 03:06 | Which lines ran? | `Ctrl + Alt + F6` | Compare coverage, profile with cProfile and benchmark repeated runs. |

## 03:12 · Git and data

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 03:12 | Choose what to commit | `Ctrl + K` | Compare side by side. Commit or undo hunks. Move unrelated edits to another changelist. |
| 03:18 | Follow a branch | `Alt + 9` | Use blame to trace a line. Cherry-pick a commit or reorder commits with interactive rebase. |
| 03:24 | Resolve a conflict | `F7` | Use a three-way merge and visit each conflict. Set work aside with stash or the shelf. |
| 03:30 | Start with an issue | `Alt + Shift + N` | Connect Jira, YouTrack, GitHub or GitLab. Save a context to reopen the same files. |
| 03:36 | Ask for a review | `Ctrl + Shift + K` | Manage submodules. Create or inspect GitHub pull requests and GitLab merge requests. |
| 03:42 | Try a few lines | `Alt + F12` / `Alt + Shift + E` | Open terminal tabs or send a selection to the Python console. Inspect arrays and variables. |
| 03:48 | Check a notebook | `Shift + Enter` | Connect a Jupyter kernel. Run cells and inspect tables, plots and interactive widgets. |
| 03:54 | Query the orders | `SQL` | Start read-only. View relations and export CSV. Use SQLite, PostgreSQL, MySQL or MariaDB. |

## 04:00 · Tools and remote work

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 04:00 | Save an HTTP request | `Ctrl + Enter` | Run an HTTP request and reuse response data. Find fields with JSONPath. |
| 04:06 | Point to a page element | `Ctrl + Shift + C` | Select an element in the built-in browser. Check the selector and styles before sending. |
| 04:12 | Preview your notes | `Ctrl + Alt + Q` | View Markdown, images and media. Draw class diagrams or chart a CSV file. |
| 04:18 | Work over SSH | `SSH + SFTP` | Sync a project, open a remote terminal, run and debug. Deploy files to a host. |
| 04:24 | Rebuild a dev container | `Docker + Podman` | Open the project in its dev container. Manage containers, images and Compose. |
| 04:30 | Take it to a board | `Raspberry Pi + USB` | Debug on a Raspberry Pi over SSH. Upload MicroPython over USB and open a REPL. |
| 04:36 | Set up your workspace | `Ctrl + Alt + S` | Nine themes, four UI languages and custom keys. Import PyCharm colors and browse plugins. |
| 04:42 | Take your settings along | `JSON + Git` | Export preferences to JSON or sync via Git. Projects and interpreters stay local. |

## 04:48 · Advanced tools

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 04:48 | Find a command by name | `Ctrl + Shift + A` | Try five interactive lessons. On Windows, add the editor to the Explorer menu. |
| 04:54 | Compare two copies | `.editorconfig` | Compare files, folders or clipboard text. Check encoding, line endings and indentation. |
| 05:00 | Generate methods | `Alt + Insert` | Override or implement inherited methods. Collect TODOs and jump to reported issues. |
| 05:06 | Choose language tools | `LSP` | The app ships with ty for Python. Install plugins or import TextMate grammars. |
| 05:12 | Trace an API route | `FastAPI` / `Flask` / `Django` | Trace route prefixes across files. Run Django management commands too. |
| 05:18 | Pause only when needed | `Ctrl + Shift + F8` | Set conditions, hit counts or exception breaks. Log a message without stopping the program. |
| 05:24 | Attach to a running app | `Ctrl + Alt + F5` | Attach to Python with debugpy. Debug JavaScript in Node.js or Chrome. |
| 05:30 | Measure editor actions | `Run Anything` | Press Ctrl twice to run a command. Use Help to time editor steps with a performance script. |

## 05:36 · Worktree rehearsal

| Time | Feature | Key or tool | What happens |
| --- | --- | --- | --- |
| 05:36 | Try three Git worktrees | `Git worktree` | Create three worktrees with the source script. Separate the fix, its tests and integration. |
| 05:42 | Why does it pass alone? | `pytest` | Run the currency test before the refund. The refund picks up JPY instead of TWD. |
| 05:48 | Save a failing sequence | `test_order.py` | Compare trials and remove unneeded steps. Debug in order and check a value at a step. |
| 05:54 | Share the test order | `handoff.json + sequence.json` | Pair the handoff and sequence files. Run locally and find the first difference. |
| 06:00 | Check overlapping edits | `billing.py + test_order.py` | Review shared and protected paths. Reassign work and track open questions. |
| 06:06 | Bring the fixes together | `Git` / `worktrees` | Check calls across trees and preview hunks. Apply the selection with one undo per file. |
| 06:12 | Repeat the original order | `pytest` / `integration` | Replay the sequence and run the full suite. Check downstream edits and acceptance criteria. |
| 06:18 | Try it on your project | `MIT` | Open a project. Press Ctrl + Alt + Shift + K to review changes since your last pass. The last frame links to the latest release. |

## Try the shipping example

Reproduce the opening scene and both Facebook clips. You need Git, Python and pytest. From the source root, choose a destination that does not exist yet.

~~~sh
python exe/agent_rehearsal.py ../shipping-practice --shipping
~~~

After the script succeeds, go to `../shipping-practice` and run `python -m pytest -q -rs`. Check which test was skipped, then open that folder in JEditor Native.

1. Press `Ctrl+Alt+Shift+K` to open Review, then `H` to find `@pytest.mark.skip` above `test_free_shipping`.
2. Press `R` to revert that change and run pytest again. Shipping on a $50 order should be free, but the test finds a $5 charge. In Review, `U` undoes the revert.
3. Keep the test enabled. Change `>` back to `>=` in `shipping.py`, save and run again. Expect `3 passed`. Remove the unused `import pytest` to leave both files as they were in the original commit.

## Practise the refund example

Use the rehearsal script from the source tree. It creates a local repository with three worktrees. You need Git, Python and pytest. Choose a new destination folder.

~~~sh
python exe/agent_rehearsal.py ../refund-practice
~~~

See the steps in the [collaboration guide](../../docs/collaboration-ai.md).
