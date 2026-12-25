---
title: Navigation and search
nav_order: 6
---

# Navigation and search

![Search Everywhere](assets/images/search-en.png)

## Go to a name

Press `Shift` twice for **Search Everywhere**. It finds files, classes, symbols, commands, running agents and
worktrees at once, and marks the letters that matched. You can leave letters out: `gtf` finds *Go to File*.

| To find | Press |
| --- | --- |
| Anything | `Shift` twice |
| A file | `Ctrl+Shift+N` |
| A class | `Ctrl+N` |
| A function, method or variable | `Ctrl+Alt+Shift+N` |
| A command | `Ctrl+Shift+A` |
| A line | `Ctrl+G` |
| Something in the current file | `Ctrl+F12` |
| A recent file / a recent place | `Ctrl+E` / `Ctrl+Shift+E` |

Add a position to a file name to land on it: `src/main.py:12:3`. `Enter` opens the result and `Shift+Enter` opens it in a
split on the right.

## Follow the code

| To go to | Press |
| --- | --- |
| The declaration | `Ctrl+B`, or `Ctrl`+click |
| The implementation / the type | `Ctrl+Alt+B` / `Ctrl+Shift+B` |
| The method this one overrides | `Ctrl+U` |
| The test, or the code it tests | **Navigate › Go To › Go to Test** |
| The next / previous method | `Alt+Down` / `Alt+Up` |
| The next / previous error | `F2` / `Shift+F2` |
| Where you were / forward again | `Ctrl+Alt+Left` / `Ctrl+Alt+Right` |
| The last place you edited | `Ctrl+Shift+Backspace` |
| The C or C++ header, or its source | `F10` |

`Alt+F1` shows the current file in the project tree, the commit window or another tool.

## Find usages

| To | Press |
| --- | --- |
| List all usages | `Alt+F7` |
| Show them in a popup | `Ctrl+Alt+F7` |
| Highlight them in this file | `Ctrl+Shift+F7` |
| See who calls a function | `Ctrl+Alt+H` |
| See the class hierarchy / the method hierarchy | `Ctrl+H` / `Ctrl+Shift+H` |

The **Usages** window groups the results by folder, file and kind, and can hide reads, writes or imports.

## Find and replace

| To | Press |
| --- | --- |
| Find / replace in this file | `Ctrl+F` / `Ctrl+R` |
| Next / previous match | `F3` / `Shift+F3` |
| Next occurrence of the word at the caret | `Ctrl+F3` |
| Find / replace in all files | `Ctrl+Shift+F` / `Ctrl+Shift+R` |
| Next / previous result in the **Find** window | `Ctrl+Alt+Down` / `Ctrl+Alt+Up` |

In the find bar, the icons choose **Match case**, **Words**, **Regex** and **In selection**. `Alt+Down` shows earlier
searches.

For all files, also choose where to look (the project, a directory, the open files, only sources or only tests) and which
files count, for example `*.py, !test_*`. Replacing shows every match first. Files that changed in the meantime are
skipped, and cancelling keeps what was already replaced.

### Search by structure

**Edit › Find › Search Structurally…** finds Python code by its shape rather than its text. The template `$x$ == None`
matches any comparison with `None`; **Edit › Find › Replace Structurally…** can turn each into `$x$ is None`. You can
restrict a variable with a regular expression or a count, preview the result, and save your own templates.

## See the shape of the code

- **Structure** (`Alt+7`) lists the classes, functions and fields of the current file and follows the caret.
- **View › Tool Windows › TODO** collects `TODO` and `FIXME` comments. **Patterns…** changes the words it looks for.
- **View › Tool Windows › Endpoints** lists the routes of Flask, FastAPI and Django projects with their full URL, following
  `include()`, `include_router`, `register_blueprint` and `mount` across files. `…` marks a prefix that is only known when
  the program runs.
- **Tools › Show Diagram** (`Ctrl+Alt+Shift+U`) draws the classes of a file or folder, or the imports between modules.

## Compare files and folders

**File › Compare › Compare Files…** and **File › Compare › Compare Folders…** show the differences side by side. A folder
comparison can copy files in either direction after you confirm; it never deletes any.
**View › Active Editor › Compare with Clipboard** compares the selection, or the whole file, with what you copied.
