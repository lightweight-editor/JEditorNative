---
title: Your first project
nav_order: 3
---

# Your first project

![The welcome screen](assets/images/welcome-en.png)

## Open or create a project

The welcome screen appears when no project is open.

- **Open Project** opens a folder. A project is just a folder; nothing is written into it.
- **New Project…** creates a folder with an optional `.venv`, a `main.py` welcome script and `git init`.
  **Environment tool** chooses how the `.venv` is made: Automatic (`uv venv` when uv is installed, otherwise
  `python -m venv`), venv, uv, virtualenv or conda / mamba. Tools that are not installed are greyed out; the choice
  is remembered and also used by **Create .venv**. A conda environment gets the base interpreter's Python version.
- **Get from VCS…** clones a Git repository and opens it.
- **Customize** sets the colour theme, font size, interface language and keymap before you start.

Later, use **File › Open Folder…**, **File › Recent Projects…** or **File › New › New Project…**. Opening a file
also opens its project: the nearest folder above it with `.git`, `pyproject.toml`, `setup.py`, `setup.cfg`,
`.venv`, `.idea` or `requirements.txt`. With no argument the editor restores the last session, including open
tabs, carets, scroll positions and folds.

Each project can open in this window or a new one. Switch between project windows with `Ctrl+Alt+]` and
`Ctrl+Alt+[`.

## Choose the Python interpreter

Open **Settings › Python Interpreter** (`Ctrl+Alt+S`).

- Pick the interpreter for this project. A `.venv` in the project is found automatically.
- **Create .venv** makes a virtual environment for the project.
- **Download Python…** installs Python for your user when none is found (uv, winget or the python.org installer
  checked against a pinned SHA-256; no admin rights needed).
- The package list installs, upgrades and removes packages with pip or uv. **Package manager** chooses Automatic
  (pip when the environment has it, else uv), pip or uv; the choice also applies to packages the editor offers
  to install, such as debugpy and rope.

The interpreter is used for running, debugging, tests, the Python Console, notebooks and the language server's
analysis. The terminal activates the project's venv automatically.

## The window

| Part | What it does | Keys |
| --- | --- | --- |
| Activity bar (left) | Project, Find, Commit, Problems and Terminal buttons | |
| Project tree | Files, new / rename / delete (to the Recycle Bin), open in terminal or Explorer | `Alt+1` |
| Editor tabs | One tab per file; split with **View › Split Right / Split Down** | `Ctrl+Tab` switches |
| Main toolbar (top left) | The project widget (recent projects, open, close) and the branch widget (incoming and outgoing commits, branch actions) | |
| Run toolbar (top right) | Choose a run configuration, then Run, Debug, Run with Coverage, Stop | `Shift+F10`, `Shift+F9` |
| Bottom tools | Run, Debug, Find, Problems, Terminal, Services and more | `Alt+4`, `Alt+5`, `Alt+3`, `Alt+6`, `Alt+F12`, `Alt+8` |
| Status bar | Problems count, caret position, indentation, line separator, encoding, language, memory; the bell at the end shows unread notifications | Click an item to change it |

Hide every tool window with `Ctrl+Shift+F12` for a distraction-free editor, and bring the layout back with
`Shift+F12`. `F12` returns to the last tool window and `Esc` goes back to the editor.

## Learn interactively

**Help › Learn IDE Features** opens five short lessons: navigation, editing, code assistance, refactoring, and
run and debug. A step moves on only when you perform its action, by key, menu or Find Action, so the lessons
work with your own keymap and in any interface language.

## Find any command

Press `Ctrl+Shift+A` (Find Action) and type part of a command's name, or double-tap `Shift` for Search
Everywhere, which also finds files, classes and symbols. Every menu command in this guide can be reached this way.
