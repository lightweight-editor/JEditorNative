---
title: Editing
nav_order: 4
---

# Editing

Shortcuts follow PyCharm's default Windows keymap. `Ctrl+Y` redoes, as in "Windows Proper Redo"; every shortcut
can be changed in **Settings › Keymap**.

## Everyday keys

| Action | Keys |
| --- | --- |
| Comment / uncomment lines | `Ctrl+/` (block comment `Ctrl+Shift+/`) |
| Duplicate line or selection | `Ctrl+D` |
| Move line up / down | `Alt+Shift+Up` / `Alt+Shift+Down` |
| Move statement up / down | `Ctrl+Shift+Up` / `Ctrl+Shift+Down` |
| Start a new line below / above | `Shift+Enter` / `Ctrl+Alt+Enter` |
| Complete the current statement | `Ctrl+Shift+Enter` |
| Extend / shrink selection | `Ctrl+W` / `Ctrl+Shift+W` |
| Reformat code | `Ctrl+Alt+L` |
| Auto-indent lines | `Ctrl+Alt+I` |
| Toggle case / join lines | `Ctrl+Shift+U` / `Ctrl+Shift+J` |
| Matching brace | `Ctrl+Shift+M` |
| Cyclic expand word | `Alt+/` |
| Paste from history / as plain text | `Ctrl+Shift+V` / `Ctrl+Alt+Shift+V` |
| Undo / redo | `Ctrl+Z` / `Ctrl+Shift+Z` or `Ctrl+Y` |

## Multiple carets and columns

- `Alt+J` adds the next occurrence of the selection, `Alt+Shift+J` removes the last one, and
  `Ctrl+Alt+Shift+J` selects every occurrence.
- `Alt+Shift`+click adds a caret; `Alt`+drag makes a column selection.
- `Alt+Shift+Insert` toggles column selection mode, and `Alt+Shift+G` puts a caret at the end of each selected line.

## Templates and snippets

- **Live templates**: type an abbreviation and press `Tab`, or press `Ctrl+J` to pick one. Placeholders move with `Tab`.
  **Code › Surround With…** (`Ctrl+Alt+T`) wraps the selection, and **Unwrap/Remove…** (`Ctrl+Shift+Delete`) undoes it.
- **Postfix templates** in Python: type an expression, then `.if`, `.ifn` (is None), `.ifnn` (is not None), `.not`,
  `.par`, `.for`, `.while`, `.return`, `.print`, `.len`, `.isinstance` or `.main`, and press `Tab`.
- **Emmet** in HTML and CSS: type `ul>li.item*2` on its own line and press `Tab`.
- Edit templates in **Settings › Code Style and Templates**.

## Folding

Folds come from the syntax tree, the language server, indentation and `# region` / `# endregion` comments.

| Action | Keys |
| --- | --- |
| Collapse / expand | `Ctrl+-` / `Ctrl+=` |
| Collapse all / expand all | `Ctrl+Shift+-` / `Ctrl+Shift+=` |
| Fold the selection | `Ctrl+.` |
| Surround with a custom region | `Ctrl+Alt+.` |
| Expand to level 1–5 | `Ctrl+*` then the number |

## Text tools

**Edit › Text** changes the selection or the whole file: sort, sort naturally (`file2` before `file10`), reverse, remove duplicate or blank lines, trim
trailing whitespace, convert indentation, align by a delimiter, change naming style (snake_case, camelCase,
PascalCase, kebab-case, UPPER_SNAKE_CASE), Base64, URL, HTML and JSON escaping, number bases and statistics.

## Files and encodings

- Files keep their encoding, byte order mark and line separators. Change them from the status bar; Big5, GBK,
  GB18030, Shift_JIS and UTF-16 are supported. Saving is atomic.
- Edits save automatically when the window loses focus. Files changed by other programs reload; if you have
  unsaved changes you are asked first.
- Files of 128 KiB or more open in a plain-text mode that loads in the background; very large or very long-line
  files open read-only in pages. The limit is 50 MiB.
- `.editorconfig` settings for indentation, line separators, charset, whitespace and final newline are honoured.

## Safety nets

- **Local History** (**Git › Current File › Show Local History…** or the project tree's context menu) keeps earlier versions of
  every saved file, independent of Git, and can diff or restore them. **View › Recent Changes** (`Alt+Shift+C`) lists
  the latest changes across the project, grouped by time, with a diff preview and Revert.
- **Scratch files** (`Ctrl+Alt+Shift+Insert`) are throw-away files in any language, kept outside your project.
  **Tools › Scratch Files…** lists them.
- **Macros**: **Edit › Start Macro Recording**, then **Play Back Last Macro**.

## Images, audio and video

- **Images** (PNG, JPEG, GIF, BMP, ICO, WebP, TIFF, TGA, ICNS, SVG and more) open in a viewer tab. Zoom with the
  toolbar or `Ctrl`+mouse wheel, **Fit** the window or show it at **1:1**. Animated GIFs play. Very large images are
  reduced to 4096 pixels per side while loading, which keeps memory low; the info line says so. SVG files have an
  **Edit as Text** button that opens the code.
- **Audio and video** (MP3, WAV, FLAC, OGG, M4A, AAC, MP4, MOV, MKV, WebM, AVI…) open in a small player window with
  play/pause, a position bar, time, volume and mute. The player is a separate program that starts with the first
  media file, so the editor itself never loads the media libraries.

## Editor tabs

- Right-click a tab and choose **Pin Tab**: pinned tabs stay at the left, come back with the project, and are left
  open by the tab limit, **Close Other Tabs** and **Close All but Pinned**.
- **View › Editor Tabs › Reopen Closed Tab** brings back the last closed file at its caret (up to 20 are remembered).
- **Compare with Clipboard** (editor or tab right-click menu, or **View › Active Editor**) shows the clipboard
  against the selection, or the whole file when nothing is selected.

## Bookmarks

| Action | Keys |
| --- | --- |
| Toggle a bookmark | `F11` |
| Bookmark with a digit or letter | `Ctrl+F11` |
| Jump to numbered bookmark | `Ctrl+0` … `Ctrl+9` |
| Show bookmarks | `Shift+F11` |
| Bookmarks tool window | `Alt+2` |

## Looks and layout

- **View › Split Right / Split Down** shows a file twice; `Shift+Enter` in Go to File opens a file on the right.
- Breadcrumbs, sticky lines (the enclosing class and function stay at the top), inlay hints, indent guides,
  whitespace, method separators and soft-wrap are all under **View**.
- **View › Minimap** (off by default) draws the whole file as thin bars beside the text, with the visible part, Git
  changes, search hits and problems marked; click or drag on it to scroll there.
- Zoom the editor with `Alt+Shift+.` / `Alt+Shift+,` and the whole IDE with `Alt+Shift+=` / `Alt+Shift+-`
  (`Alt+Shift+0` resets it).
- **View › Check Spelling** marks common English misspellings, and `Ctrl+;` jumps to the next one.
- Markdown files show a live preview; `Ctrl+Alt+Q` switches between editor, split and preview.
