---
title: Editing
nav_order: 5
---

# Editing

The keys are PyCharm's defaults for Windows, with one exception: `Ctrl+Y` redoes instead of deleting the line. You can
change every key in **Settings › Keymap**.

## Everyday keys

| To | Press |
| --- | --- |
| Comment lines / comment a block | `Ctrl+/` / `Ctrl+Shift+/` |
| Duplicate the line or selection | `Ctrl+D` |
| Move a line up / down | `Alt+Shift+Up` / `Alt+Shift+Down` |
| Move a whole statement up / down | `Ctrl+Shift+Up` / `Ctrl+Shift+Down` |
| Start a new line below / above | `Shift+Enter` / `Ctrl+Alt+Enter` |
| Finish the statement: add the missing brackets and colon | `Ctrl+Shift+Enter` |
| Select more / less, one syntax level at a time | `Ctrl+W` / `Ctrl+Shift+W` |
| Reformat the code / fix the indentation only | `Ctrl+Alt+L` / `Ctrl+Alt+I` |
| Change case / join lines | `Ctrl+Shift+U` / `Ctrl+Shift+J` |
| Jump to the matching bracket | `Ctrl+Shift+M` |
| Complete a word from the text nearby | `Alt+/` |
| Paste something copied earlier / paste without formatting | `Ctrl+Shift+V` / `Ctrl+Alt+Shift+V` |
| Undo / redo | `Ctrl+Z` / `Ctrl+Shift+Z` or `Ctrl+Y` |

## Several carets

| To | Press |
| --- | --- |
| Add the next occurrence of the selection | `Alt+J` |
| Drop the last one again | `Alt+Shift+J` |
| Select every occurrence | `Ctrl+Alt+Shift+J` |
| Add a caret anywhere | `Alt+Shift`+click |
| Select a column | `Alt`+drag, or `Alt+Shift+Insert` to switch column mode |
| Put a caret at the end of every selected line | `Alt+Shift+G` |

## Templates

**Live templates.** Type an abbreviation and press `Tab`, or press `Ctrl+J` to choose from a list. `Tab` moves through the
fields. To add your own, write them in `snippets.json` in the [settings folder](settings-file.md#where-it-is); the format
is described under [Plugin format](plugins.md#live-templates).

**Surround and unwrap.** **Code › Surround With…** (`Ctrl+Alt+T`) puts the selection inside an `if`, `try`, `for` and so on.
**Code › Unwrap/Remove…** (`Ctrl+Shift+Delete`) takes it out again.

**Postfix templates.** In Python, type an expression, then one of these endings, and press `Tab`:

`.if` `.ifn` `.ifnn` `.not` `.par` `.for` `.while` `.return` `.print` `.len` `.isinstance` `.main`

`.ifn` means *is None* and `.ifnn` means *is not None*.

**Emmet.** In HTML and CSS, type an abbreviation such as `ul>li.item*2` on its own line and press `Tab`.

## Folding

| To | Press |
| --- | --- |
| Collapse / expand | `Ctrl+-` / `Ctrl+=` |
| Collapse everything / expand everything | `Ctrl+Shift+-` / `Ctrl+Shift+=` |
| Fold the selection | `Ctrl+.` |
| Expand to level 1 to 5 | `Ctrl+*`, then the number |
| Wrap the selection in a named region, or jump to one | `Ctrl+Alt+.` |

Comments of the form `# region Name` and `# endregion` mark a region that folds.

## Text tools

**Edit › Text** works on the selection, or on the whole file when nothing is selected:

- sort lines, also in natural order (`file2` before `file10`), and reverse them;
- remove duplicate or blank lines, and trim trailing whitespace;
- align lines by a delimiter, and switch between tabs and spaces;
- change the naming style: `snake_case`, `camelCase`, `PascalCase`, `kebab-case`, `UPPER_SNAKE_CASE`;
- encode and decode Base64, URL, HTML and JSON text;
- convert numbers between bases, and count lines, words and characters.

## Bookmarks

| To | Press |
| --- | --- |
| Set or remove a bookmark | `F11` |
| Set a bookmark with a digit or letter | `Ctrl+F11` |
| Jump to bookmark 0 to 9 | `Ctrl+0` … `Ctrl+9` |
| Choose from the list | `Shift+F11` |
| Open the **Bookmarks** window | `Alt+2` |

## Get old text back

- **Local History** keeps earlier versions of every file you save, whether or not you use Git. Open it with
  **Git › Current File › Show Local History…** to compare and restore.
- **View › Recent Changes** (`Alt+Shift+C`) lists the latest changes in the whole project, newest first, with a preview.

## Scratch files and macros

- A **scratch file** (`Ctrl+Alt+Shift+Insert`) is a throw-away file in any language, kept outside your project.
  **Tools › Scratch Files…** lists them.
- **Edit › Macros › Start Macro Recording** records what you type; **Edit › Macros › Play Back Last Macro** repeats it.

## What the editor shows

Turn these on and off in **View › Editor Appearance**:

| Item | What it shows |
| --- | --- |
| **Breadcrumbs** | Where the caret is: class, method, block |
| **Sticky Lines** | The enclosing class and function stay at the top while you scroll |
| **Inlay Hints** | Types and parameter names inside the code |
| **Minimap** | The whole file as thin bars, with Git changes, matches and problems. Off by default. |
| **Show Indent Guides**, **Show Whitespaces**, **Show Method Separators** | Lines and marks for layout |
| **Check Spelling** | Common English misspellings; `Ctrl+;` jumps to the next one |

**View › Active Editor › Soft-Wrap** wraps long lines in the current file. Zoom the editor with `Alt+Shift+.` and
`Alt+Shift+,`.

Markdown files have a live preview: `Ctrl+Alt+Q` switches between text, both and preview.

## Files and encodings

- A file keeps its encoding, byte order mark and line separators when you save it. Change them in the status bar.
  UTF-8, UTF-16, Big5, GB18030, GBK, Shift_JIS, EUC-KR and more are supported.
- Files save when you switch to another program. A file changed by another program reloads; if you have unsaved
  changes, the editor asks first.
- `.editorconfig` files are honoured.
- Files of 128 KiB or more load in the background. Up to 1 MiB they have the same language features as smaller files, except
  spelling and languages inside strings. Above that they open as plain text. Very large files, and files with extremely
  long lines, open read-only in pages. The limit is 50 MiB.

## Images, audio and video

- **Images** open in a tab: PNG, JPEG, GIF, WebP, TIFF, SVG and more. Zoom with `Ctrl`+mouse wheel. An SVG file has an
  **Edit as Text** button.
- **Audio and video** open in a small player window. The player is a separate program, so it uses no memory until you
  open the first file. [Not every system has it](install.md#what-differs-between-systems).
