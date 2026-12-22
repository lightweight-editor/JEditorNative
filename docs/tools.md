---
title: Tools
nav_order: 9
---

# Tools

## Terminal and Python Console

- **Terminal** (`Alt+F12`) opens PowerShell in the project folder with the project's venv activated. Open more tabs
  with `Ctrl+Shift+T`. Chinese, Japanese and Korean input work, and file paths in output are
  links. Programs that use the mouse (vim, htop, mc) get clicks and the wheel; hold `Shift` to select text yourself.
  Resizing rewraps long lines, scrollback included. **Settings › Run and Terminal** sets the default shell from the shells found on this computer (PowerShell 7,
  Windows PowerShell, Command Prompt, Git Bash, WSL) or any command line; the **▾** beside **+** opens one tab with
  another shell.
- **View › Tool Windows › Python Console** starts an interactive interpreter of the project. Select code in the editor and press
  `Alt+Shift+E` to send it there. **Show Variables** on its toolbar lists the console's variables beside it; expand
  dicts, lists and objects to see their contents (values are shown safely, without running properties). Right-click
  a variable, or an item of a list or dict, and choose **Set Value…** to give it a Python literal such as `42`,
  `'text'` or `[1, {'a': 2}]`; the console reads it with `ast.literal_eval`, so nothing runs. With **Use
  IPython if available** on, the console starts IPython when the project interpreter has it.
- Right-click a DataFrame, Series, NumPy array or nested list in the console's variables or the debugger's
  Variables and choose **View as DataFrame** / **View as Array** (double-click in the console). The Data View loads
  rows as you scroll, shows dtypes and the shape, picks a slice for arrays above two dimensions, and has a float format
  such as `%.3f` and a **Colored** heat map.
- **View › Tool Windows › Python Packages** lists the project interpreter's packages, finds a package on PyPI by its
  exact name, shows its versions and links, checks installed packages for updates, and installs, upgrades or deletes
  with your pip / uv choice. **Tools › Show Python Bytecode** shows the `dis` output of the current Python editor.

## Jupyter notebooks

**File › New › New Jupyter Notebook…** creates one; opening an `.ipynb` file shows its cells. Editing works offline.

- Run a cell with `Ctrl+Enter`, or run it and move on with `Shift+Enter`. Cells run in a persistent kernel of the
  project's interpreter, which needs `jupyter_client` and `ipykernel`.
- Output shows text, PNG images and HTML such as pandas DataFrames as static tables (scripts and external
  resources are never loaded). `input()` and `getpass()` open an input box.
- **Interactive widgets** from ipywidgets appear as native controls above the output: sliders, progress bars, text
  and number fields, checkboxes, toggle buttons, dropdowns and radio buttons, buttons, labels, HTML (as text),
  HBox / VBox and Output. Moving a slider or clicking a button runs the kernel's observers and callbacks, as in
  JupyterLab.
- Widgets that need their own JavaScript, such as bqplot charts or ipyleaflet maps, show **Open Interactive View**:
  a separate window draws the widget with a built-in browser engine and stays connected to the kernel, so selections,
  zoom and callbacks behave as in JupyterLab. The widget's JavaScript is downloaded from the internet the first time.
  **Open in Browser** instead saves a snapshot for your web browser; changes made there do not reach the kernel.
- Opening a notebook never runs its code.

## Database

**Tools › Database** opens SQLite, PostgreSQL and MySQL / MariaDB consoles (PostgreSQL needs `psycopg` 3 and
MySQL / MariaDB needs `PyMySQL` in the project interpreter; add connections with **Settings › Database › Add**).
Passwords are asked for when connecting and never stored; remote MySQL hosts need a trusted TLS certificate.

- Browse schemas and tables, preview rows, and run queries with `Ctrl+Enter` in independent query tabs.
- Query tabs are read-only by default; writes need an explicit confirmation. Results are capped at 1,000 rows
  and 100 columns and can be exported to CSV.
- **Diagram** draws the tables, columns, primary keys and foreign keys as an entity-relationship diagram.

## Services and Docker

**Services** (`Alt+8`) lists running configurations and, when the `docker` or `podman` CLI is available, a
**Docker** page. Its toolbar chooses the engine: Automatic (docker when found, else podman), Docker or Podman;
Compose with Podman needs Podman 4.7 or later and a compose provider. The page shows:

- containers grouped by Compose project: start, stop, restart, or show the last 500 log lines of a container
  or a whole project;
- **Compose Up** / **Compose Down** for the project's `compose.yaml` or `docker-compose.yml` (down asks first);
- **Images**, **Volumes** and **Networks** tabs that remove a resource after confirmation.

## Diagrams and charts

- **Tools › Show Diagram** (`Ctrl+Alt+Shift+U`): UML class diagrams of a file or folder, and module import
  diagrams. Double-click a box to open it; Save as PNG on the toolbar.
- **Tools › Charts** plots a CSV or TSV file.
- **Tools › JSONPath** queries the current JSON buffer and highlights the matches.

## Tasks and contexts

A context is a named set of open files. **Tools › Tasks & Contexts**:

| Action | Keys |
| --- | --- |
| Save the open files as a context | `Alt+Shift+S` |
| Load a context | `Alt+Shift+L` |
| Clear the context (close tabs without unsaved changes) | `Alt+Shift+X` |
| Open a task from your issue tracker | `Alt+Shift+N` |

**Open Task…** lists the open issues assigned to you, from Jira or YouTrack (**Configure Issue Tracker…**, token
from `JIRA_API_TOKEN` / `YOUTRACK_TOKEN` or asked once per session) or through `gh` for GitHub and `glab` for
GitLab. Each task keeps its own context, and the time the editor is in the foreground is added up per task.

## Performance scripts

**Help › Run Performance Script…** measures how long IDE operations take, like JetBrains' Performance Testing
plugin. A script is a text file with one step per line:

```text
# open a big file and type in it
%openFile src/app.py 120
%goto 120 1
%type value = compute()\n
%action Reformat Code
%waitForBackground 10000
%wait 500
```

`%openFile` (relative to the project, optional line), `%goto <line> <column>`, `%type` (real key presses, `\n` is
Enter), `%action` (a menu command's text), `%wait <ms>` and `%waitForBackground [ms]` run in the real window. The
results list each step's time and the editor's memory afterwards, with a **Copy** button.

## HTTP Client

Open a `.http` or `.rest` file (or **Tools › HTTP Client › Create Request in HTTP Client**) and press `Ctrl+Enter` or
click the green arrow beside a request to send it with curl; **Run All Requests in File** sends them in order.
Requests use PyCharm's format: `###` between requests, `# @name`, headers, a body or `< ./file`, and {% raw %}`{{variables}}`{% endraw %}
from the file, from `http-client.env.json` and from `http-client.private.env.json` (choose the environment in the
banner). The **HTTP Client** tool window shows the status, time, headers and body and keeps the last 50 responses
per project, with credential headers masked. Response handler scripts ({% raw %}`> {% %}`{% endraw %}) are not run.

## Other tools

- **Plots** shows matplotlib figures from runs.
- **View › Web Browser** opens a tabbed web browser in its own window: back, forward and reload, an address bar
  that opens what looks like an address and searches for anything else, **+** or `Ctrl+T` for a new tab, `Ctrl+F` to
  find in the page and downloads that ask where to save. The browser is a separate program that starts only when you
  open it and ends when you close its window, so it uses no memory the rest of the time. Pages that open a new window
  open a new tab instead, and tabs left in the background for a few minutes are frozen and then unloaded until you
  return to them. Where the browser is not included (the macOS build), the menu item opens your system browser.
- **Code › Build Project** (`Ctrl+F9`) checks every Python file for syntax errors.
- **Tools › Remote Hosts**, **Deployment** and **Remote Development**: see [Remote work](remote.md).
- **Code With Me**, **AI Assistant** and **MCP Server**: see [Collaboration and AI](collaboration-ai.md).
