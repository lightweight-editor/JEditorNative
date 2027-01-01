---
title: The window
nav_order: 4
---

# The window

![The editor with a Python project open](assets/images/editor-en.png)

| Part | What it is for |
| --- | --- |
| Header, left | **☰** opens the main menu. Next to it are the project and the Git branch. |
| Header, right | Choose what to run, then Run, Debug, Run with Coverage and Stop; Search Everywhere; Settings |
| Icon stripes, left and right | One icon for each tool window |
| Middle | The editor tabs |
| Status bar | Messages, problems, and details of the current file |

## Main menu

The menu is folded away behind **☰** and opens over the left of the header when you click it or press `Alt`. The run
buttons stay in sight; in a narrow window, menus that do not fit are behind **»**. `Alt` with an underlined letter opens
that menu directly, and every menu shortcut works while the menu is folded.

To see it all the time, turn on **View › Appearance › Main Menu in a Separate Row**.

## Project and branch

- **The project name** lists your recent projects and opens, creates or closes one. Each project can have its own
  window; `Ctrl+Alt+]` and `Ctrl+Alt+[` switch between them.
- **The branch name** shows how many commits are waiting to be pulled and pushed. Click it to search the branches and to
  check out, create, merge, rebase, compare or delete one.

## Tool windows

Each tool window has its own dock. Drag its title bar to a window edge to dock it there. Drop it beside
another tool to see both at once, or over the centre of that tool to group them as tabs. For example,
you can keep the terminal and test results side by side while you edit.

Click **Float Tool Window** in the title bar to move the tool into a separate window. Click **Dock Tool
Window** to put it back. The editor remembers the layout. Tools created on demand return to their saved
position when you next open them.

- **Click its icon** to open it, and click again to close it. A dot on the icon means that a program is running there or
  that there are errors.
- **Right-click the icon** to take it off the stripe. Tools at the bottom and on the right can also change sides there.
- **The ⋯ icon** on the left lists the tools that have no icon of their own.
- **The — button** in the tool's title row hides it. The **⋯** button there opens it as an editor tab or maximizes it.

| Tool window | Keys | Tool window | Keys |
| --- | --- | --- | --- |
| Project | `Alt+1` | Structure | `Alt+7` |
| Bookmarks | `Alt+2` | Services | `Alt+8` |
| Find | `Alt+3` | Git log | `Alt+9` |
| Run | `Alt+4` | Commit | `Alt+0` |
| Debug | `Alt+5` | Terminal | `Alt+F12` |
| Problems | `Alt+6` | Tests | `Alt+Shift+8` |

The others are in **View › Tool Windows** and in the **Tools** menu. The robot icon on the right opens
[Agents](collaboration-ai.md#control-agents-and-see-what-they-use).
Choose **Workflows** in Agents or **Tools › Agent Workflows…** to [preview a template or resume a run](agent-workflows.md).

| To | Press |
| --- | --- |
| Hide the current tool window | `Shift+Esc` |
| Go back to the editor | `Esc` |
| Return to the last tool window | `F12` |
| Hide all tool windows, or bring them back | `Ctrl+Shift+F12` |
| Maximize the tool window, or restore it | `Ctrl+Shift+'` |
| Open the tool as an editor tab, or put it back | `Alt+Shift+Enter` |
| Restore the default layout | `Shift+F12` |

## Editor tabs

- `Ctrl+Tab` switches between recent tabs and tool windows; keep `Ctrl` pressed to choose.
- `Alt+Right` and `Alt+Left` go to the next and previous tab. `Ctrl+F4` closes a tab.
- **View › Editor Tabs › Split Right** and **View › Editor Tabs › Split Down** show two places at once.
- Right-click a tab and choose **Pin Tab** to keep it at the left. Pinned tabs come back with the project, and neither
  the tab limit nor **Close Other Tabs** closes them.
- **View › Editor Tabs › Reopen Closed Tab** brings back the last closed file at the same place.

The find bar (`Ctrl+F`) sits between the tabs and the code, and counts the matches as you type.

## Status bar

From left to right: the Git branch, the language server that is running, background work, the number of errors and
warnings, the caret position, indentation, line separator, encoding, language, memory use, and a bell with the unread
notifications.

- Click the indentation, line separator, encoding or language to change it for the current file.
- Click the background work to see each job and cancel one.
- Rest the pointer on the memory use to see how much is the editor and how much its helper programs.

## Fewer distractions

**View › Appearance** has three modes. Choose the same item again to return to your exact layout.

| Mode | Effect |
| --- | --- |
| **Toggle Distraction Free Mode** | Only the text, centred |
| **Toggle Zen Mode** | The same, in full screen |
| **Toggle Presentation Mode** | Full screen with a large font, for showing code to others |
