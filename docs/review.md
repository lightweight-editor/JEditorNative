---
title: Review changes
nav_order: 9
---

# Review changes

When a coding agent, a script or a teammate changes your project, the **Review** window shows every change in one place and
remembers which ones you have seen. Open it with **Git › Review Changes** or `Ctrl+Alt+Shift+K`. This page is the reference; for a
walk-through, see [Review what AI changed](review-ai-changes.md).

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
| `H` | Go to the next hint |
| `C` | Write a comment on this line |
| `T` | Put the open comments in an agent's terminal |
| `Shift+C` | Copy the open comments |
| `G` | Refresh |
| `Shift+F` | Mark everything as reviewed |

- When the last change is seen, the review is complete, and the next one starts from there.
- A change that you have seen counts as unseen again if somebody else edits the same place later.
- [Your own changes](#your-own-changes) count as seen.
- The list follows changes on disk while you read. The file in front of you does not move: press `G` when the editor says it changed.

## Your own changes

What you type and save in the editor needs no review, so it counts as seen, and the text above the list says how many changes that
covers. The same goes for:

- replacing in files, renaming and other refactorings that you start,
- a change that you had marked as seen and then edited yourself.

A change needs a look again as soon as an agent or another program edits the same lines or the ones next to them. If you edit lines
that an agent wrote before you marked them as seen, they stay on the list. Changes that an agent makes through the editor, with the
[MCP server](collaboration-ai.md#mcp-server) or the assistant, are the agent's. Files that you rename or delete, and changes made by commands in
a terminal, are listed as before.

Turn off the eye button in the toolbar to go through your own changes as well.

## Look at the hints

A file with ⚠ in the list has something that deserves a second look. Select it to see each reason above the differences, press `H` to
go from one to the next, or click a reason to go to its line.

| The hint says | Because the change |
| --- | --- |
| A test was removed or renamed | no longer has a Python test with that name in any changed file. A test that moved to another file is not reported |
| Skips a test | adds `skip`, `skipif`, `xfail` or a similar mark |
| Changes which packages are installed | touches the dependencies in `pyproject.toml`, `setup.cfg` or `package.json`, a requirements file or a lock file |
| Changes what CI runs, or what runs on every commit | touches GitHub Actions, GitLab CI, a similar service, pre-commit or Husky |
| Problem in new code | has an error or a warning from the language server or the linter on a line that it wrote |
| Did not run when coverage was last measured | wrote lines that did not run in the last **Run with Coverage** |

- The list marks files for the first four. Problems and lines that did not run are looked up when you select a file, so they appear a
  moment later. This starts the language server if it is not running.
- If the file changed after coverage was measured, the window says so instead of marking the wrong lines. Measure again to see them.
- There is no score, and a file without hints can still be wrong.

## Hand your comments back

Press `C` on a line, write what should be different and press `Ctrl+Enter`. The comments are listed below the changes, and nothing
is written to your repository. Give them to the agent in one of these ways:

- `T` puts them in the input of an [agent](collaboration-ai.md#hand-work-to-an-agent) in this window's terminals. You press `Enter` yourself.
- `Shift+C` copies them.
- An agent connected through the [MCP server](collaboration-ai.md#mcp-server) can read them itself and report each one when it is
  done.

A comment that an agent has dealt with is ticked and shows its note. Click it to see what changed since you wrote it, and choose
**Not Done** to open it again. `Delete` removes a comment. Finishing the review removes the ones that were dealt with.

## Choose what to compare with

The box at the top left sets where the comparison starts:

- **Since my last review**, the default. It includes changes that were committed since then. Before your first review it starts
  from the last commit. In a [worktree](git.md#several-branches-at-once-worktrees) it starts from where the branch left main, so what
  an agent has committed there is included.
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
