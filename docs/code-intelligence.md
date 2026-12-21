---
title: Code intelligence and refactoring
nav_order: 6
---

# Code intelligence and refactoring

Code intelligence comes from a language server that starts when you open the first file of a language. The
status bar shows which server is running (for example `python: basedpyright-langserver + ruff`).
**Run › Restart Language Servers** restarts them all.

For Python the packaged build uses **ty**; a source build uses basedpyright, pyright, pylsp or
jedi-language-server from the project's venv or `PATH`. Other languages need a server plugin from
**Settings › Plugins**. To force a command, set it in **Settings › Languages**.

## Completion and information

| Action | Keys |
| --- | --- |
| Basic completion | `Ctrl+Space` (appears while typing) |
| Type-matching completion | `Ctrl+Shift+Space` |
| Parameter info | `Ctrl+P` |
| Quick documentation | `Ctrl+Q` |
| External documentation | `Shift+F1` |
| Quick definition | `Ctrl+Shift+I` |
| Type info | `Ctrl+Shift+P` |
| Error description | `Ctrl+F1` |
| Context info | `Alt+Q` |

Inlay hints, Code Vision usage counts and language injection (highlighting SQL, JSON or regular expressions inside
Python strings) are optional, under **View**. Editing an injected fragment in its own window offers every language
the editor can highlight, with SQL, JSON and regular expressions first.

## Quick fixes and intentions

Press `Alt+Enter` on a highlighted problem or anywhere in Python code. The menu combines the server's quick
fixes, Ruff fixes and the editor's Python intentions, for example:

- **Annotate function signature** (review the `object` placeholders it inserts), insert a docstring stub,
  convert a type comment to an annotation;
- add or remove an import alias, updating the references in this file; switch between `import x` and
  `from x import ...`, or between absolute and relative imports;
- convert quotes, `+` concatenation or `str.format()` to an f-string; convert a lambda to a function or a method
  to a property;
- invert an `if`, merge nested `if`s or split one, apply De Morgan's law, turn a conditional expression into an
  `if` statement or a comprehension into a loop;
- server and Ruff fixes such as importing a missing name or removing an unused import.

## Inspections

- Problems appear live as you type; **Problems** (`Alt+6`) lists them for the file and the project.
- **Code › Analyze Code › Inspect Code…** (`Alt+Shift+I`) checks the project or a folder in the background.
- **Code › Analyze Code › Run Inspection…** (`Ctrl+Alt+Shift+I`) runs a single named inspection.
- **Code › Analyze Code › Configure Current File Analysis…** (`Ctrl+Alt+Shift+H`) chooses the checks for the current file.
- Opening `requirements.txt` or `pyproject.toml` checks the listed packages against the project interpreter: a banner
  offers **Install requirements** or **Ignore requirements**, and unsatisfied lines are underlined. **Tools › Python ›
  Sync Python Requirements…** writes the packages your code imports into a requirements file.
- **Code › Build Project** (`Ctrl+F9`) compiles every Python file to catch syntax errors without running anything.

See [Python inspections](pycharm-inspections.md) for how the checks map to PyCharm's.

## Formatting and imports

- **Code › Reformat Code** (`Ctrl+Alt+L`) uses the language server, a Python formatter or the built-in JSON formatter.
  For Python, **Settings › Languages › Formatter** chooses ruff, black, autopep8 or yapf (from the project's `.venv`
  first, then `PATH`).
  **Reformat File…** (`Ctrl+Alt+Shift+L`) chooses options.
- **Reformat code when saving with Ctrl+S or Save All** (Settings › Editor › Code Style and Templates › On Save) runs that same formatter before
  `Ctrl+S` and **Save All** write the file. Saving never waits more than 35 seconds for it, and a file is still saved
  when the formatter fails. Plugin formatters are not run on save; automatic saves do not reformat.
- **Code › Optimize Imports** (`Ctrl+Alt+O`) sorts imports and removes unused ones.
- **Code › Generate › Generate…** (`Alt+Insert`), **Override Methods…** (`Ctrl+O`) and **Implement Methods…** (`Ctrl+I`)
  write method stubs.

## Refactoring

| Refactoring | Keys |
| --- | --- |
| Rename (across files) | `Shift+F6` |
| Change Signature | `Ctrl+F6` |
| Type Migration | `Ctrl+Shift+F6` |
| Move | `F6` |
| Safe Delete | `Alt+Delete` |
| Extract Method | `Ctrl+Alt+M` |
| Introduce Variable / Constant / Field / Parameter | `Ctrl+Alt+V` / `C` / `F` / `P` |
| Inline | `Ctrl+Alt+N` |
| Pull Members Up / Push Members Down / Make Function from Method | **Refactor** menu |

Rename uses the language server. Most other Python refactorings use **rope** in the project's interpreter; the
editor offers to install it. Every refactoring shows a preview of the files it will change, and applying it checks
again that those files have not changed in the meantime.
