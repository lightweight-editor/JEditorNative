---
title: Git
nav_order: 10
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

To let an agent resolve them, choose **Send to Agent**. The files and where both sides come from go into its input, and
nothing is sent until you press `Enter`. When a hook refuses a commit, the notification has **Send to Agent** too.

## Put work aside

| | Stash | Shelf |
| --- | --- | --- |
| What it is | Git's own stash | Named sets of changes, kept outside the repository |
| Put aside | **Git › Uncommitted Changes › Stash Changes…** | **Git › Uncommitted Changes › Shelve Changes…** |
| Take back | **Git › Uncommitted Changes › Unstash Changes…** | **Unshelve** in the **Shelf** tab of the Commit window |
| Good for | Everything at once | Some files only, or several sets |

Files that Git does not know yet cannot be shelved; add them first.

## Several branches at once: worktrees

A worktree is another folder of the same repository with another branch checked out, so you can fix a bug on one branch
without putting away your work on the other.

1. Choose **Git › Worktrees…**, then **New Worktree…**.
2. Pick an existing branch, or type a new name and choose what to create it from. The folder is suggested next to the project.
3. The worktree opens as a project of its own when it is ready.

The list is also the overview when several agents work side by side. While it is open, it keeps up with each worktree:

| Column | What it shows |
| --- | --- |
| Agent | Whether the [agent](collaboration-ai.md#see-what-each-agent-is-doing) there is working, needs you or is done |
| Progress | The line that a connected agent [wrote about its work](collaboration-ai.md#progress-notes) |
| Unseen changes | How many changes are left in its [review](review.md). Commits on the branch count too |
| Last change | When a file was last changed or committed |
| Tests | The result of the last test run in the editor, and whether something changed after it |
| Pull request | The branch's pull or merge request, whether it is merged and how its checks went. It needs `gh` or `glab`, [signed in](#github-pull-requests-and-gitlab-merge-requests), and is asked for again every two minutes |

**Review**, `Enter` or a double-click opens the review of that worktree, in its own window or in the one that has it open already.
Tests that an agent runs in a terminal are not listed. Those it runs through the [MCP server](collaboration-ai.md#mcp-server) are.

### Compare two worktrees

In **Git › Worktrees…**, select the first worktree (A) and click **Compare…**. Choose B from the list. If only one
other worktree is available, the comparison starts right away.

Each side shows what changed since the common ancestor of the two commits. This includes committed changes, edits on
disk and new files within the checkpoint limits. Ignored new files and unsaved editor changes are excluded. Save your
edits and click **Refresh** to update the snapshots. A warning appears if the snapshot skips new files.

- **Changed in both** groups matching paths, including unambiguous renames. A shared path alone does not imply a conflict.
  **Same result** means both sides end up with the same path, file mode and contents, or both delete the file.
- Select a file in this group to compare A on the left with B on the right. The preview is read-only and leaves review
  progress intact. Binary files, links, submodules and files over 1 MiB show their status instead of a text comparison.
- **Only A** and **Only B** list the remaining changes. To review either side on its own, close the comparison and choose
  **Review** in the worktree list.

### Coordinate edits to the same lines

Choose **Analyze Overlaps** in the comparison. **Overlaps only** narrows the list to edits that meet in the common ancestor.
Move between matches and compare the ancestor with A and B. Check the unknown count too. Even separate edits can change the same behavior.

Check the sections to discuss, choose which behavior to keep and add a note. Include code only where needed.
Choose **Review Coordination…** and check the destination project and terminal. If either side changed, compare again.
Pasting leaves the text in the local terminal for you to send with `Enter`. It never applies a merge.

### Compare several worktrees

Check three to six folders in **Worktrees** and choose **Compare Pairs…**. Each pair uses its own common ancestor.
Filter by path and open a pair to inspect overlapping lines. Refresh one tree to recalculate only the pairs that use it.

In the two-way comparison, select files or ranges and choose **Check Integration…**. Pick a third worktree and
compare the three panes. Record a reason if you consider different text equivalent. Refresh after edits.
Choose **Use in Acceptance** from the destination window to attach the report. This check reads saved files and
leaves merging to you.

### Bring selected changes into the editor

1. Open the destination project. Compare the two source worktrees and choose **Analyze Overlaps**.
   Check A or B beside each **range** you want. Choose **Check Integration…** and select the open project.
2. Choose **Preview in Editor…**, select a file, then choose **Open and Preview**. Amber lines are your unsaved
   edits. Check **Sources** for the original, both sources and the saved destination. **Affected work** shows
   the conditions and assignments linked to the selected range.
3. If edits touch each other or overlap your work, open **Resolve**. Edit **Keep in editor** and choose
   **Use This Text**, or choose **Skip Region**. **Discard Edits** removes only unfinished text in that box.
   Changing the selection can invalidate previous resolutions. Resolve or uncheck all blocked changes in the file.
4. Check **I reviewed this file** and choose **Apply to Editor**. The editor changes just that file.
   **Undo** reverses the entire operation. Undo any later typing first. You decide when to save.
5. Save and choose **Recheck**. In **Saved comparison**, check for missing ranges and extra edits.
   **Back to Integration** refreshes the saved report. Review the decisions before choosing **Use in Acceptance**.
   Recheck any links to an earlier version in [Check integration](collaboration-ai.md#review-downstream-changes).

You can pause or skip a file. Closing the list leaves editor tabs and the Git index untouched. It discards the
list and any manual resolutions you have yet to apply. If another worktree changes, refresh the comparison.

Preview up to 100 ranges in 20 files at a time. The editor accepts existing UTF-8 text files up to 256 KiB
with matching paths and modes and a common ancestor. It preserves line endings and whether the last line
ends in a newline. Review renamed, new, deleted, linked, read-only and shared files separately.

### Check Python callers across worktrees

Open a pair even if the two trees have no changed files in common. Choose **Check Interfaces…**, select changed
Python files and a direction, then choose **Analyze**. Compare the original and revised parameter lists with calls
on the other side. You can also select an integration worktree. **Use Selected Calls** adds checked findings to a
coordination draft. Review unresolved imports and dynamic calls manually. The analysis reads saved source without
importing project modules. Run the affected tests in the destination.

### Bring ignored files along

A new worktree holds only what Git tracks, so files such as `.env` are missing. Name them in a `.worktreeinclude` file in the project
root, in the same syntax as `.gitignore`. Claude Code reads the same file.

```text
.env
.env.local
config/secrets.json
```

- **New Worktree…** lists the files before it copies them. Clear the box to leave them out.
- Only files that Git ignores are copied, from the main worktree. Files that the new worktree already has stay as they are.
- To copy something out of a folder that Git ignores as a whole, name the folder in the pattern: `vendor/**/config.json` rather
  than `config.json`.
- Links are left out.

### Start an agent in a worktree

When you create a worktree, you can put an agent to work in it right away:

1. In **Run first**, enter what a fresh copy of the project needs, for example `uv sync`, one command per line. It is remembered for
   this repository, on this computer only.
2. Choose the **Agent**: Claude Code, Codex, Gemini CLI or another command. You can add options to the **Command**, such as
   `claude --model opus`.
3. Describe the **Task**. You can leave it empty and type it in the terminal later.

The worktree opens in its own window. The commands run in its terminal one after another, then the agent starts. If one fails, the agent
waits until you choose **Continue Anyway**. For a worktree that exists, select it and press **Start Agent…**.

The agent asks for permission as you have set it up; the editor adds nothing that skips its questions. Claude Code started this way
[reports its state](collaboration-ai.md#see-what-each-agent-is-doing) without any setup.

### Start from an issue

**From Issue…** in the worktree list, or **Tools › Tasks & Contexts › Start Agent on Issue…**, lists the open issues of the repository. Choose
one, and **New Worktree** opens with the branch, such as `12-fix-login`, and the agent's task filled in: the title, the link and the text of
the issue. Read it and change what you like; nothing is sent before you press **OK**. When a worktree has that branch already, the agent
starts there.

Issues come from GitHub through `gh`, from GitLab through `glab`, or from the Jira or YouTrack server that you
[set up](tools.md#tasks-and-contexts). For Jira and YouTrack these are the ones assigned to you. The list holds up to 100 issues. Hidden
comments in the text, mostly parts of a template, are left out, and so is what goes beyond 8,000 characters.

### Clean up finished worktrees

**Clean Up…** in the worktree list finds the worktrees that are done, and removes the ticked ones at once. A worktree is done when

- its pull request is merged, or its commits are in the main branch, and
- it has no uncommitted changes, is not locked and has no detected agent or editor window using it.

The others are listed too, in grey, with the reason why they stay. Below a finished worktree you see the files that Git ignores and that
exist nowhere else, such as a changed `.env` or a folder with notes. Such a worktree is not ticked, so look at the files first. Folders that
are made again, such as `.venv` and `node_modules`, are not mentioned. Names that may be your own, such as `build`, `out`, `bin` and `env`, are left
out only with a matching project file beside them (`pyvenv.cfg` inside `env`).

Choose **Refresh** to check the worktrees, merges, open windows, running agents and ignored files. The refreshed list starts with
all boxes clear. If removal stopped, check the **State** column on that row. Point at the text for the full message.
Batch cleanup leaves a worktree in place if it detects an agent using it, the local merge no longer holds or ignored files unique to
it have changed. The list shows up to 200 entries. The check covers paths, sizes and modification times, plus the contents of files
up to 4 MiB each within a 16 MiB total. Back up any files you need before removing the worktree.

The branches are deleted as well unless you clear **Also delete their branches**. The Git log in the editor notes the commit each one was
at, so `git branch <name> <commit>` brings it back. A branch that has moved or is now checked out elsewhere stays in place.
Nothing is ever removed on its own.

**Remove…** deletes the folder and keeps the branch. It asks again when the folder has changes that are not committed.
Both removal commands wait for the editor's Git processes to leave that folder. Close any editor window using the worktree or one
of its subfolders and stop agents working there. The check can see windows sharing this settings directory and agents whose folders
the editor can identify. Switching branches, making a new commit or locking
the worktree after it was listed prevents its removal. Review the updated list before trying again.

## Submodules

**Git › Submodules…** lists the submodules and whether each is on the commit recorded in this project. **Update** checks out the
recorded commit and clones what is missing; Git refuses when that would overwrite changes inside. **Open** opens the submodule
as a project, where you can commit to it.

- **Git › Get from Version Control…** clones submodules too. Updating a project does not update them: use **Update All** when the
  recorded commits changed.
- A submodule appears in the **Commit** window only when it moved to another commit. **Show Diff** lists the commits in between.

## GitHub pull requests and GitLab merge requests

These use the command-line tool of the service. Sign in once in a terminal: `gh auth login` for GitHub, `glab auth login` for
GitLab. For your own GitLab server, add `--hostname` and its address. The editor chooses the tool from the project's remote.

- **Git › GitHub and GitLab › View Pull Requests** lists them. Read the description, checks and comments, double-click a file to
  see its changes, and choose **Checkout** to try the branch.
- **Checks** shows the log of a failed check when you select it. **Send to Agent** gives an [agent](collaboration-ai.md#hand-work-to-an-agent)
  the part you selected, or the errors and the end of the log. For checks of other services, choose **Open in Browser**.
- **Line Comments** lists what others wrote about lines of the code. Select the ones that matter. The box below shows exactly what an agent
  would get, so read it first: other people wrote this text. Characters that cannot be seen are removed.
  - **Send to Agent** puts it in the agent's input. You press `Enter` yourself.
  - **Add to Review** shows the comments at their lines in the [review window](review.md#hand-your-comments-back), next to your own. Check
    the branch out first.
- **Git › GitHub and GitLab › Create Pull Request…** creates one from the current branch and pushes the branch first when needed.
