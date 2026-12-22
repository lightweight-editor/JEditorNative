---
title: Collaboration and AI
nav_order: 11
---

# Collaboration and AI

## Code With Me

Code With Me lets several people edit one file at the same time over the local network. The host's editor is the
source of truth; everyone sees each other's typing as it happens.

### Host a session

1. Open the file and choose **Tools › Code With Me › Share Current File…**.
2. Enter the name others will see.
3. An invitation such as `jeshare:192.168.1.20:50123:…` is copied to the clipboard. Send it to the people you want
   to invite. The dialog also lists the computer's other addresses in case the first one is not reachable.

Windows may ask whether `JEditorShare.exe` can accept connections; allow it on private networks.

### Join a session

1. Copy the invitation, then choose **Tools › Code With Me › Join Session…**. The invitation is filled in from
   the clipboard.
2. Enter your name. The shared file opens in a new tab and stays in sync while you both type.

### During the session

- **Participants** lists who is connected; **Copy Invitation** copies it again.
- **End Session** ends it for everyone (host) or leaves it (guest). Closing the shared tab does the same.
- Guests get a local copy of the file; saving it saves that copy, not the host's file.

### Security

The invitation contains a random 256-bit key. Each connection derives its own key from it and encrypts every
message with AES-256-GCM, so someone without the invitation cannot read or change the text, and a wrong key is
dropped before anything is sent. Anyone who has the invitation can edit the file until you end the session, so
share it only with people you trust, on a trusted network.

## AI Assistant

**Tools › AI Assistant** chats with Claude (Opus 5.5) about your code. Tick **Include the current file** to send the
file you are editing with your question, and press `Ctrl+Enter` to send. **New Chat** starts over and **Stop**
interrupts an answer.

### Choose which AI answers

The list at the bottom left of the panel picks the AI. The choice is remembered and also used by **Complete Line
with AI**.

| Choice | Runs | Notes |
| --- | --- | --- |
| Claude API (claude-opus-5-5) | `curl.exe` to Anthropic's API | The default. Needs an Anthropic account (see below). Supports Agent mode. |
| OpenAI-compatible API | `curl.exe` to the server you choose | Any `/chat/completions` service: OpenAI, Ollama, llama.cpp server, LM Studio, vLLM. **Endpoint…** sets the address and model. `OPENAI_API_KEY` is sent to `https` addresses only. |
| Claude Code (claude -p) | `claude -p` | Uses your Claude Code sign-in. |
| Codex CLI (codex exec) | `codex exec --skip-git-repo-check -` | Uses your Codex sign-in. Read-only by default. |
| Gemini CLI (gemini -p) | `gemini -p "…"` | Uses your Gemini CLI sign-in. |
| Antigravity CLI (agy -p) | `agy -p {prompt}` | Sign in once by running `agy` in a terminal. |
| Custom command | any command line you enter | For any other tool that answers on standard output. |

The command-line tools run in the project folder with their own account and permission settings; the editor
never passes them a credential. The question, with the earlier questions and answers of the chat, goes in on
standard input, or replaces `{prompt}` when an argument contains it. **Command…** edits the command line of the
selected tool, for example to add a model option. Tools installed with npm (`codex.cmd`, `gemini.cmd`) run
through `cmd.exe`, so they must read the question from standard input; the editor refuses to put a question
into a batch file's arguments. Agent mode is available only with the Claude API; the command-line tools can
edit files under their own permission settings instead.

### Agent mode

Tick **Agent mode** and Claude can work on a task across your project: it reads, lists and searches files, and
proposes edits and new files. Each tool call is listed in the chat.

- Every change opens a **Review Claude's Change** dialog with the lines removed (`-`) and added (`+`). **Reject** is
  the default; nothing changes until you press **Apply**.
- An applied edit goes into the editor as one change you can undo with `Ctrl+Z`. It is not saved until you save.
- Claude cannot touch hidden files or folders such as `.git` or `.venv`, or anything outside the project.
- **Stop** ends the task at any point; after 30 rounds of tools Claude stops and you can ask it to continue.

**Tools › Complete Line with AI** (`Alt+Shift+\`) asks Claude to finish the current line. The suggestion is
inserted and selected: press `End` or an arrow key to keep it, `Ctrl+Z` to remove it, or simply type to replace
it. If you edit or move the caret while Claude is answering, the suggestion is discarded.

**Tools › Complete Line Locally** (`Ctrl+Alt+\`) does the same without any account or network: the first time, it
learns which lines usually follow which from the project's own Python files (in the background, a second or two
for a large project, about 25 MB at most), then completes the line only when one continuation is clearly the most
common. Nothing leaves your computer. It relearns after ten minutes, so new code is picked up.

**Tools › Complete Line with Local Model** (`Ctrl+Alt+Shift+\`) uses a code model you run yourself, for example
`ollama pull qwen2.5-coder:1.5b` with Ollama, or a llama.cpp or LM Studio server. Set it up in **Tools › Configure
Local Model…** (server kind, address and model name). Only addresses on this computer are accepted, so your code
never leaves it.

With the Claude API backend, the AI Assistant and Complete Line with AI need `curl.exe` (built into Windows) and an
Anthropic account (the command-line tools use their own sign-in instead):

- sign in with `ant auth login` in a terminal, or
- set the `ANTHROPIC_API_KEY` environment variable,

then restart the editor. The credential is passed to `curl` through its environment only; the editor never stores
it. Requests go directly from your computer to Anthropic's API and are billed to that account.

## MCP server

The MCP server lets AI clients such as Claude Code read your open project and editor state.

1. **Tools › MCP Server › Run MCP Server** starts `JEditorMcp.exe` on `127.0.0.1` (port `mcp/port`, default 64342).
2. **Copy Client Configuration** copies a JSON configuration and a `claude mcp add` command that include this
   session's access token.
3. Paste it into your client.

The client can list and read project files, search text, see the open files and the current editor, and open a file
in the editor. It cannot change files. The token changes every time the server starts and is kept only in memory.
