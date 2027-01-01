---
title: Review what AI changed
nav_order: 3.5
---

# Review what AI changed

You asked a coding agent for something and it says it is done. This page takes you from there to a commit you can stand behind. It
works with any agent that changes files in your project, whether it runs in a terminal, in another app or in the editor's own
terminal.

![The Review window with a hint about a skipped test](assets/images/review-en.png)

## Try the shipping example from the tour

With Git, Python and pytest installed, run this from the JEditor Native source root. Choose a folder that does not yet exist.

```powershell
python exe/agent_rehearsal.py ../shipping-practice --shipping
```

Once the script succeeds, go to `../shipping-practice` and run `python -m pytest -q -rs`. Two tests pass and one is skipped.
This exercise uses one local repository. You can work through it without an agent.

1. Run `JEditorNative --review` in the exercise folder. Press `H` to find the skip above `test_free_shipping`. Press `R` to revert that change.
2. Run pytest again. The $49 and $60 orders still pass. The $50 order gets a $5 fee. Set a breakpoint on the condition in `shipping.py` and debug the failed test.
3. Change `total > FREE_AT` back to `total >= FREE_AT`. Remove the unused `import pytest` in the test file, save and run again. Check for `3 passed`.

For a handoff across worktrees, try the [refund example](collaboration-ai.md#practice-with-three-worktrees).
To track both assignments through acceptance, [import the refund workflow](agent-workflows.md#bring-two-changes-back-to-the-integration-window).

## Restore a deleted test

Both runs say `3 passed`. Did they cover the same cases? Use a development build to try this example. From the source root, create a new exercise.

```powershell
python exe/agent_rehearsal.py ../lost-test-practice --lost-test
```

1. In `../lost-test-practice`, run `python -m pytest -q`. All three tests pass. Run `python -m pytest --collect-only -q`. The list includes the receipt test but omits `test_免運`, the free shipping test.
2. Run `JEditorNative --review .`. Press `H` to find the deletion on line 4 of `test_00_shipping.py`. Press `R` to restore just that change. Keep `test_10_receipt.py`.
3. Run the tests again. Expect `1 failed, 3 passed`. In `shipping.py`, change `total > 50` to `total >= 50`, save and rerun. All four tests pass, including the new receipt test.

## Before the agent starts

Nothing is required: your first review compares with the last commit. Two things help:

- **Give it its own worktree** when you want to keep working, or when several agents run at once. Choose **Git › Worktrees…**, then
  **New Worktree…**. You can start the agent from there too. See [worktrees](git.md#start-an-agent-in-a-worktree).
- **Let it ask the editor.** Choose **Tools › MCP Server › Copy Client Configuration** and run the command once. The agent can then read
  your comments and check its work for problems. You decide whether it may also run tests, debug or change files. See
  [MCP server](collaboration-ai.md#mcp-server).

## 1. Open the changes

Run this in the project folder:

```powershell
JEditorNative --review
```

If the project is open already, press `Ctrl+Alt+Shift+K` instead. With several worktrees, **Git › Worktrees…** shows how many changes
you have not seen in each one; press `Enter` on the one you want.

You see everything that changed since your last review, also when the agent has committed it or you never opened the file.

## 2. Read each change once

Press `M` when a change is fine. The next unseen one comes up by itself, and when none is left the review is complete. You can close
the window at any time: what you have seen stays seen, unless somebody changes it again.

Start with the files marked ⚠. They removed or skipped a test, changed the dependencies or CI, have a problem in a new line or have new
lines that no test ran. Press `H` for the next hint or `Shift+H` for the previous one. A file without hints can still contain a mistake.

If fewer tests pass than before, press `H` to check the hints. When a test at the same location is now inside another
function, Review suggests checking its indentation. After fixing it, run `python -m pytest --collect-only -q` to verify
that pytest lists the test again.

## 3. Deal with what is wrong

| When | Do this |
| --- | --- |
| The change should not be there | Press `R` to put the earlier version back. `U` undoes that |
| The agent should do it differently | Press `C` on the line, write what you want, and press `Ctrl+Enter` |
| It is quicker to fix it yourself | Press `Enter` to open the file at that line |

When you have written your comments, press `T` to put them in the terminal where the agent runs, or `Shift+C` to copy them. A
connected agent can read them itself. It ticks each comment that it has dealt with, and a click on the comment shows what changed.
Only the new changes are unseen, so the second round is short.

## 4. See it run

- Press `Shift+F10` to run the program, or choose **Run › Tests › Run All Tests in Project**.
- If a test fails, select it in the **Tests** window and press **Debug Test**. The program stops at the line that failed, with its
  variables. You do not need a breakpoint.
- **Send to Agent** in the **Tests**, **Problems** and **Debug** windows gives the agent what you see there. Press `Enter` in its terminal
  to send it.
- When a connected agent is debugging, you can watch the same session. **Take Over** in the status bar gives you control.

More in [Run, debug and test](run-debug-test.md).

## 5. Commit what you accept

Press `Ctrl+K`, choose the files or single lines, write the message and commit. The next review starts from here.

All keys, what the hints mean and where checkpoints are kept are in [Review changes](review.md).
