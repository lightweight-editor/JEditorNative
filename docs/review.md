---
title: Review changes
nav_order: 9
---

# Review changes

When a coding agent, a script or a teammate changes your project, the **Review** window shows every change in one place and
remembers which ones you have seen. Open it with **Git › Review Changes** or `Ctrl+Alt+Shift+K`.

From a terminal, `JEditorNative --review` opens the changes of the project you are in. See
[Open something from a terminal](install.md#open-something-from-a-terminal).

## Work through the changes

The changed files are on the left and the selected one is on the right, next to its earlier version. Everything has a key:

| Key | What it does |
| --- | --- |
| `M` or `Space` | Mark this change as seen and go to the next unseen one |
| `Shift+M` | Mark the whole file as seen |
| `N` / `P` | Next / previous change |
| `J` / `K` | Next / previous file |
| `R` | Revert this change |
| `U` | Undo the last revert |
| `Enter` | Open the file in the editor at this line |
| `G` | Refresh |
| `Shift+F` | Mark everything as reviewed |

- When the last change is seen, the review is complete, and the next one starts from there.
- A change that you have seen counts as unseen again if somebody edits the same place later.
- The list follows changes on disk while you read. The file in front of you does not move: press `G` when the editor says it changed.

## Choose what to compare with

The box at the top left sets where the comparison starts:

- **Since my last review**, the default. It includes changes that were committed since then. Before your first review it starts
  from the last commit.
- **Since the last commit**.
- **Since this branch left main**, to review a whole branch.
- Any earlier checkpoint.

## Revert safely

`R` puts back the earlier version of one change. New, deleted, renamed and binary files are reverted as a whole.

- The editor finds the change again on disk first. If it is no longer there, for example because an agent edited it once more,
  nothing is written.
- A file with unsaved changes is never touched. Save it first.
- `U` undoes the last 20 reverts of this session.

## Checkpoints

The editor records the state of the whole project as a *checkpoint* when you open it, shortly after other programs change files,
when you finish a review and before each revert. This is how it can show changes in files that you never opened.

- Checkpoints are kept in the settings folder, under `checkpoints`. Your repository is not changed: no commits, no stashes, no index
  updates.
- Files that Git ignores are not recorded. New files are left out when they are larger than 4 MB each or 256 MB together.
- A new file that Git does not ignore is recorded even if it holds a password, so list such files in `.gitignore`.
- They are kept for five days and use up to 200 MB for each project. Your last review is kept longer.
- Projects without Git work too, but `git` must be installed.
