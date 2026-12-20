---
title: Git
nav_order: 8
---

# Git

The Git menu works when `git` is on `PATH`. Sign-in for pushes and pulls goes through git and its credential
manager, as in a terminal. Pushing a branch that has no upstream asks which remote to use when the repository has
more than one (origin is preselected).

## Commit

1. Open **Commit** (`Alt+0`, or `Ctrl+K`). Changed files are grouped into changelists.
2. Tick files, or expand a file and tick single hunks, to choose what goes in.
3. Write the message (**Commit Message History** recalls earlier ones) and press **Commit**, or **Commit and Push…**.

| Action | Keys |
| --- | --- |
| Commit | `Ctrl+K` |
| Push | `Ctrl+Shift+K` |
| Update project (pull) | `Ctrl+T` |
| Branches | ``Ctrl+Shift+` `` |
| VCS operations popup | ``Alt+` `` |
| Add the file to Git | `Ctrl+Alt+A` |
| Roll back the lines at the caret | `Ctrl+Alt+Z` |
| Next / previous change | `Ctrl+Alt+Shift+Down` / `Ctrl+Alt+Shift+Up` |
| Move lines to another changelist | `Alt+Shift+M` |

Changelists (**New Changelist…**, **Set Active Changelist**, **Move to Another Changelist…**) split your work into
separate commits, like in PyCharm. Toggle Amend changes the last commit instead.

## See what changed

- Coloured bars in the gutter mark added, changed and deleted lines; click one to see or roll back the hunk.
- **Git › Current File › Show Diff** compares with the last commit side by side; **Compare with Branch…** and
  **Compare with Revision…** compare with others.
- **Git › Current File › Annotate with Git Blame** shows who last changed each line.
- **Git › Current File › Show History for Current File** lists the file's commits.

## GitHub pull requests

**Git › GitHub › View Pull Requests** (or **View › Tool Windows › Pull Requests**) lists the repository's pull
requests through your signed-in GitHub CLI (`gh auth login`); the editor never handles a token. Filter by state, by
author or review request, or by title, branch or `#number`; read the description, checks and comments; double-click a
changed file to see its diff; **Checkout** a pull request's branch; or **Git › GitHub › Create Pull Request…** from the
current branch (pushing it first when needed, optionally as a draft).

## Shelf

**Git › Uncommitted Changes › Shelve Changes…** (or **Shelve Changes…** on selected files in the Commit tool window)
saves the changes as a named shelf outside the repository and reverts those files. The **Shelf** tab of the Commit
tool window unshelves (applied with a three-way merge when needed; the shelf is removed once applied cleanly, which
**Options** can turn off), shows the diff, renames or deletes shelves. Unversioned files cannot be shelved.

## Merge conflicts

When a merge, rebase, cherry-pick or stash pop stops on conflicts, the Commit tool window shows a **Merge
Conflicts** group with **Resolve…** (also **Git › Resolve Conflicts…**).

- The Conflicts dialog lists each file with what both sides did; **Accept Yours** or **Accept Theirs** settles
  whole files (several at once).
- **Merge…** opens three panes: yours, the editable result and theirs. Non-conflicting changes can be applied all
  at once; each change has Accept Left, Accept Right, Accept Both and Ignore, and `F7` / `Shift+F7` move between
  conflicts. **Apply** saves the result and marks the file resolved.

## Log and branches

**Git Log** (`Alt+9`) draws the commit graph. Right-click a commit to check it out, start a new branch there,
cherry-pick or revert it, or reset the current branch to it (a hard reset asks first). **Branches…** switches to a
local or remote branch, and **New Branch…** creates one. The branch widget on the main toolbar shows the current
branch with incoming and outgoing commit counts; click it to search branches and to check one out, branch from it,
merge it, rebase onto it, compare it with the current branch or delete it.

When a merge, rebase or cherry-pick stops on a conflict, the Commit window offers **Continue**, **Skip** and **Abort**.

**Git › Rebase…** rebases the current branch onto a branch or commit. Tick **Interactive**, or right-click a commit in
the Git Log and choose **Interactively Rebase from Here…**, to pick, reword, edit, squash, fix up or drop each commit
and reorder them by dragging or `Alt+Up` / `Alt+Down`. **Squash Commits…**, **Drop Commits** and rewording an older
commit (`F2`) build the plan for you. No editor window ever opens; uncommitted changes can be stashed for the rebase,
and commits that were already pushed get a warning.

## Stash, fetch and clone

- **Stash Changes…** / **Unstash Changes…** keep work aside.
- **Fetch** updates remote branches without merging.
- **Get from Version Control…** (also on the welcome screen) clones a repository and opens it.
- **Refresh Status** and **Force Refresh** (`Ctrl+Shift+F5`) reread Git status and the file index.
