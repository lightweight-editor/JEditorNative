---
title: Code intelligence and refactoring
nav_order: 7
---

# Code intelligence and refactoring

Completion, documentation, navigation and live errors come from a **language server**, a separate program that starts
when you open the first file of its language. The status bar names it.

| Language | Server |
| --- | --- |
| Python | **ty**, included in the packages. A build from source uses basedpyright, pyright, pylsp or jedi-language-server from the project's `.venv` or `PATH`. |
| JSON, Markdown | Included |
| Others | Install the language's plugin from **Settings › Plugins** and the program it names |

To use another server, enter its command in **Settings › Languages**. **Run › Restart Language Servers** restarts them all.

ty, basedpyright and pyright look for installed packages in the interpreter chosen in **Settings › Python Interpreter**, unless
the project's own configuration names another environment. pylsp and jedi-language-server use the environment they run in.

## While you type

![The completion list](assets/images/completion-en.png)

| To see | Press |
| --- | --- |
| Suggestions | They appear by themselves, or `Ctrl+Space` |
| Only suggestions of the expected type | `Ctrl+Shift+Space` |
| The parameters of the call | `Ctrl+P` |
| Documentation / online documentation | `Ctrl+Q` / `Shift+F1` |
| The definition, without leaving the file | `Ctrl+Shift+I` |
| The type of an expression | `Ctrl+Shift+P` |
| What is wrong here | `Ctrl+F1` |
| Which class and function you are in | `Alt+Q` |

Names are coloured by what the language server knows about them: a parameter, a class, a constant. Turn this off in
**Settings › Editor**.

A Python suggestion that is not imported yet shows its module beside the name. Choosing it also adds the import; one
`Ctrl+Z` removes both.

**View › Editor Appearance** also offers **Code Vision: Python Usages**, a usage count above each definition, and
**Language Injection**, which highlights SQL, JSON and regular expressions inside Python strings.

## Fix and improve: Alt+Enter

Press `Alt+Enter` on an underlined problem, or anywhere in Python code, to see what can be done there:

- fixes from the language server and Ruff, such as importing a missing name;
- add type annotations to a function (check the `object` placeholders it leaves), or a docstring;
- add or remove an import alias, or switch between `import x` and `from x import …`;
- turn quotes, `+` or `str.format()` into an f-string;
- invert or merge `if` statements, or turn a comprehension into a loop;
- turn a lambda into a function, or a method into a property.

## Find problems

- Problems are underlined as you type. **Problems** (`Alt+6`) lists them; `F2` jumps to the next one.
- **Code › Analyze Code › Inspect Code…** (`Alt+Shift+I`) checks the whole project or a folder.
- **Code › Analyze Code › Run Inspection…** (`Ctrl+Alt+Shift+I`) runs one check that you choose by name.
- **Code › Analyze Code › Configure Current File Analysis…** (`Ctrl+Alt+Shift+H`) chooses the checks for this file.
- **Code › Build Project** (`Ctrl+F9`) looks for syntax errors in every Python file without running anything.

Problems stay correct when another program changes a file, such as a terminal, Git or an AI agent: the editor notices, also for
files that are not open, and tells the language server.

When you open `requirements.txt` or `pyproject.toml`, the editor compares it with the installed packages and offers to
install what is missing. **Tools › Python › Sync Python Requirements…** does the reverse and writes the packages your
code imports into a requirements file.

[Python inspections](pycharm-inspections.md) lists all the checks.

## Format

- **Code › Reformat Code** (`Ctrl+Alt+L`) formats the file or the selection. Choose the formatter for each language in
  **Settings › Languages**; for Python: the language server, ruff, black, autopep8 or yapf.
- **Code › Optimize Imports** (`Ctrl+Alt+O`) sorts the imports and removes unused ones.
- To format on every `Ctrl+S`, turn on **Reformat code when saving with Ctrl+S or Save All** in
  **Settings › Code Style and Templates**. If the formatter fails, the file is saved unformatted.

## Refactor

Every refactoring shows the files it will change before it changes them.

| To | Press |
| --- | --- |
| Rename everywhere | `Shift+F6` |
| Change a function's parameters | `Ctrl+F6` |
| Move to another file | `F6` |
| Delete only if nothing uses it | `Alt+Delete` |
| Turn the selection into a function | `Ctrl+Alt+M` |
| Give an expression a name: variable, constant, field, parameter | `Ctrl+Alt+V`, `Ctrl+Alt+C`, `Ctrl+Alt+F`, `Ctrl+Alt+P` |
| Put a name's value back in place | `Ctrl+Alt+N` |
| Change a type annotation wherever it is used | `Ctrl+Shift+F6` |

The **Refactor** menu also moves methods to a parent or child class and turns a method into a function. Rename uses the
language server; most of the others use **rope**, which the editor offers to install.

## Write code for me

Inside a class, **Code › Generate › Override Methods…** (`Ctrl+O`) writes stubs for methods of its parent classes, and
**Code › Generate › Implement Methods…** (`Ctrl+I`) for the abstract ones. `Alt+Insert` offers both at the caret.
