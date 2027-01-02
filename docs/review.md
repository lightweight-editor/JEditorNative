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

The changed files are on the left. The right side compares the selected file with its earlier version. In a narrow window the toolbar wraps. Hover over the comparison selector to read the full name. Press `Space` on a focused button to activate it. In the file list or diff, `Space` marks a change as seen.

| Key | What it does |
| --- | --- |
| `M` or `Space` | Mark this change as seen and go to the next unseen one |
| `Shift+M` | Mark the whole file as seen |
| `N` / `P` | Next / previous change |
| `J` / `K` | Next / previous file |
| `R` | Revert this change |
| `U` | Undo the last revert |
| `Enter` | Open the file in the editor at this line |
| `H` / `Shift+H` | Go to the next or previous hint |
| `C` | Write a comment on this line, or on the selected ones |
| `T` | Put the open comments in an agent's terminal |
| `Shift+C` | Copy the open comments |
| `W` | Count whitespace changes as seen, or stop doing so |
| `F` | Fold or show unchanged lines |
| `G` | Refresh |
| `Shift+F` | Mark everything as reviewed |

- When the last change is seen, the review is complete, and the next one starts from there.
- A change that you have seen counts as unseen again if somebody else edits the same place later.
- [Your own changes](#your-own-changes) count as seen.
- An image is shown before and after the change, side by side. Both sides zoom and scroll together.
- Press `J` or `K` to move between files. Rapid presses show the last file you selected. The preview comes from the
  comparison you opened, so later edits stay separate until you refresh.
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

## Focus on the changes

Press `F` in a text review to fold long stretches of unchanged lines on both sides. Each change keeps three lines of context
on either side. Lines with comments or hints stay visible. Click **Expand** on either side to open one stretch, or press
`F` again to show the entire file. Folding preserves the original line numbers and your review progress.

## Whitespace

When an agent puts code into a new block, every line in it moves. Press `W`, or the button at the right end of the toolbar, to see what
is really new:

- Lines that only moved face their earlier version and are painted fainter. The new lines around them stand out.
- A change that touches nothing but whitespace counts as seen. The text above the list says how many there are.

What counts as whitespace depends on the file, and a change is listed when there is any doubt:

- The indentation still needs a look in Python, in makefiles and in every kind of file that the editor does not know, because it can
  change what the code does.
- In Markdown, YAML and plain text nothing is passed over.
- Inside a line, only the width of a gap is ignored, and only when the line has no quotes. `x=1` and `x = 1` are different.
- In a string that spans several lines, for example in JavaScript, moved lines count as whitespace even though the text changes.

The editor remembers the setting. It is off until you turn it on.

## Look at the hints

Select a file marked ⚠ to see its hints above the diff. Click a hint to go to its line. Press `H` to move forward or
`Shift+H` to go back. From the first hint, `Shift+H` takes you to the last hint in the previous marked file.
The shortcuts wrap around and skip files without a marker.
After switching files with `J` or `K`, use `H` for the first hint in that file or `Shift+H` for the last.

| The hint says | Because the change |
| --- | --- |
| A test was removed or renamed | has fewer Python tests with that function name across the changed files |
| Skips a test | adds a mark such as `skip`, `skipif` or `xfail`, or raises `unittest.SkipTest` or `SkipTest` |
| Skips tests if an import fails | calls `pytest.importorskip(...)`. A missing package can skip an entire module |
| May exclude tests from pytest collection | sets `__test__ = False` or an attribute such as `test_refund.__test__ = False` in a Python test file |
| Suppresses diagnostics | adds or changes a `# noqa`, `# ruff: noqa`, `# flake8: noqa`, `# type: ignore` or `# pyright: ignore` comment in a `.py` or `.pyi` file |
| Changes which packages are installed | touches the dependencies in `pyproject.toml`, `setup.cfg` or `package.json`, a requirements file or a lock file |
| Changes what CI runs, or what runs on every commit | touches GitHub Actions, GitLab CI, a similar service, pre-commit or Husky |
| Problem in new code | has an error or a warning from the language server or the linter on a line that it wrote |
| Did not run when coverage was last measured | wrote lines that did not run in the last **Run with Coverage** |

- Only problems and lines that did not run wait until you select a file. This starts the language server if needed. Other hints appear in the file list immediately.
- If the test count drops without a skip in the report, press `H` to look for `__test__ = False`. In the same environment, run
  `pytest --collect-only -q` to check which cases pytest found and `pytest -rs` to see why it skipped any.
- Putting triple quotes around a test can also take it out of the run. The removal hint takes you to the definition inside the string.
  Editing a code sample in a docstring leaves the test list alone.
- Suppose `TestNorth` and `TestSouth` each contain a `TestStore` class with a `test_shipping` method. You move the
  southern test to a new file and delete the northern one. Press `H` to jump to the deletion of
  `TestNorth::TestStore::test_shipping`.
- Review looks for the full class and method name across files first. If the class also changed names, it looks
  for the same method name in the original file, then in other changed files. Check the assertions to see what the
  moved test still covers. Defining a method twice in one class counts only once.
- If a warning disappears, press `H` to check whether the change silenced it. For example, replacing `# noqa: F401` with `# noqa` broadens the exclusion.
  Within one change, each matching directive in the old text cancels one in the new text. Editing just the surrounding code keeps the hint quiet.
- If the file changed after coverage was measured, the window says so instead of marking the wrong lines. Measure again to see them.
- There is no score, and a file without hints can still be wrong.

## Hand your comments back

When you switch projects in the same window, the editor keeps one unfinished comment for each project.
Returning restores the text, selection and original location, even if the file changed in the meantime.
Press `Esc` to discard it. Closing the window discards all unfinished comments.

Press `C` on a line, write what should be different and press `Ctrl+Enter`. To comment on several lines, select them first with the mouse or
`Shift+↑` and `Shift+↓`. The comments are listed below the changes, and nothing
is written to your repository. Give them to the agent in one of these ways:

- `T` puts them in the input of an [agent](collaboration-ai.md#hand-work-to-an-agent) in this window's terminals. You press `Enter` yourself.
  When no agent is running there, the editor offers to start one with your comments as its task.
- `Shift+C` copies them.
- Check open comments and choose **Add to Handoff Draft** to combine them with selected failures.
- To [reuse the review as a workflow](agent-workflows.md#start-from-a-draft), choose **Use workflow…** and then **From draft…**.
  Check the selected comments and proposed paths. With no checked comments, the editor suggests the current file.
- An agent connected through the [MCP server](collaboration-ai.md#mcp-server) can read them itself and report each one when it is
  done.

A comment that an agent has dealt with is ticked and shows its note. Click it to see what changed since you wrote it, and choose
**Not Done** to open it again. `Delete` removes a comment. Finishing the review removes comments that were already handled when you finished.
If someone replies, corrects a reply or reopens a comment while the review is being saved, that comment stays in the list.
The project remembers the last comment number it issued. After deleting a comment and reopening the project,
a late agent reply to its number cannot close a new comment. Older files only record the numbers still present.

Comments from a pull request can be shown here too: see [Git](git.md#github-pull-requests-and-gitlab-merge-requests).

When an agent calls `get_review_comments`, the editor checks the saved files for the quoted code. If the code cannot be located, the reply keeps the original line and sets `changed_since`. This also applies to missing files, paths outside the project and files beyond the review limits of 1 MiB per file, 64 MiB or 2,000 paths per request. Check the location before editing.

### When two agents answer the same comment

The first reply stays on the comment. Sending it again checks that it was saved without notifying you twice. A different reply gets a conflict notice. If more work is needed, choose **Not Done** in Review to reopen the comment.

For MCP clients, call `get_review_comments` again after reopening. Pass the item's `reply_revision` to `resolve_review_comment` alongside its `id` and `note` whenever the field is present. The number stays the same, but each new round gets a fresh value. A reply from the previous round cannot close it.

### Recover comments after a save error

Use **Copy Path** to find this project's `comments.json`. Keep a backup before making changes. If the file cannot be read, repair it or restore a valid backup, then choose **Retry**. Your unfinished comment stays in the editor.

If a write fails, **Copy Local JSON** copies the whole local list, including replies and code excerpts. Save it somewhere private **before switching projects or closing the window**. Finishing a review leaves these replies in place. When you switch projects or close the window, the editor waits for pending writes. If saving fails, choose **Cancel** to return to Review. **Discard** drops the local copy and keeps the file on disk. A connected agent gets an error until the editor can save again.

- If the file was locked, release the lock and choose **Retry**. A file over 8 MiB needs to be reduced first.
- If someone else changed the file, keep both copies. Retry accepts the original file or an exact copy of the local version. To keep the other person's changes, reopen the project and compare them with your backup. The editor does not merge competing edits automatically.

## Choose what to compare with

**Before handoff** shows changes since the snapshot taken before a paste attempt. Check the time and hover over the entry
to see the worktree. This includes everyone’s saved changes, even after a commit. The last completed review stays separate.
If the checkpoint expires, choose another baseline explicitly.

Choose **Agents › Recent Handoffs › Review Changes** to open a specific comparison. The comment filter initially
shows only comments from that handoff. Clear it to see other comments. The full diff stays visible either way.
Finishing this review with `Shift+F` leaves the last completed project review in place.

In a handoff review, choose **Remember Current Version** to save the version on screen for this entry.
Switch between **Since confirmation** and **Since handoff** to see new changes or check the full result.
The comparison identifies new, changed again and reverted files. Check both paths of a rename against the agreed scope.
A change outside scope tells you what changed during that time. It cannot identify the author.
If a change touches a handled comment, check the note and decide whether to reopen it.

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
- When only upper and lower case of a name changed, Windows and macOS usually treat both names as one file. `R` then puts back the content only
  and shows the `git mv` command for the name.

## Checkpoints

The editor records the state of the whole project as a *checkpoint* when you open it, shortly after other programs change files,
when you finish a review and before each revert. This is how it can show changes in files that you never opened.

- Checkpoints are kept in the settings folder, under `checkpoints`. Your repository is not changed: no commits, no stashes, no index
  updates.
- Files that Git ignores are not recorded. New files are left out when they are larger than 4 MB each, or beyond 256 MB or 20,000 files
  together. The review window tells you when that happened.
- A new file that Git does not ignore is recorded even if it holds a password, so list such files in `.gitignore`.
- They are kept for five days and use up to 200 MB for each project. Your last review is kept longer.
- Projects without Git work too, but `git` must be installed.
