---
title: Navigation and search
nav_order: 5
---

# Navigation and search

## Jump anywhere

| Action | Keys |
| --- | --- |
| Search Everywhere (files, classes, symbols, actions) | Double `Shift` |
| Go to file | `Ctrl+Shift+N` |
| Go to class | `Ctrl+N` |
| Go to symbol | `Ctrl+Alt+Shift+N` |
| Find action | `Ctrl+Shift+A` |
| Go to line | `Ctrl+G` |
| Recent files / recent locations | `Ctrl+E` / `Ctrl+Shift+E` |
| Switcher between tabs and tool windows | `Ctrl+Tab` (hold `Ctrl`) |
| File structure popup | `Ctrl+F12` |
| Navigation bar | `Alt+Home` |
| Select the current file in a tool window | `Alt+F1` |

In Go to File you can add a position: type `src/main.py:12:3` and press `Enter` to jump there, or `Shift+Enter` to
open it in the right-hand split.

## Follow the code

| Action | Keys |
| --- | --- |
| Go to declaration | `Ctrl+B` or `Ctrl`+click |
| Go to implementation(s) | `Ctrl+Alt+B` |
| Go to type declaration | `Ctrl+Shift+B` |
| Go to super method | `Ctrl+U` |
| Go to test / tested code | **Navigate › Go To › Go to Test** |
| Related symbol | `Ctrl+Alt+Home` |
| Find usages | `Alt+F7` (usages popup `Ctrl+Alt+F7`, in file `Ctrl+F7`) |
| Highlight usages in file | `Ctrl+Shift+F7` |
| Call hierarchy / type hierarchy / method hierarchy | `Ctrl+Alt+H` / `Ctrl+H` / `Ctrl+Shift+H` |
| Next / previous method | `Alt+Down` / `Alt+Up` |
| Next / previous error | `F2` / `Shift+F2` |
| Back / forward | `Ctrl+Alt+Left` / `Ctrl+Alt+Right` |
| Last edit location | `Ctrl+Shift+Backspace` |
| Switch C/C++ header and source | `F10` |

The **Usages** window groups results by directory, file and usage type, and filters read access, write access and
imports. Previews include unsaved edits.

## Tool windows for structure

- **Structure** (`Alt+7`) shows the current file's classes, functions and fields, follows the caret and updates
  in the background as you type.
- **View › Tool Windows › Endpoints** lists Flask and FastAPI routes and Django `path` entries; double-click opens the handler.
- **Tools › Show Diagram** (`Ctrl+Alt+Shift+U`) draws a UML class diagram of the current file or folder, or a
  module import diagram. Zoom and Save as PNG are on its toolbar.
- **View › Tool Windows › TODO** collects `TODO` and `FIXME` comments in the project. **Patterns…** in its toolbar sets your own
  words (one per line, optionally case sensitive).

## Find and replace

| Action | Keys |
| --- | --- |
| Find / replace in the file | `Ctrl+F` / `Ctrl+R` |
| Next / previous match | `F3` / `Shift+F3` |
| Next occurrence of the word at the caret | `Ctrl+F3` |
| Find in files / replace in files | `Ctrl+Shift+F` / `Ctrl+Shift+R` |
| Next / previous result in the Find window | `Ctrl+Alt+Down` / `Ctrl+Alt+Up` |

Find in Files runs on a worker thread. Choose a scope (Project, Directory, Open files, Sources or Tests), a file
mask such as `*.py, !test_*`, and Match case, Words or Regex. Replace in Files lists the matches before **Replace
All**; files that changed meanwhile or cannot be written are skipped, and cancelling keeps the changes already
applied. Watch or cancel any background job by clicking the task count in the status bar.

**Edit › Find › Search Structurally…** and **Replace Structurally…** find Python code by shape. Write a template such as
`$x$ == None` or `print($args$)`; give each variable a regex, a count or make it the target; choose the current file,
the selection or the project; then preview and apply the replacement (`$x$ is None`), one undo step per file. Save
your own templates beside the built-in examples.

## Compare

**File › Compare › Compare Files…** and **Compare Folders…** run in the background. Folder comparisons can copy files in
either direction after you confirm; they never delete files.
