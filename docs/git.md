---
title: Git
nav_order: 9
---

# Git

The Git features need `git` on `PATH`. Signing in to a server works as in a terminal, through Git and its credential
manager; the editor never stores a password.

![The Commit window, with a changed file compared to its last commit](assets/images/commit-en.png)

## Commit and push

1. Press `Ctrl+K`. The **Commit** window (`Alt+0`) lists the changed files.
2. Tick what belongs in the commit: whole files, or single changes inside a file when you expand it.
3. Write the message and choose **Commit**. The arrow beside it has **Commit and Push…**.

Tick **Amend** to change the last commit instead of adding a new one.

| To | Press |
| --- | --- |
| Commit / push | `Ctrl+K` / `Ctrl+Shift+K` |
| Get the others' commits | `Ctrl+T` |
| Open the list of branches | ``Ctrl+Shift+` `` |
| Open a menu of Git commands | ``Alt+` `` |
| Add the file to Git | `Ctrl+Alt+A` |
| Undo the change at the caret | `Ctrl+Alt+Z` |
| Go to the next / previous change | `Ctrl+Alt+Shift+Down` / `Ctrl+Alt+Shift+Up` |

**Changelists** keep unrelated work apart: make one per task, move files or lines between them (`Alt+Shift+M`), and commit
one at a time.

## See what changed

- Coloured bars in the gutter mark new, changed and deleted lines. Click one to see the old text or put it back.
- **Git › Current File › Show Diff** compares with the last commit, side by side.
- **Git › Current File › Annotate with Git Blame** shows who last changed each line.
- **Git › Current File › Show History for Current File** lists the commits of the file.
- **Git › Current File › Compare with Branch…** and **Git › Current File › Compare with Revision…** compare with others.

## Branches and history

Click the branch name in the header to search the branches, then check out, merge, rebase onto, compare or delete one.
**Git › New Branch…** creates one.

The **Git** window (`Alt+9`) draws the history. Right-click a commit to check it out, start a branch there, cherry-pick or
revert it, or reset the current branch to it.

### Rewrite history

**Git › Rebase…** moves the current branch onto another branch or commit. To edit the commits, right-click one in the
history and choose **Interactively Rebase from Here…**. You can then reword, squash or drop commits, and reorder them with
`Alt+Up` and `Alt+Down`. The editor warns you when the commits were already pushed.

## Resolve conflicts

When a merge, rebase, cherry-pick or unstash stops on conflicts, the **Commit** window shows them with **Resolve…**.

1. For each file, choose **Accept Yours**, **Accept Theirs** or **Merge…**.
2. **Merge…** shows your version, the result and theirs. **Apply All Non-Conflicting Changes** takes care of the easy
   part; settle the rest with **Accept Left**, **Accept Right** or **Accept Both**. `F7` goes to the next conflict.
3. **Apply** saves the result. When every file is done, choose **Continue** in the **Commit** window. **Abort** goes back
   to where you started.

## Put work aside

| | Stash | Shelf |
| --- | --- | --- |
| What it is | Git's own stash | Named sets of changes, kept outside the repository |
| Put aside | **Git › Uncommitted Changes › Stash Changes…** | **Git › Uncommitted Changes › Shelve Changes…** |
| Take back | **Git › Uncommitted Changes › Unstash Changes…** | **Unshelve** in the **Shelf** tab of the Commit window |
| Good for | Everything at once | Some files only, or several sets |

Files that Git does not know yet cannot be shelved; add them first.

## GitHub pull requests

These use the GitHub CLI. Sign in once with `gh auth login` in a terminal.

- **Git › GitHub › View Pull Requests** lists them. Read the description, checks and comments, double-click a file to see
  its changes, and choose **Checkout** to try the branch.
- **Git › GitHub › Create Pull Request…** creates one from the current branch and pushes the branch first when needed.
