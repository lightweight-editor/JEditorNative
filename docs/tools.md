---
title: Tools
nav_order: 11
---

# Tools

- [Terminal](#terminal)
- [Python Console](#python-console)
- [Python packages](#python-packages)
- [Jupyter notebooks](#jupyter-notebooks)
- [Databases](#databases)
- [HTTP requests](#http-requests)
- [Docker and Podman](#docker-and-podman)
- [Diagrams and charts](#diagrams-and-charts)
- [Tasks and contexts](#tasks-and-contexts)
- [Web browser](#web-browser)
- [Performance scripts](#performance-scripts)

## Terminal

`Alt+F12` opens a terminal in the project folder with the project's virtual environment active.

- `Ctrl+Shift+T` or **+** opens another tab. The arrow beside **+** opens one with a different shell, such as Command
  Prompt, Git Bash or WSL.
- Choose the default shell in **Settings › Run and Terminal**.
- File paths in the output are links. In programs that use the mouse, such as `vim` or `htop`, hold `Shift` to select text.
- Drag files or pictures from the project tree or Explorer into the terminal to paste their paths, for example to show a
  picture to an agent. The file itself stays where it is.

## Python Console

**View › Tool Windows › Python Console** starts an interactive interpreter of the project.

- Select code in the editor and press `Alt+Shift+E` to run it there.
- **Show Variables** lists the variables beside the console. Right-click one and choose **Set Value…** to change it to a
  Python literal such as `42` or `['a', 'b']`.
- Turn on **Use IPython if available** to get IPython when the interpreter has it.

**Tables.** Right-click a DataFrame, Series, NumPy array or nested list, here or in the debugger, and choose
**View as DataFrame** or **View as Array**. Rows load as you scroll. You can set a number format such as `%.3f`, and
**Colored** turns the table into a heat map.

## Python packages

**View › Tool Windows › Python Packages** lists the packages of the project's interpreter. Type an exact name to find a
package on PyPI, choose a version and install it, or use **Check for Updates**.

## Jupyter notebooks

Open an `.ipynb` file, or create one with **File › New › New Jupyter Notebook…**. You can edit without a kernel; running
needs `ipykernel` and `jupyter_client` in the project's interpreter. Opening a notebook never runs its code.

- `Ctrl+Enter` runs a cell; `Shift+Enter` runs it and goes to the next.
- Text, images and tables appear below the cell. Scripts in the output are not run.
- **Widgets** from `ipywidgets` (sliders, buttons, dropdowns and so on) work like in JupyterLab.
- Widgets with their own JavaScript, such as bqplot charts and maps, have a button **Open Interactive View**, which opens
  them in a separate window connected to the kernel. The first time, it downloads the widget's code from the internet.
  [Not every system has this window](install.md#what-differs-between-systems); **Open in Browser** works everywhere.

## Databases

**Tools › Database** opens a console for SQLite, PostgreSQL, MySQL or MariaDB. Add connections in
**Settings › Database**, or with **Data Sources…**.

- Browse the tables on the left. `Ctrl+Enter` runs the query. Each query tab is independent.
- Queries are **read-only** unless you choose **Write…** and confirm.
- Results show at most 1,000 rows and 100 columns; **Export CSV…** saves them.
- **Diagram** draws the tables with their keys and relations.

Passwords are asked for when you connect and are never stored. PostgreSQL needs `psycopg` 3 and MySQL needs `PyMySQL` in
the project's interpreter. A MySQL server on another computer needs a trusted TLS certificate.

## HTTP requests

Write requests in a `.http` or `.rest` file, in the same format as PyCharm, and press `Ctrl+Enter` or click the green arrow
beside one. **Tools › HTTP Client › Create Request in HTTP Client** starts a new file.

```http
### List the orders
GET https://api.example.com/orders?limit=10
Accept: application/json

### Create one
POST https://api.example.com/orders
Content-Type: application/json

{"item": "tea", "count": 2}
```

- Variables in double braces come from the file, from `http-client.env.json`, or from `http-client.private.env.json` for
  secrets. Choose the environment above the editor.
- The **HTTP Client** window shows the status, time, headers and body, and keeps the last 50 responses of the project.
  Headers with credentials are masked.

<!-- {% raw %} -->

### Use a value from a response

A response handler can keep a value for the requests after it, such as the token of a sign-in:

```http
### Sign in
POST https://api.example.com/login
Content-Type: application/json

{"user": "me", "password": "{{password}}"}

> {%
    client.global.set("token", response.body.token);
%}

### List the orders
GET https://api.example.com/orders
Authorization: Bearer {{token}}
```

- Values can come from `response.body`, `response.status` and `response.headers.valueOf("Name")`.
- They stay in memory until you close the project and are never written to a file.
- Other scripts do not run. When a line is not one of these forms, nothing in that handler runs and the response says so.

<!-- {% endraw %} -->

## Docker and Podman

Open **Services** (`Alt+8`) and choose the **Docker** page. The toolbar chooses the engine.

- Containers are grouped by Compose project. Start, stop or restart them, or read the last 500 lines of their logs.
- **Compose Up** and **Compose Down** use the project's `compose.yaml` or `docker-compose.yml`.
- **Images**, **Volumes** and **Networks** list the rest and can remove an item after you confirm.

Compose with Podman needs Podman 4.7 or later.

## Diagrams and charts

- **Tools › Show Diagram** (`Ctrl+Alt+Shift+U`) draws the classes of a file or folder, or the imports between modules.
  Double-click a box to open it, and use the toolbar to zoom or save a PNG.
- **Tools › Charts** plots a CSV or TSV file.
- **Tools › JSONPath** queries the open JSON file and highlights the matches.
- **Tools › Python › Show Python Bytecode** shows the bytecode of the current file.

## Tasks and contexts

A **context** is a named set of open files. Save one per piece of work and switch between them.

| To | Press |
| --- | --- |
| Save the open files as a context | `Alt+Shift+S` |
| Load a context | `Alt+Shift+L` |
| Close everything that has no unsaved changes | `Alt+Shift+X` |
| Start work on an issue | `Alt+Shift+N` |

**Tools › Tasks & Contexts › Open Task…** lists the issues assigned to you. GitHub and GitLab use the `gh` and `glab`
programs. For Jira and YouTrack, enter the server in **Tools › Tasks & Contexts › Configure Issue Tracker…**; the token
comes from `JIRA_API_TOKEN` or `YOUTRACK_TOKEN`, or is asked for once per session. Each task has its own context, and the
editor adds up the time you spend on it.

## Web browser

**View › Web Browser** opens a browser window with tabs, find in page and downloads. The address bar opens addresses and
searches for anything else. It is a separate program that ends when you close its window. Tabs in the background are
frozen after a few minutes and reload when you return to them. Where it is missing or cannot start, the menu
opens your own browser.

### Hand an element to an agent

To have an agent change something you see on a page, for example one that your development server shows:

1. Press **Comment on an Element** in the browser, or `Ctrl+Shift+C`, and click the element. `Esc` cancels.
2. Write what should change, and press **Send to Agent**.

The text goes into the input of the [agent](collaboration-ai.md#see-what-each-agent-is-doing) in this window's terminal; with several, you
choose one. Read it, then press `Enter`. It holds your comment, the page's address, a CSS selector, and the element's size, text, main styles
and HTML, shortened when it is long.

- The values of password and hidden fields are left out. For a page that is not on this computer or your local network, so is everything
  behind the `?` of its address.
- A click on a frame picks the whole frame.
- The page cannot see your comment.

## Performance scripts

**Help › Run Performance Script…** measures how long the editor takes to do something. A script is a text file with one
step per line:

```text
# open a big file and type in it
%openFile src/app.py 120
%goto 120 1
%type value = compute()\n
%action Reformat Code
%waitForBackground 10000
%wait 500
```

| Step | What it does |
| --- | --- |
| `%openFile <file> [line]` | Opens a file of the project |
| `%goto <line> <column>` | Moves the caret |
| `%type <text>` | Presses the keys; `\n` is `Enter` |
| `%action <name>` | Runs a menu command by its text |
| `%wait <ms>` | Waits |
| `%waitForBackground [ms]` | Waits until background work is done |
| `%waitForReview [ms]` | Waits until the [Review](review.md) window shows its first difference |

The result lists the time of each step and the editor's memory after it.
