---
title: Collaboration and AI
nav_order: 14
---

# Collaboration and AI

- [Code With Me](#code-with-me): edit a file together
- [AI Assistant](#ai-assistant): ask about your code, or let the assistant change it
- [Line completion](#line-completion): finish the current line, online or offline
- [MCP server](#mcp-server): let another AI program read your project
- [Agent workflows](agent-workflows.md) combine [existing instructions and checks](workflow-import.md) with verified handoffs.

The **Agents** panel downloads public API prices by default. You can turn this off in **Settings › General**.

## Code With Me

Several people on the same network edit one file at the same time.

**To share a file**

1. Open it and choose **Tools › Code With Me › Share Current File…**.
2. Enter the name that the others will see.
3. An invitation that starts with `jeshare:` is copied to the clipboard. Send it to the others.

Windows may ask whether `JEditorShare.exe` may accept connections. Allow it on private networks.

**To join**

1. Copy the invitation and choose **Tools › Code With Me › Join Session…**.
2. Enter your name. The file opens in a new tab.

**During the session**, **Tools › Code With Me › Participants** lists who is there and
**Tools › Code With Me › End Session** ends it. Guests work on a copy: when they save, they save their own copy and not the
host's file.

**Security.** The invitation contains a random key, and every message is encrypted with AES-256-GCM. Anyone who has the
invitation can edit the file until you end the session, so send it only to people you trust.

## AI Assistant

**Tools › Agents and Assistant › AI Assistant** opens a chat about your code. Tick **Include the current file** to send that file with your question.
`Ctrl+Enter` sends, **Stop** interrupts, and **New Chat** starts over.

### Choose who answers

| Choice | What you need |
| --- | --- |
| Claude API | An Anthropic account. Run `ant auth login` in a terminal or set `ANTHROPIC_API_KEY`, then restart the editor. **Model…** chooses the model. Requests are billed to that account. |
| OpenAI-compatible API | A server such as OpenAI, Ollama, llama.cpp, LM Studio or vLLM. **Endpoint…** sets its address and model. `OPENAI_API_KEY` is sent only to `https` addresses. |
| Claude Code, Codex CLI, Gemini CLI, Antigravity CLI | The program, installed and signed in |
| Custom command | Any program that reads a question and prints an answer |

**Model…** lists the current Claude models, and **Other Model…** takes any model ID. The choice also applies to **Complete Line
with AI**. Claude Opus 5.6 and Claude Fable 5.2 need an account that keeps data for 30 days; if yours does not, use Claude Opus 5.5,
the default.

The editor never stores a key, and never passes one to the command-line programs; those use their own sign-in and their own
permissions. **Command…** changes how a program is started. Programs run in the project folder and get the question on
standard input, or in place of `{prompt}`.

### Agent mode

With the Claude API, tick **Agent mode** to give the assistant a task in your project. It reads and searches files, and
proposes changes.

- You see every change before it happens and choose **Apply** or **Reject**.
- An applied change goes into the editor unsaved, and `Ctrl+Z` undoes it.
- It cannot touch hidden files, such as `.git` and `.venv`, or anything outside the project.
- It stops after 30 rounds and asks whether to go on.

## Line completion

Three commands finish the current line. The suggestion appears in grey at the caret. Press `Tab` to accept it,
`Ctrl+Right` to accept one word or `Esc` to dismiss it. If you type the same text, the rest stays.

| Command | Keys | Uses |
| --- | --- | --- |
| **Tools › AI Completion › Complete Line with AI** | `Alt+Shift+\` | The assistant you chose above |
| **Tools › AI Completion › Complete Line Locally** | `Ctrl+Alt+\` | Nothing but your project: it learns which lines follow which in your own code. At most about 25 MB of memory. |
| **Tools › AI Completion › Complete Line with Local Model** | `Ctrl+Alt+Shift+\` | A model that you run with Ollama, llama.cpp or LM Studio |

Set up the local model in **Tools › AI Completion › Configure Local Model…**. Only addresses on this computer are accepted, so
your code never leaves it.

## MCP server

An MCP client can work with the project in the editor or [run without the editor](#run-mcp-without-the-editor).
The [MCP tool reference](mcp-tools.md) lists the arguments and permissions for both modes.
To share the open window and its unsaved changes, follow these steps.

1. Choose **Tools › MCP Server › Copy Client Configuration**.
2. Paste the command into a terminal, or the JSON into the other program's settings.

You need to do this only once. The other program finds the window that has its folder open, also after you restart the editor,
and every Git worktree reaches its own window. If the project is not open, the program is told to ask you. Add
`--start-editor` after `--stdio` to have the editor start in the system tray instead.

### Choose what it may do

The choice belongs to one project, and you can change it at any time under **Tools › MCP Server** or in the status bar.

| Choice | The other program can |
| --- | --- |
| **No Access** | Do nothing |
| **Read the Project** (default) | List, read and search files, see what is open, open a file in the editor, read and answer your [review comments](review.md#hand-your-comments-back), write a progress note and report on [items you share](#share-one-workflow-step) |
| **Read, Run Tests and Debug** | Also run your project's code |
| **Read, Run and Change Files** | Also change files |

Tools that you have not allowed are not offered to the other program. Exported settings never include this choice.

### Progress notes

A connected agent can write one line about what it is doing, and say when its changes are ready for review. You see it in the
**Progress** column of **Git › Worktrees…**. When an agent whose state the editor cannot see says that it is ready, you get a notification
with **Review Changes**. The note stays on this computer and is not written to your repository.

The agent is asked to do this when it connects. If it forgets, add a line to its instructions, for example in `CLAUDE.md` or `AGENTS.md`:
"When you finish, call report_progress with ready_for_review."

### Share one workflow step

By default, clients see no workflow data. You can share one step per project with **all MCP clients that have
read access**. This includes `--headless` clients using the same project folder and local settings. A different
worktree or a subfolder gets its own permissions and shares.

1. In **Agents › Workflows**, select a run and a step, then choose **Share over MCP…**.
   Check the goal and any pending criteria you want to share. Checkboxes start empty. **Client preview**
   shows the exact text. Input references appear as `[input]`. The dialog excludes lines with common
   credential patterns or absolute paths. Check the remaining text for private details.
2. Pick a duration from 5 to 60 minutes and choose **Share Selected Items**. Leave the dialog open.
   Use **Refresh Progress** to review the latest report for each item. Clients cannot read the report notes.
3. Choose **Stop Sharing** or close the dialog to revoke access. Expiry, a new attempt and a change of version
   also end the share. Reopening requires a fresh selection. Revocation cannot recall copies a client already read.

JEditor keeps the selected text and the latest reports in `workflow-shares` under its local settings folder.
It removes the file when the share ends. If the editor exits unexpectedly, a file can remain on disk.
MCP clients cannot reopen the share from that file.

Clients call `get_workflow_step` and use the [returned item and revision](mcp-tools.md#report-one-workflow-item)
with `report_workflow_progress`. These reports stay separate from the worktree notes in `report_progress`.
They cannot run checks, change permissions, confirm steps or accept work.
If the client cannot see the step, [check the folder and the share](troubleshooting.md#mcp-and-agent-workflows).

### Answers from the language servers

Other programs get the same answers that you see in the editor, including for text you have not saved:

- The problems in one file, or in every file changed since the last commit or your last review
- The uses and the definition of a symbol, and the outline of a file
- What renaming a symbol would change. Doing it needs **Read, Run and Change Files**

Each file is checked again for each question. When a language server is still working, the answer says that it is incomplete.
After a rename, files that have unsaved work of yours are changed in the editor only.

### Tests

With **Read, Run Tests and Debug**, other programs can start tests: a file, a folder, one test or one of your saved test
configurations. They run with the project's interpreter, remote host or container. You see the same run in the **Tests** window,
and the status bar says when one starts. Your unsaved changes are not saved for you: the tests use the files on disk, and the
other program is told which files differ.

Reading results needs only **Read the Project**, so a program can also look at the tests you ran yourself.

### Debug together

With **Read, Run Tests and Debug**, another program can also debug a Python file, a test or one of your run configurations. It
sets breakpoints, starts the session, steps, reads the call stack and variables, and evaluates expressions. It uses the same
session as your **Debug** window, on this computer, on a remote host or in a container.

While it debugs, the status bar shows **AI is debugging: Take Over**, and the line it stopped at is marked in files you have open.
It opens no files and takes no focus.

- **Take Over** gives you control and opens the place where the program stopped. Pressing Resume or a step key does the same.
  The other program can still look, but it cannot continue, step, evaluate or change breakpoints.
- **Hand Back**, above the Debug window, gives control back, and the other program goes on from there.
- When you start a session yourself, you control it. Use **Hand to AI Client** to hand it over.

What it evaluates appears in the Debug console. If the program disconnects or loses the permission, control returns to you.

### Run MCP without the editor

Use `JEditorMcp --headless --project FOLDER` for a script, a build machine or a separate worktree. It serves the
exact folder you choose, even inside a larger repository. Omitting `--project` selects the working directory.
It never starts the editor or attaches to a window. Save your changes first.

With `JEditorMcp` on your PATH, try this in a trusted project folder. You can also [build just the server](building.md#build-only-the-mcp-server).

```sh
JEditorMcp --headless --project . --access read
```

The server waits for an MCP client on standard input. If you ran the command directly, press Ctrl+C to exit.
To [test the connection](mcp-tools.md#check-a-connection-over-standard-input), initialize it, request `tools/list` and call `list_files`.

For a client that accepts an `mcpServers` entry, replace both paths in this example. On Linux and macOS use
`JEditorMcp` without the `.exe` suffix.

```json
{
  "mcpServers": {
    "jeditor-native": {
      "command": "C:/JEditorNative/JEditorMcp.exe",
      "args": ["--headless", "--project", "D:/projects/demo", "--access", "read"]
    }
  }
}
```

Start with a trusted project. Even a code query can start a language server or linter. `--access` limits this process.
The editor's saved permission for the same folder can lower that limit, including while the process is running.
The command leaves the saved permission unchanged. Use `tools/list` to see the current tools. Both modes list
0, 17, 26 or 27 tools at the four levels below. The workflow tools require an active share to return any data.

| Level | What it allows |
| --- | --- |
| `off` | Connect and ping, with no tools available. |
| `read` (default) | Read UTF-8 files up to 1 MiB, search, check code, preview a rename, read test results and handle review comments and progress notes. Replies and notes persist in the local review store. |
| `run` | Also run local tests, debug Python and evaluate expressions. This can execute project code and saved before-launch tasks. |
| `change` | Also apply `rename_symbol` to saved files. Check `preview_rename` first. |

`open_file` sets the current file and line for this process. The selection is empty. Test IDs, breakpoint changes
and debugging belong to the session. Use `get_test_results` with the ID from `run_tests` to wait for results.
Use `stop_tests` or `debug_control` with `action` set to `stop` to stop a running program. For remote or container
runs and a debugger you can take over, connect to the editor with `--stdio`.

Standard input and output carry one JSON-RPC message per line. Closing input ends the session and stops its runs.
To share that session over local HTTP, set `JEDITOR_MCP_TOKEN` to a fresh random value of at least 32 visible ASCII
characters in the server's environment and add `--http 0`. Keep stdin open. The server prints its
`http://127.0.0.1:PORT/mcp` address on stderr. Use POST with `Authorization: Bearer <token>`. A requested port
that is busy falls back to a free port. Keep the token out of command lines, logs and the repository.

### See what each agent is doing

When an agent works in the project, the status bar says whether it is working, needs you or is done. A click takes you to its
terminal, or to the [review](review.md) once it is done. The terminal's tab and **Git › Worktrees…** show the same.

You get a notification when an agent has waited for you for five seconds, and when one finishes something that took more than ten.
When the editor is in the background, it is a system notification. Change this in **Settings › System Settings**.

In the editor's own terminal this works by itself with agents that show their state in the terminal's title or send notifications.
Claude Code that you [start from the worktree list](git.md#start-an-agent-in-a-worktree) reports exactly. For exact results everywhere
else, let the agent report its state:

1. Choose **Tools › MCP Server › Copy Status Hooks**, then **Claude Code** or **Codex**.
2. Add the copied text to `~/.claude/settings.json` or `~/.codex/hooks.json`. If the file has a `hooks` section already, add the
   entries to it. Codex asks you to trust new hooks: run `/hooks` in Codex.

The hooks only write a small file in the editor's settings folder on this computer. It holds the agent's name, its folder, its state
and what it is waiting for, and never your prompts or the agent's answers.

### Control agents and see what they use

The **Agents** window on the right is open when you first open a project. The **robot icon** closes and opens it, and the editor remembers
which you prefer. A dot on the icon says that an agent of this project needs you, is working or is done.

**Running** lists every agent that runs on this computer, in the editor or in any other terminal, with this project's first. There is
nothing to set up. Each line has the project, the state, what the conversation has cost so far and how much memory the agent uses, and the line
above adds them up.
Once an agent has stopped, its line also shows what it said last. Its tick turns grey when you have looked at it.

If an agent starts the editor, each agent you start in an editor terminal still gets its own row. When two agents work in one
folder, the editor remembers their conversation matches for this session so alternating replies keep their place. If the folder is
unreadable and several records could match, the conversation stays blank.

| Agent | State | Cost |
| --- | --- | --- |
| Claude Code, Codex, Gemini CLI, Antigravity CLI, Copilot CLI, OpenCode, Kilo CLI, Qwen Code, Pi | Yes | Yes |
| Kimi CLI, Droid, Goose, Crush | Only that it runs | Yes |
| Cursor CLI, Amp, Aider, Cline CLI, Kiro CLI, Auggie, Grok Build, Mistral Vibe, Junie | Only that it runs | No |

What an agent shows depends on what it records on this computer. The last group records no usage here that the editor can rely on.

- **Waiting for you** is certain for Claude Code, Antigravity CLI and agents with [status hooks](#see-what-each-agent-is-doing). Others can show
  as working while they wait, unless they ring the bell or send a notification in one of the editor's terminals.
- A new agent appears within 15 seconds. Agents in a container or on another computer are not found.
- Agents in **WSL** appear within a minute, marked with their distribution. The editor only asks distributions that are running already and never
  wakes one. Of these agents, only Claude Code shows its state, up to 30 seconds late. None shows its cost or memory, and none can be let to rest or
  continued from here. An agent that you start in WSL from one of this window's terminals can be controlled like any other.

| To | Do this |
| --- | --- |
| Start an agent in this project | **+**, then choose the agent and what it should do |
| Start one on a branch of its own | **Worktrees…** ([more](git.md#start-an-agent-in-a-worktree)) |
| Tell an agent something | Type below the list and press `Enter`. It is sent at once |
| Stop what it is doing | **Interrupt**, the same as `Esc` in its terminal |
| Answer it, or read along | **Go to Its Terminal**, or double-click the agent |
| Look at its changes | **Review Changes** |
| Free the memory of one that is done | **Let It Rest** ([more](#let-a-finished-agent-rest)) |

Only agents in this window's terminals can be controlled; the others can be watched and reviewed. While an agent waits for your approval, answer
it in its terminal: text from here could pass for the answer.

The lower half shows the tokens and the estimated cost of every agent with **Yes** under **Cost**, today or for a longer time, by model, agent,
project or day. Hold the pointer over a line to see input, output and cache. The numbers come from the records that the agents keep on this
computer, so they include what you did outside the editor. The first look at a long time can take a minute, and the numbers grow while it reads.

Click the refresh button to the right of the **Agents** tabs or beside the usage filters. Both reread local quota reports and
recalculate Claude Code usage from the start of each log in the selected period, including active conversations that began earlier.
Choose **All time** before refreshing to include older logs. Automatic updates normally read only new entries.

Token counts and subscription percentages come from different records. Refreshing cannot fetch a newer percentage
from Claude Code. If the report is over 30 minutes old, the panel shows when Claude Code reported it.
For a missing five-hour limit or an old report, see the Claude Code status line instructions below.
If you enabled Antigravity queries, the editor still asks at most once every 10 minutes.

While **Agents** is visible, the editor checks [models.dev](https://models.dev) for API prices once a day. It downloads the public catalog
without sending your model names, usage or conversations. The date below the list shows the last successful update. Offline, the editor
uses saved prices or the built-in table. To stop downloads, clear **Settings › General › Update API prices from models.dev once a day**.

- **The cost is an estimate** at public API prices. When rates change, the editor recalculates estimates for available logs in the selected range.
  Deleted logs and earlier amounts from agents that provide only running totals keep their previous estimates. With a subscription you do not pay this amount. When an agent
  recorded a cost of its own, that one is used. **Price unavailable** means the editor counted tokens but has no price for them.
  A `+` after an amount means the estimate covers only some of the tokens.
- **Crush** records a cost but no usable token count, so its tokens show as `–`.
- **On Linux**, OpenCode, Kilo CLI, Antigravity CLI, Goose and Crush need the system's SQLite library (`libsqlite3.so.0`), which most
  distributions install already.

#### Go to the next agent that needs you

Press `Ctrl+Alt+Shift+A`, or choose **Tools › Agents and Assistant › Next Agent That Needs You**. It goes through the agents in the terminals of all editor windows: first
those that wait for you, the longest waiting first, then those that are done and that you have not looked at. An agent that waits opens in its
terminal, and one that is done in the [review](review.md) of its project. The shortcut works in the terminal too, so you can answer one agent and press
it again for the next.

To choose what to handle first, open **Agents › Needs You**. It lists the same turns as the shortcut, with the folder,
time and a summary when available. Click a row or select it and press `Enter`. Opening the list leaves completed turns
unread. Questions stay on the list until the agent moves on. A row from an earlier turn cannot open a later one.
Opening a completed turn for review marks only that turn as read. Opening the project's Review panel leaves read status unchanged.

To go to a certain agent, press `Shift` twice and choose the **Agents** tab. It lists all running agents and the other worktrees of the project.

#### Go on with an earlier conversation

Open the **Conversations** page of the **Agents** window. It lists earlier conversations with agents on this computer, the newest first, by the
title that the agent gave them or the first thing you said. Search by title, folder or agent, or switch to **All projects**.

Select one and press **Continue Here** or `Enter`. The agent starts in a terminal of this window, in the conversation's own folder, and nothing is
sent until you type. If the conversation still runs in this window, the button goes to its terminal instead. If it runs in another terminal, end
it there first.

- **Works with** Claude Code, Codex, Gemini CLI, Antigravity CLI, Copilot CLI, OpenCode, Kilo CLI, Qwen Code, Kimi CLI, Pi, Droid, Goose and Crush.
- **When you close a project while agents still run**, the editor offers to continue their conversations the next time you open it.
- One-off runs such as `claude -p` or `codex exec`, and conversations of sub-agents, are left out.

#### Let a finished agent rest

An agent keeps hundreds of megabytes while it waits for its next task. When one is done, select it and press **Let It Rest**. The editor ends it,
closes its terminal and keeps it in the list. To go on, press `Enter` on it: the agent starts again with the same conversation. Resting agents
stay in the list when you close the project. `Delete` takes one off the list, and its conversation remains on the **Conversations** page.

- **What you typed but did not send**, and the terminal's earlier output, are lost.
- **An agent cannot rest while programs that it started still run**, such as a development server, or while something else runs in its terminal,
  because they would end with it. The editor names them. Helpers that began together with the agent, such as MCP servers, do not count.
- **Works with** agents in this window's terminals whose state is known and whose conversations can be continued.

#### See what is left of your plans

The status bar shows an icon, a bar and a percentage for each agent: what is left of the limit that runs out first. Click it to open the
**Agents** window, where the top lists every limit with its reset time. A ring around each icon shows the same percentage. Bars turn yellow at
20 % left and red at 5 %.

| Agent | How its limits get here |
| --- | --- |
| Codex | By themselves, each time it answers |
| Claude Code | By themselves, but its own record can be old; the time is then shown instead of the reset. To keep it current, right-click the limits, choose **Keep Claude Code's Limits Current…** and then **Connect**. This adds the editor to the status line in Claude Code's `settings.json` and changes nothing else there. A status line of your own keeps working, and the limits arrive with the next answer. On Windows, paths with backslashes in your command are written with forward slashes, because Claude Code runs it through Git Bash. After you move or delete that copy of the editor, connect again from the new location |
| Antigravity CLI | Click **Show Antigravity's limits**. The editor then runs `agy usage` every 10 minutes, which asks Google with your sign-in and uses no tokens. It needs version 1.5.22 or later. Right-click the limits to turn it off |
| Others | Not available: they tell their limits only to someone who uses your login |

The editor only reads the agents' files. It keeps the numbers, model names, days, folders and the conversations' ids in
its settings folder, never your prompts or the answers. The name that an agent gave a conversation is shown but not kept.

### Hand work to an agent

To repeat a handoff across projects, use [Agent workflows](agent-workflows.md). A run keeps track of prerequisites, verification and changes of owner. You can still use a single draft on its own.

**Send to Agent** puts text in the input of an agent that runs in this window's terminals. You can add to it, and nothing is sent until you
press `Enter`. With several agents, you choose which one gets it.

| From | What it sends |
| --- | --- |
| **Tests** window | The failed tests with the end of their traceback. Right-click to send only the selected ones |
| **Problems** window | The problems shown, up to 100. Right-click to send one file or one problem |
| **Debug** window, while the program is stopped | Why and where it stopped, the call stack and the variables |
| [Review](review.md) (`T`) | Your open comments |
| The notification of a refused commit | The commit message, the files in it and what Git or the hook printed |
| The [list of conflicts](git.md#resolve-conflicts) | The files left to resolve, and which branch or commit each side is |

The editor checks the terminal and the agent's turn again before pasting. If the agent is waiting for approval, has changed turns
or can no longer be reached, you can copy the text yourself. Check any debug variables for private data before sending them.

#### Prepare a handoff

1. In **Tests**, select the failures you want from one local pytest run and choose **Add to Handoff Draft**. Choose **Keep Draft**.
2. In **Review**, check the open comments you want and choose **Add to Handoff Draft**. You can also start with **Agents › Handoff Draft…**.
3. Write the goal, select any item to edit its description and uncheck anything to leave out. Check the preview and recipient.
   **Checkpoint and Paste** captures saved files first. If the snapshot fails, retry or choose **Paste Only**.
4. Press `Enter` in the terminal when ready. In **Review**, choose **Before handoff** with the matching time.
   In **Tests**, choose **Rerun Handoff Tests** to check just the cases you included.

#### Follow up on a handoff

Open **Agents › Recent Handoffs** (the clock). This window keeps the last five successful pastes for the project.
Each entry shows its number, time, terminal and open comment count. A paste doesn't confirm that the agent started work.
Choose **Review Changes** to compare saved files, or **Open Handoff…** to select the tests and see the latest result.

Switching entries preserves your draft. Start with an empty draft for either action below.

- **Ask Another Agent…** excludes the original terminal. Check the goal, open comments, test summary and changed paths.
  Paths require a checkpoint. The draft never imports the first agent's conversation. After pasting, use **Back to #…**
  to return to the original tests while the entry is still available.
- **Return to Agent…** includes open comments and cases confirmed to have failed in the targeted rerun.
  Uncheck anything to leave out. If the original recipient is unavailable, select another or copy the preview.
  Check the recipient before pasting and press `Enter` yourself to send.

Closing the draft keeps your edits. Pasting clears the draft. Switching or closing the project clears the draft and history.
Saved checkpoints follow the usual [retention rules](review.md#checkpoints).

#### Agree on scope and check the result

In the draft, open **Scope & criteria…**. Enter one project path per line. Use `src/` for a folder and
`!src/config.py` to ask the agent to leave a file alone. Compare with another recent handoff to spot shared paths.
These requests do not lock files. Add an expected outcome and link it to a comment, a test or a manual check.

In **Needs You**, use **Filter and group** to narrow the list. **View later** sets aside a completed turn in this
window until you restore it or a new turn starts. Approval requests cannot be deferred. **Link a handoff** connects
a local turn to an entry for that terminal. Use **Follow-ups…** in the draft to find related entries still in history.

Save all files and review the full handoff. Open **Check acceptance…** to check comments, tests and manual criteria.
Confirm any work outside scope and comments flagged for recheck. **Accept this version** records the decision for
the reviewed version. If evidence is missing, choose **Needs changes** or **Take over myself**.
**Return to Agent…** also includes outstanding criteria. Inspect **Copy summary** output before sharing it.
The summary includes your criteria and omits the original draft, debugger values and raw test logs.

### Split a handoff and check the combined result

1. Add comments, failing cases or acceptance criteria to a draft. Open **Work plan…** and name up to five parts.
   Choose a role for each part. Check items to share them, or use **Move here** to change who owns an item.
   Keep a linked test or comment with its criterion, or choose **Make manual**.
2. Choose prerequisites. After checking the saved version yourself, confirm each prerequisite in the plan.
   Prepare one part, review its text and paste it into the chosen terminal. Press Enter yourself to send it.
   Clearing a prepared draft leaves the plan intact. Open **Work plan…** from the inbox to resume.
3. For a second opinion, select a criterion and choose **Create two independent reviews**. Use different terminals.
   In **Compare opinions…**, record each reply against the version reviewed. Write down the reason for your decision.
4. In the destination window, open **Check integration…**. Select the parts and the evidence each item needs.
   Pick one recipient for each shared issue. Review the summary before accepting or preparing a return.
   When you save a decision, the editor rechecks the files on disk, assignments and evidence.
   If you see **Evidence changed**, reopen **Check integration…** and review the affected items.
   The previous decision and requirements stay in place until you save successfully.

#### Change an assignment

In **Work plan…**, choose **Review scopes…** to compare paths. A leading `!` protects a path. Check each
overlap and agree on an owner, a review or an order of work. The plan rejects circular dependencies.
If you already pasted the assignment, use **Scope update…** to preview the change and notify the same
recipient. The recorded scope stays as originally pasted.

Choose **Reassign…** for a part. You can transfer the whole part or select unfinished criteria and their
linked tests and comments. A partial transfer needs a free slot. Read both previews. For another agent,
choose a different recipient and paste the draft. To do the work yourself, choose **Take over myself**
and **Confirm takeover**. Cancelling preserves ownership.

The previous owner keeps any remaining work. Recheck the affected parts and downstream work, including
all required test environments. Use the collaboration list in **Needs You** to find missing links,
scope updates, unanswered questions and reruns. Each shared issue expands to show who is waiting.

The plan keeps one current receipt per assigned part even after it leaves the five most recent pastes.
Open it from the plan. Up to ten distinct receipts can remain in the window. Checkpoints can expire
independently. Read the list of local links that will expire before ending the plan or switching projects.

### Hand work to another window

Open a recent handoff and choose **Transfer handoffs…**. Select up to 100 items. Comment text requires a separate
check. Edit the copy and inspect the JSON before saving it. The file limit is 256 KiB. Version 2 can include test
observations. A recipient must rerun the tests locally.

Open the file from **Agents** in the destination window. Verify the project and branch, then select items to keep.
For a moved comment, choose a local source and confirm a matching passage or select the destination lines yourself.
For a test, open a local pytest report with the same full node ID. Importing a file never runs commands or sends text.
The plan, imported items and decisions last only in this project window. Save a copy before closing it.

### Reply to selected items

Keep the original JSON file. In **Transfer handoffs… › In this window**, select an imported item and choose **Reply…**.
Use the item list to answer each request separately. Untouched items stay unanswered. Inspect the JSON before
saving a new copy. Explanation, label, location, node ID and observation fields can contain private information.
A correction can refer to the previous reply ID. The original handoff file remains unchanged.

In **Check replies**, choose **Original…** and **Open reply…** to compare up to eight replies with that file.
A missing or different original prevents applying a reply. Review conflicting versions side by side. Select a local
comment, criterion or matching test report as evidence. A new selection replaces the previous link for that item.
External claims never establish local acceptance. To follow up, enter a question on each unresolved row and prepare
one draft for the intended recipient. Check the text before pasting. The editor does not press Enter.

- Use **Questions…** in the handoff draft to record an answer, select affected items and prepare it for one part.
  Reopen the question to send an updated answer to the next recipient.
- For a revised original, choose **Compare version…** and **Match items…**. Verify each proposed match.
  Item numbers can change across files. A prior answer is historical evidence.
- Choose **Save checklist…** before closing. **Reopen…** asks for the original files. Reconnect local evidence
  and reselect recipients. Pending question text is omitted unless explicitly included.

### Practice with three worktrees

From the JEditor Native source folder, run the [practice script](https://github.com/lightweight-editor/JEditorNative/blob/dev/exe/agent_rehearsal.py). You need Git and
Python. Choose an interpreter with pytest for the tests. The destination folder must be new.

```sh
python exe/agent_rehearsal.py ../refund-practice
```

The script creates a local repository with three worktrees and no remote. It leaves tests and agents stopped.

1. Open `refund-practice/integration` and run `test_order.py` with local pytest. After `test_currency` sets JPY,
   `test_refund[demo-17]` expects TWD and gets JPY. On the failed row, [compare execution orders](run-debug-test.md#reproduce-a-failure-in-order).
   Try the refund alone, then both tests in order. The refund passes alone. Keep the failing trial.
2. To practice preserving an unsaved edit, insert the test below after the imports and before `test_currency` in
   `test_order.py`. Leave that edit unsaved.
3. In the integration window, open **Git › Worktrees…** and compare `cache` with `regression`.
   [Bring selected changes into the editor](git.md#bring-selected-changes-into-the-editor).
   Select both the read and the write in `billing.py` from `cache`, and the new test in `test_order.py` from
   `regression`. Preview and apply. Undo once and check that your local test is still there. Redo and save.
4. Recheck the saved changes. Run the original order and then **Run full configuration…**.
   Expect three passing tests, or four with the local test. Review the test changes when checking order requirements.

```python
def test_local():
    assert refund_currency("local") == "TWD"
```

For two agents, run `python exe/agent_rehearsal.py ../refund-team --for-agents` to start with three clean worktrees.
Both modes create two sets of files outside the worktrees. Each assignee needs only the folder in their row.

| Work in | Open files from | Task |
| --- | --- | --- |
| `cache/` | `handoffs/cache/` | Edit only `billing.py`. Keep each customer's currency separate. |
| `regression/` | `handoffs/regression/` | Edit only `test_order.py`. Keep the original tests and add one for two independent customers. |

`handoff.json` lists the editable and protected files, tests and acceptance criterion. `sequence.json` contains
three orders. Run the local tests in the worktree, then start at step 3 in the
[next section](#share-a-pytest-order-with-another-agent). Open both files from the same folder.
Before the fix, the refund passes alone and when it runs first. It fails after the currency test.
The files contain no results. The editor rejects a pair from different assignments or exercises.
The script sends nothing. Review the contents and choose who receives them.

Before handing off work or after an agent edits a file, check the exercise from the source folder.
Replace the example path with your exercise folder.

```powershell
python exe/agent_rehearsal.py ../refund-team --check
python exe/agent_rehearsal.py ../refund-team --check --json
```

Keep `handoffs/exercise.json` locally. It records the Git baseline and both pairs of identifiers for this
exercise. Each assignee only needs their own folder. You can still open older handoffs without this record.
Create a new exercise in a different folder to use the check.

This checks Git worktree registrations, branches, the original commit, both original pairs and each assignment's
scope. The integrator can edit both Python files. Review staged changes, deletions, additions or edits outside
the assignment in the affected worktree. The check skips ignored untracked files. If Git cannot open the
exercise, check the path and the account used to create it. After a move or an account switch, create a new
exercise under your current account and keep any edits in the previous one.

`--json` returns `jeditor-rehearsal-check/1`. Each role's `changed` lists only assigned filenames and `issues`
lists problem codes. The codes identify the local record (`record`), worktree registration or access (`git`),
branch (`branch`), commit (`base`), original attachments (`pair`), edit scope (`scope`) and staged edits (`staged`).
Exit code 0 means the structure and scope match the exercise, 1 calls for review and
2 indicates a usage or setup problem. The check leaves the files and indexes intact. It never runs tests,
starts agents or sends results. Verify the actual test outcomes separately.

### Share a pytest order with another agent

1. Save a handoff file with an acceptance criterion. In **Tests**, open **Compare execution order… › Trials**.
   Choose **Export sequence…**, select up to three trial orders and open that handoff file.
2. Choose the criterion and inspect the JSON. Names start as aliases. Repeated steps keep the same alias.
   Check a name only if its parameters are safe to share. Save a new attachment and give the recipient both files.
3. In the receiving window, run the local pytest configuration once. Choose **Open sequence…** in **Trials**.
   Select or drop both JSON files together in either order. If you keep them in different folders, choose
   the sequence first, then **Open original handoff…**. Check **Task and scope** for the criterion, paths
   and tests. **Sequence JSON** shows the original steps. Choose one order and one local report. Select a row
   and choose its local case. Every occurrence changes together. A replacement is marked **Local variant**.
4. Choose **Prepare trial** to compare the requested and local steps. Choose **Run trial** when ready.
   The attachment cannot supply the interpreter, terminal, working directory, environment or command.
5. In the imported criterion's **Reply…** dialog, choose a trial and **Use trial observation**. Review the
   attachment reference, local version, first deviation and result. Choose the reply state yourself.

You can switch assignments by choosing another pair in the same window. A mismatch keeps the previous
preview visible and disables **Prepare trial** until you open a matching pair. If you started from a specific
criterion, only its handoff and criterion are accepted. **Prepare trial** checks the files again.

In **Check replies**, select the criterion, choose **Compare trial replies…** and click **Apply**. Choose the two
external versions and compare them with the local column. **Prepare trial** opens a fresh attachment and
configuration selection. For a follow-up, choose **Reply A** or **Reply B**, select the step, then ask about
earlier state or a skipped case. Check the reply ID and recipient before pasting.

### Review downstream changes

In **Check integration…**, select an item and choose **Impact and evidence…**. Inspect the dependency paths, link
specific changes or confirm related calls from a coordination draft. Use **Save requirements** to keep your selections.
An item without specific links still checks the full report when changes are required. The overall report must pass.

Choose **Review changed links…** to visit each affected item. The count covers outstanding links for the selected
assignments. Within **Changes**, use **Next changed link** to move between ranges. Cancel keeps the original links.
Choose **OK** to update the count in the integration check. A range linked to two criteria counts once per criterion.
If the range still matches but its content needs review, check the comparison in Worktrees.

After saving in the integration worktree, run the integration check again. In **Impact and evidence…** open **Changes**
and select a checked **Version changed** row. If only the destination content changed and the original source range
has a unique match, compare the two versions, line numbers and result. Choose **Use current range** to preview
the new link. Choose **OK**, then **Save requirements** to keep it. Cancel to retain the old link.

Only the selected criterion changes. Review other criteria that share that range separately. If a source, branch or
common ancestor changed, or the location is uncertain, compare the files in Worktrees and select the range manually.
A new link still needs a passing comparison. Use **Reopen this item** for outstanding work.
**Share changes…** lists differences from the last accepted decision. Check individual fields and review the preview before copying.

Select a range in **Changes** to see its linked criteria, downstream assignments and trial numbers.
**Unassigned** means you still need to link the range. A matching filename alone does not establish a link.

To follow up, choose one recipient for the selected gap, then choose **Return gaps**. The editor rechecks the saved
files, assignments and evidence. If anything changed, repeat the integration check before continuing. Review the issues
assigned to that person. Check each criterion, unresolved change, failing step or question you want to include.
Every item starts unchecked. A source range refers to the common ancestor. The draft omits the working copy,
failure logs and debugger values. If only the terminal is known, confirm who is using it before selecting it.
**Paste Only** leaves the text in the terminal for you to send. Repeat for the next person.

The summary lists outstanding cases and environments. A preview, an edit or a partial run leaves acceptance
open. Run the required checks against the current saved version and review the full report before accepting.

### Connect over HTTP

For programs that can only use HTTP, turn on **Tools › MCP Server › Serve over HTTP**, then choose **Copy HTTP Client
Configuration**. The server accepts connections from this computer only, and its access token changes at every start.
