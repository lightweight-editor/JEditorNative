---
title: MCP tools
parent: Reference
nav_order: 6
---

# MCP tools by permission

[繁體中文](zh-TW/mcp-tools.md) · [Connect to the editor](collaboration-ai.md#mcp-server) · [Run without the editor](collaboration-ai.md#run-mcp-without-the-editor)

Both modes expose the same tool names. Use `tools/list` to see the schemas available to this connection.
A saved project permission can lower the level requested with `--access`. Each level includes the tools above it.

| Level | Total tools | What changes |
| --- | ---: | --- |
| `off` | 0 | No tool calls. |
| `read` | 17 | The default. Clients can read files, query code and record replies and progress. Code queries can start external language servers or linters. |
| `run` | 26 | Clients can run tests, start a debugger and evaluate code. A saved configuration can also run tasks before launch. |
| `change` | 27 | Clients can also apply a project-wide rename. |

A question mark after a name marks an optional argument. Omit the question mark in JSON.
`{}` means the tool takes no arguments. Paths can be project-relative or absolute within the project.
Line and column numbers start at 1. Use integers for `line`, `id`, `run_id`, `frame`, `revision`,
`limit` (1 to 1,000) and `wait_seconds` (0 to 45). The `ready_for_review` argument is a boolean.
All other arguments are strings, including `reply_revision` and the debugger's `parameters`.

## Check a connection over standard input

Run `JEditorMcp --headless --project . --access read` in a trusted project folder.
Send each line below as a separate JSON-RPC message. Wait for the response to request 1 before sending the notification.
The notification needs no reply. Wait for request 2 to list the tools and check that `list_files` is available
before sending request 3.

```text
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"guide","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"list_files","arguments":{"limit":3}}}
```

The response with `id` 3 lists up to three files. Check for a JSON-RPC `error` first, then for
`result.isError` and the explanation in `result.content`. Close standard input to end the session.

## Read files and navigate

These tools require `read` access. Use `open_file` before querying the current file in a new headless session.

| Tool | Arguments | Effect |
| --- | --- | --- |
| `list_files` | `filter`?, `limit`? | List files whose relative path contains the filter text. |
| `search_text` | `query`, `limit`? | Find literal text in project files. Each match includes the path and line. |
| `read_file` | `path` | Read up to 1 MiB. The editor includes unsaved edits. Headless mode reads a UTF-8 file from disk. |
| `open_file` | `path`, `line`? | Open the file in the editor or select it in the headless session. |
| `get_open_files` | `{}` | List open files and mark the current one. |
| `get_current_editor` | `{}` | Read the current path, position and selection. A headless selection is always empty. |

For example, in the [refund exercise](collaboration-ai.md#practice-with-three-worktrees), use this object
as the `params` of `tools/call`. The result includes `test_order.py`.

```json
{"name":"list_files","arguments":{"filter":"test_order.py","limit":10}}
```

## Inspect code

These tools require `read` access. For queries about a symbol, copy the spelling from the specified line.

| Tool | Arguments | Effect |
| --- | --- | --- |
| `get_problems` | `changed_since`?, `path`? | Check one file or the files changed since `last_commit` (default) or `last_review`. |
| `get_symbols` | `path` | List classes, functions and variables with their line numbers. |
| `go_to_definition` | `path`, `line`, `symbol` | Locate the definition of the symbol as written on that line. |
| `find_references` | `path`, `line`, `symbol`, `limit`? | Find uses of the symbol, including its declaration. |
| `preview_rename` | `path`, `line`, `symbol`, `new_name` | Preview edits without applying them. Use the same arguments to apply a rename at `change`. |

## Read results and report progress

These tools also require `read` access. Review replies and worktree notes can persist after the client exits.

| Tool | Arguments | Effect |
| --- | --- | --- |
| `get_test_results` | `limit`?, `run_id`?, `wait_seconds`? | Read a run and its failures. Without an ID, this returns the latest run. |
| `get_review_comments` | `{}` | Read open comments, their IDs and current locations. |
| `resolve_review_comment` | `id`, `note`, `reply_revision`? | Reply to one comment. Include `reply_revision` whenever the comment supplies it. |
| `report_progress` | `note`, `ready_for_review`? | Put one line of up to 200 characters on the worktree. Set `ready_for_review` to `true` to request review. |
| `get_workflow_step` | `{}` | Read the shared items and their current revisions. The owner must have an active share. |
| `report_workflow_progress` | `share_id`, `step_id`, `version`, `attempt_id`, `item_id`, `revision`, `status`, `note`? | Update one shared item for the owner to check. [See the field mapping](#report-one-workflow-item). |

### Report one workflow item

The owner must [share a step](collaboration-ai.md#share-one-workflow-step) from an active workflow.
Every client with read access to the same project and settings folder can read the selected text while the dialog stays open and the share is valid.
Clients see revisions but cannot read each other's notes.

1. Call `get_workflow_step` with `{}`. Use its `structuredContent` object.
2. Copy `share_id`, `step_id`, `version` and `attempt_id` unchanged into the arguments for `report_workflow_progress`.
3. Select one entry in `items`. Use its `id` as `item_id` and its current `revision` as an integer. The goal's ID is `@goal`.
4. Set `status` to `working`, `blocked` or `ready_for_review`. If needed, add a one-line `note` of up to 200 characters. Leave out secrets and local paths.

A successful report returns `item_id`, `status` and the next `revision`. If the response is lost, repeat the same arguments.
If someone else updated the item, check with the owner before using a newer revision.
A report never marks a requirement as verified. The owner [accepts the result](agent-workflows.md) in the editor.

## Run tests and debug

These tools require `run` access. Use a trusted project. For a named `configuration`, omit both `target` and `parameters`.
Pass the run ID to `get_test_results` to follow the correct test run, even when another starts later.

| Tool | Arguments | Effect |
| --- | --- | --- |
| `run_tests` | `configuration`?, `target`? | Use a test file, folder, pytest node ID or saved configuration. Omit both arguments for the whole project. Keep the returned run ID. |
| `stop_tests` | `run_id` | Stop the specified test run. |
| `start_debugging` | `configuration`?, `parameters`?, `stop_on`?, `target`?, `wait_seconds`? | Choose a Python script, a pytest node or a saved configuration. For `stop_on` use `unhandled` (default) or `raised`. |
| `get_debug_state` | `frame`?, `wait_seconds`? | Read the stop reason, controller, stack, variables and new output. Frame numbers start at zero. |
| `debug_control` | `action`, `wait_seconds`? | Choose `continue`, `step_over`, `step_into`, `step_out`, `pause` or `stop`. |
| `evaluate` | `expression`, `frame`? | Run a Python expression in a stopped frame. The expression can change program state. |
| `list_breakpoints` | `{}` | List breakpoints for this session. |
| `set_breakpoint` | `path`, `line`, `condition`?, `log_message`? | Set or update a breakpoint. With `log_message` the debugger prints a message and continues. |
| `remove_breakpoint` | `path`, `line` | Remove the breakpoint on this line. |

Headless sessions run locally and keep their own breakpoints. To use a remote environment or let someone
take control in the editor, [connect to the editor](collaboration-ai.md#debug-together).

## Apply a rename

This tool requires `change` access.

| Tool | Arguments | Effect |
| --- | --- | --- |
| `rename_symbol` | `path`, `line`, `symbol`, `new_name` | Rename a symbol throughout the project. Review `preview_rename` first. Headless mode changes files on disk. |
