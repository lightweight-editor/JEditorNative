---
title: Your first project
nav_order: 3
---

# Your first project

From an empty window to a debugged program in about ten minutes.

![The welcome screen](assets/images/welcome-en.png)

## 1. Open or create a project

The welcome screen appears when no project is open.

| Choose | To |
| --- | --- |
| **Open Project** | Open a folder. A project is just a folder; the editor writes nothing into it. |
| **New Project…** | Create a folder, optionally with a `.venv`, a `main.py` and a Git repository |
| **Get from VCS…** | Clone a Git repository and open it |

Under **Customize** you can set the theme, language and keymap before you start.

In **New Project…**, **Environment tool:** decides what creates the `.venv`: venv, uv, virtualenv or conda. Automatic
uses uv when it is installed and `python -m venv` otherwise.

Later, the same choices are in the **File** menu. Opening a single file opens its project too: the nearest folder above
it that has `.git`, `pyproject.toml`, `setup.py`, `setup.cfg`, `.venv`, `.idea` or `requirements.txt`.

## 2. Choose the Python interpreter

Open **Settings › Python Interpreter** (`Ctrl+Alt+S` opens Settings).

- A `.venv` inside the project is found automatically. Otherwise pick an interpreter from the list.
- If an installed interpreter is missing, use **…** beside the list to choose the Python executable.
  The editor waits up to six seconds each for uv and the Python launcher. It keeps the interpreters it can find.
- If an agent creates a virtual environment while Settings is open, use **Rescan Python interpreters** beside **…**.
  The list updates in the background. Your entry and selection stay in place. Choose the new interpreter yourself.
- **Create .venv** makes a virtual environment for this project.
- **Download Python…** installs Python for your user when the computer has none. No administrator rights are needed.
- The list below shows the installed packages; **Install…**, **Upgrade** and **Uninstall** change them with pip or uv.

**Check the environment before changing packages.** The Python Packages window shows the interpreter above the
search box. If you switch projects or Python versions, or the editor detects that the environment was rebuilt
in place, use **Refresh** to list the packages again. Review the package name and interpreter path in the
uninstall dialog. Pressing Enter keeps the package. An operation you already confirmed finishes in its original
environment when you switch projects.

**Check for Updates** counts available updates and unchecked packages separately. A `?` in **Latest** means the
editor could not compare versions, for example when PyPI was unreachable or did not list that package.
If a package listing times out after 30 seconds, exceeds 4 MiB or contains an invalid row, check the log
and use **Refresh** to try again. These limits apply only to listing packages.

Running, debugging, tests, the console, notebooks and code analysis all use this interpreter, and new terminal tabs
activate its virtual environment.

## 3. Write something

Create a file with **File › New › New File…**, or right-click a folder in the project tree. Type this into `main.py`:

```python
def average(numbers):
    total = 0
    for number in numbers:
        total += number
    return total / len(numbers)


if __name__ == "__main__":
    print(average([3, 4, 8]))
```

Suggestions appear as you type; `Enter` or `Tab` accepts one. `Ctrl+Q` shows the documentation of the name at the caret.
Files save automatically when you switch to another program.

## 4. Run it

Click the green arrow beside `if __name__ == "__main__":`, or press `Ctrl+Shift+F10`. The output appears in the
**Run** window at the bottom. `Shift+F10` runs the same thing again.

## 5. Debug it

1. Click in the gutter beside `total += number`. A red dot marks the breakpoint.
2. Press `Ctrl+Shift+F9`. The editor offers to install `debugpy` the first time.
3. The program pauses at the line. The values of the variables appear at the ends of the lines and in the **Debug**
   window.
4. `F8` runs one line, `F7` steps into a call and `F9` continues.

## 6. Commit it

If the project is a Git repository, press `Ctrl+K`, tick the files, write a message and choose **Commit**.

## What next

- [The window](interface.md) explains the icons on the sides, the header and the status bar.
- **Help › Learn IDE Features** has five interactive lessons. A step moves on when you perform it, with whatever keys
  you have set.
- When you start the editor without a file or folder, it reopens the last project with its tabs, carets and folds.
