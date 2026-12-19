---
title: Run, debug and test
nav_order: 7
---

# Run, debug and test

## Run

| Action | Keys |
| --- | --- |
| Run the current file | `Ctrl+Shift+F10` (or the green arrow in the gutter next to `if __name__ == "__main__":`) |
| Run the selected configuration | `Shift+F10` |
| Choose a configuration and run it | `Alt+Shift+F10` |
| Run Anything: a configuration, a Python file, `pytest`, `pip install`, `npm run` or any command | `Ctrl` twice |
| Rerun | `Ctrl+F5` |
| Stop | `Ctrl+F2` |
| Stop background processes | `Ctrl+Shift+F2` |
| Execute selection in the Python Console | `Alt+Shift+E` |

Each configuration runs in its own tab of the **Run** window (`Alt+4`) with ANSI colours, progress bars and an input
line that sends text to the program's standard input. File paths in tracebacks are links. **Services** (`Alt+8`)
lists every running configuration so you can stop them one by one.

### Run configurations

**Run › Edit Configurations…** creates and edits configurations:

| Type | What it runs |
| --- | --- |
| Script / Module | `python script.py` or `python -m module`, with parameters, interpreter options, working directory, environment variables and `.env` files |
| Python tests | pytest when installed, otherwise unittest |
| pytest, unittest, doctest, Nose, Twisted Trial | The chosen runner |
| tox | Selected environments, for example `py311,py312` |
| Sphinx docs | A documentation build into an output folder |
| Shell script | A script run by an explicit shell such as `pwsh` or `bash` |
| Django server / manage.py task | `manage.py runserver host:port` with a settings module, or any manage.py command |
| Flask server / FastAPI | `python -m flask run` or `python -m uvicorn module:app`, with host and port |

The editor detects Django, Flask and FastAPI in the project and offers them first under **+** (and in the Run
selector when there is no configuration yet). Debugging a server turns its reloader off so breakpoints are hit.
**Tools › Django › Run manage.py Task…** (`Ctrl+Alt+R`) runs a task such as `migrate` in the Run window. Server
URLs in the Run window open in the browser, and **Stop** ends the server together with any reloader it started.

**Import** reads the run configurations in the project's `.idea` folder, so PyCharm projects keep theirs.

### Profile, benchmark and coverage

- **Run with Coverage** (toolbar or Run menu) colours covered, partly covered and missed lines in the gutter.
  **Show Code Coverage Data** (`Ctrl+Alt+F6`) switches between the last four results.
- **Run › Coverage and Profiling › Profile** runs the program under a profiler and shows functions and call edges; **Benchmark…** times 2–10
  separate runs. **Run › Coverage and Profiling › Profile With** picks cProfile (built in), yappi (wall clock or CPU time, all threads) or
  pyinstrument (sampling, so the Calls column is hidden). If the chosen profiler is missing, the editor offers to
  install it or to use cProfile for this run.
- Plots from matplotlib appear in the **Plots** tool window.

### Before launch

In **Run › Edit Configurations…**, a configuration's **Before launch** list runs tasks first, in order: **Run
Another Configuration** (which runs its own tasks too; loops are refused) or **Run External Command** (a program
with arguments and a working folder, never through a shell). A failed task cancels the launch and **Stop** cancels
the tasks. Untick **Activate tool window** to keep the Run window from coming forward. PyCharm's before-launch tasks
are imported with its run configurations.

Run Anything runs Python commands as ad-hoc configurations in the Run window (`Shift+Enter` debugs them) and any
other command line in the project folder, without a shell. Recent commands are kept per project.

## Debug

Debugging uses **debugpy** in the project's interpreter; the editor offers to install it.

| Action | Keys |
| --- | --- |
| Debug the current file / the selected configuration | `Ctrl+Shift+F9` / `Shift+F9` |
| Toggle a line breakpoint | `Ctrl+F8` or click the gutter |
| Toggle a temporary breakpoint | `Ctrl+Alt+Shift+F8` |
| View breakpoints | `Ctrl+Shift+F8` |
| Step over / into / out | `F8` / `F7` / `Shift+F8` |
| Smart step into | `Shift+F7` |
| Run to cursor | `Alt+F9` |
| Resume | `F9` |
| Evaluate expression / quick evaluate | `Alt+F8` / `Ctrl+Alt+F8` |
| Show execution point | `Alt+F10` |
| Attach to a process / to debugpy | `Ctrl+Alt+F5` / **Run › Attach › Attach to debugpy…** |

Right-click a breakpoint to add a condition, a hit count or a log message. The **Debug** window (`Alt+5`) shows
frames, variables (with Set Value), watches and an evaluation line. **Run › Stop on Raised Exceptions** and
**Stop on Uncaught Exceptions** pause where an exception happens.

While paused, each line of the current function shows the values of the locals it uses at its end, and values that
changed since the previous stop are coloured. Turn this off with **Show Values Inline** in the Debug window's
**Settings** menu or in **Settings › Run and Terminal**.

## Test

In pytest tests, `Ctrl`+click or `Ctrl+B` on a fixture parameter opens the fixture (class, module or the nearest
`conftest.py`), Quick Documentation shows its scope and docstring, completion in a test's parameter list offers
fixtures, and Find Usages on a fixture lists the tests that use it. An unknown fixture gets a weak warning.


- Click the run marker next to a test, or use **View › Tool Windows › Tests › Run Tests in Current File** / **Run All Tests in Project**.
- The **Tests** window (`Alt+Shift+8`) shows a tree of passed, failed and skipped tests with durations. Filter
  it, run the selected tests or **Rerun Failed**, rerun the last tests with `Alt+Shift+R`, and double-click a
  failure to open it.
- **Navigate › Go To › Go to Test** jumps between a module and its tests.

## JavaScript

**Run › JavaScript › Debug JavaScript with Node.js** and **Connect to Chrome…** debug JavaScript through the Chrome DevTools
protocol, with breakpoints and stepping like Python. **Run › JavaScript › Node.js Interpreter…** chooses the Node.js that runs it;
leave it empty to use `node` from `PATH`, skipping folders inside the project.
