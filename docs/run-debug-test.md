---
title: Run, debug and test
nav_order: 8
---

# Run, debug and test

## Run

| To | Press |
| --- | --- |
| Run the current file | `Ctrl+Shift+F10`, or the green arrow in the gutter |
| Run what is selected in the header | `Shift+F10` |
| Choose what to run | `Alt+Shift+F10` |
| Run it again / stop it | `Ctrl+F5` / `Ctrl+F2` |
| Run any command | `Ctrl` twice |
| Send the selection to the Python Console | `Alt+Shift+E` |

Each program gets its own tab in the **Run** window (`Alt+4`), with colours, progress bars and a line for typing input.
Click a file path in a traceback to open it. **Services** (`Alt+8`) lists everything that is running.

`Ctrl` twice opens **Run Anything**: type the name of a configuration, a Python file, `pytest`, `pip install` or any other
command. `Shift+Enter` debugs it instead.

### Run configurations

A configuration remembers what to run and how. Create one with **Run › Edit Configurations…**.

| Type | What it runs |
| --- | --- |
| Python script or module | With arguments, interpreter options, working folder, environment variables and `.env` files |
| pytest, unittest, doctest, Nose, Twisted Trial | Tests |
| Django, Flask, FastAPI | The development server, on a host and port you choose |
| Django `manage.py` task | Any management command |
| tox, Sphinx | Test environments, or a documentation build |
| Shell script | A script with the shell you name |

- The editor recognises Django, Flask and FastAPI projects and offers their configurations first.
- **Import** reads PyCharm's configurations from the project's `.idea` folder.
- **Before launch:** lists what to run first: another configuration or an external command. If one fails, the launch is
  cancelled.

### Coverage and profiling

- **Run › Coverage and Profiling › Run with Coverage**, also in the header, colours the lines that ran.
  `Ctrl+Alt+F6` switches between the last four results.
- **Run › Coverage and Profiling › Profile** shows where the time goes. Choose cProfile, yappi or pyinstrument in
  **Run › Coverage and Profiling › Profile With**.
- **Run › Coverage and Profiling › Benchmark…** runs the program 2 to 10 times and compares the times.
- Figures from matplotlib appear in the **Plots** window.

## Debug

![The debugger paused at a breakpoint, with values in the code](assets/images/debug-en.png)

Debugging uses `debugpy`, which the editor offers to install in the project's interpreter.

| To | Press |
| --- | --- |
| Debug the current file / the selected configuration | `Ctrl+Shift+F9` / `Shift+F9` |
| Set or remove a breakpoint | `Ctrl+F8`, or click in the gutter |
| Run one line / step into a call / step out | `F8` / `F7` / `Shift+F8` |
| Choose which call on the line to step into | `Shift+F7` |
| Continue / continue to the caret | `F9` / `Alt+F9` |
| Move to the caret without running the lines between | **Run › Debugging Actions › Jump to Cursor** |
| Evaluate an expression | `Alt+F8`, or `Ctrl+Alt+F8` for the selection |
| Show where the program is paused | `Alt+F10` |
| See all breakpoints | `Ctrl+Shift+F8` |

- **Jump to Cursor** skips the intervening statements. If Python refuses a jump at function entry, choose an
  executable line in the same function or press `F8` before trying again. If the program stopped somewhere else
  in the meantime, check the call stack and select the destination again.
- **Breakpoints** can have a condition, a hit count or a message to log instead of stopping. Right-click the red dot.
  `Ctrl+Alt+Shift+F8` sets one that works only once. **Add Function…** in the list of breakpoints stops whenever a
  function with that name is called.
- **Values** appear at the end of each line while the program is paused, and changed values are coloured. The **Debug**
  window (`Alt+5`) shows the call stack, the variables and your watches; you can change a value there.
- **Exceptions**: **Run › Breakpoints › Exception Breakpoints** pauses where an exception is raised, or only when nothing
  catches it.
- **Child processes**: breakpoints also work in the Python processes your program starts, such as `multiprocessing`
  workers. When several are paused, choose one from the thread list; **Continue** resumes the one on screen.
- **Library code** is skipped. To step into it, clear **Just My Code** in the **Debug** window's settings menu, where you
  can also turn off **Debug Child Processes**. Both apply to the next debug session.
- **Running programs**: **Run › Attach › Attach to Process…** (`Ctrl+Alt+F5`) debugs a Python program that is already
  running under `python -m debugpy --listen`. **Run › Attach › Debug on Remote Host…** debugs on [another computer](embedded.md#raspberry-pi-over-ssh).

### JavaScript

**Run › JavaScript › Debug JavaScript with Node.js** debugs a script and **Run › JavaScript › Connect to Chrome…** debugs a
page, with the same keys. **Run › JavaScript › Node.js Interpreter…** chooses which Node.js to use.

## Test

![The Tests window after a run](assets/images/tests-en.png)

- Click the arrow beside a test, or use **Run › Tests › Run Tests in Current File** and
  **Run › Tests › Run All Tests in Project**.
- The **Tests** window (`Alt+Shift+8`) shows the results as a tree with times. **Rerun Failed** runs only the failures;
  double-click a failure to open it.
- To take over a failed test, select it and press **Debug Test**, or right-click it. The program stops at the line that failed,
  with its variables, without a breakpoint. This works on a remote host and in a container too.
- **Send to Agent** hands the failures, or the stopped debugger, to a [coding agent](collaboration-ai.md#hand-work-to-an-agent).
- **Add to Handoff Draft** takes the selected failures from one local pytest run, or all failures when nothing is selected.
  After pasting, **Rerun Handoff Tests** uses their full node IDs and original configuration. Keep the original tab open.
  A missed, skipped or cancelled case prevents an all-pass result. The worktree overview keeps the original configuration's result.
  Switch entries in **Agents › Recent Handoffs** to rerun another set. Each result stays with its handoff.
  **Samples match** means the saved files matched before and after the run and at the latest check.
  It cannot rule out changes that were undone between checks. Save any edits and rerun if files changed or could not be verified.
- `Alt+Shift+R` runs the last tests again.

- In **Cases**, compare each node ID with its previous result. Use **Rerun checked** to retry a subset.
  Run the complete target list to verify a handoff. For a missing case, run the local suite, compare the full IDs
  and choose **Confirm replacement**. Use **Debug failure** to investigate a failure.
- At a stop, use **Run › Choose Stop Details for Handoff…**. Only the reason and location start checked.
  Select loaded frames and variables, mask sensitive values and preview the text. Remember a selection to compare
  stops in this session. Resuming expires the stop. Sharing text leaves control with the current debugger owner.
- To verify changes in another worktree, use **Preview checked** and copy the list. Run the destination's local pytest
  configuration first. Open **Integration tests** there to preview the clipboard and check the destination.
  Only exact node IDs from its local results qualify. Choose **Add tests**, repeat for other sources, then run
  **Rerun Handoff Tests**. Only the destination run counts.

To [build a workflow](agent-workflows.md#start-from-a-draft) from these failures, choose **Use workflow…** in the handoff draft,
then **From draft…**. Bind the proposed `tests` slot to a full local configuration.
For an order-dependent failure, follow the [refund walkthrough](workflow-checks.md#reproduce-the-refund-failure)
to record the failing order before the fix and rerun it after saving.

### Verify a fix case by case

- In the handoff results, use **Errors only** to find setup and execution errors. A later pass after an error
  shows that execution recovered. It takes an earlier assertion failure to demonstrate a fix.
- Select a case and choose **Compare runs**. Describe the expected failure and enter its location.
  Use **Run as original** and **Run as candidate** on the corresponding saved versions. Inspect the full node ID,
  assertions, parameters, skips, known fixtures and configuration. Changed or unknown conditions limit the comparison.
  Rerun locally even if an imported file includes a result.
- Choose **Measure case** to run just that test with coverage. **Changed lines** shows which measured cases
  reached a line, partial branches and missing data. Save and measure again after editing. Choose a line to debug
  only after checking which session controls the debugger.

### Reproduce a failure in order

In **Tests**, select a local pytest failure and choose **Compare execution order…**. Select another run to
compare occurrences of the same node. Open **Fixtures** or **Go to Source** to inspect the code. A test
that ran earlier is a lead. To check whether it matters, run these comparisons.

1. Pick **Use as target**, then **Target only** and **Run trial**.
2. Keep the cases that should precede the target. Use **Add prerequisite…** to select any other case from
   this report. Drag or move the rows. Choose **In the listed order** and run again.
3. Choose **Target first** to move only the target. Check the observed order in **Trials**. Each trial
   starts one new process. A plugin can change the order that pytest actually uses.
4. Pin a failure and a control. Check the steps that must stay, omit half of the remaining prerequisites
   and inspect both lists before running. Use an earlier trial to try a different subset. The shortest
   observed reproduction may still contain unnecessary steps.

The window keeps 20 trials, including up to two pinned trials. Switching projects clears them. Parallel
runs, skipped cases, incomplete events and changed files cannot prove a fix. The event limit is 5,000 cases
or 4 MiB. Each trial accepts up to 50 steps. You still need to verify the original test targets.

If the same order on the same saved version also failed, choose **View counterexample** to inspect that trial.
Your prepared order stays in place. If the trial has expired, you can still see its number. Review the discrepancy
before accepting a later pass. While any trial of that order and configuration remains, the window keeps the latest
failure number for up to 20 versions. Removing the last matching trial clears those numbers.

Use **Add to Handoff Draft** on a saved trial. Check the preview before including node IDs. Parameter
values may contain private data. You can prepare separate assignments for investigation and regression
tests. Review the scope and recipient of each draft. After you paste it, press Enter in the terminal to send it.

In **Prepare trial**, choose **Debug sequence…**. Check the controller, steps and target. Choose the
step and line for a breakpoint, then start debugging. At a stop, inspect the actual position, hit count
and first failure. Expand the cache fields you need before selecting them for a two-stop comparison.
The selected values expire with the session. Return to the order and run it again for verification.
[Share the order and compare replies](collaboration-ai.md#share-a-pytest-order-with-another-agent).

#### Require an order for acceptance

In **Check integration…**, select a criterion and open **Order requirements…**. Select a failing trial
from before the fix. Run the same order on the saved changes with the same local mapping and configuration.
Choose the passing trial and optionally add a target-first control. In **Tests**, choose **Run full configuration…**.

Review changes to tests and fixtures. A later failure on this version requires another successful trial.
Removing the failed entry cannot clear that requirement. Select **Reference only** for a comparison that
should not block acceptance. Each required environment and the original handoff still need verification.

### Plan reruns across configurations

Choose **Plan reruns** in the handoff test toolbar. Check the reason for each suggestion. Select a local report with
the same full node ID, mark the environment **Required** if needed and choose **Apply environment**. Run each group
separately. **Next unverified** finds remaining cases. Use the conflicting outcomes filter to compare configurations.
You still need a full run of the original targets for acceptance.

For a failed case choose **Debug failure**. Check the controller and breakpoint first. Expected values use text equality
or inequality. At a stop, select loaded variables and check the local history preview before choosing **Remember Checked
Variables**. Up to 20 fields per stop and two stops stay in the current session. **Clear comparison** removes them.
Only current selections can go into a draft. Resuming invalidates that stop.

For pytest fixtures, `Ctrl+B` on a parameter opens the fixture, `Ctrl+Q` shows its scope and documentation, and completion
suggests fixtures in a test's parameter list.
