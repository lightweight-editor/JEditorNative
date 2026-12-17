# Color schemes and themes

JEditor Native separates the **UI theme** (window, panels, lists) from the **editor color scheme**
(editing area, gutter, syntax), as PyCharm does. Both are under *View › Appearance* and on the
*Appearance* page of the Settings dialog, and both switch live.

## Built in

UI themes: Islands Dark (default, matches PyCharm 2025.3+), Dark, Darcula, High Contrast, Islands
Light, Light, Paper (warm light), and *Sync with OS*, which follows Windows' light/dark setting.

Editor schemes: Islands Dark, Dark, Darcula, High Contrast, Light, IntelliJ Light (values taken from
PyCharm's own bundled schemes), plus Monokai, GitHub Dark, GitHub Light and Solarized Light. *Match
Theme* uses the scheme that belongs to the UI theme.

Widget styles: Fusion (flat, follows the theme), Windows 11 and Windows Classic.

## Your own schemes

Files in `<config dir>/colors/` are loaded at start-up; *Import Color Scheme…* copies a file there.
The config dir is the folder of `JEditorNative.ini` (`%APPDATA%\JEditorNative` on Windows, or
`JEDITOR_CONFIG_DIR` when set). Two formats are read:

### IntelliJ / PyCharm `.icls`

Export a scheme from PyCharm (*Settings › Editor › Color Scheme › ⚙ › Export › IntelliJ IDEA color
scheme (.icls)*) and import it. Values the file does not define come from the built-in scheme named in
its `parent_scheme` (Darcula, Default → IntelliJ Light, Islands Dark, …). These entries are read:

| JEditor | IntelliJ |
| --- | --- |
| background / text | `TEXT` BACKGROUND / FOREGROUND |
| current line, selection | `CARET_ROW_COLOR`, `SELECTION_BACKGROUND` |
| line numbers | `LINE_NUMBERS_COLOR`, `LINE_NUMBER_ON_CARET_ROW_COLOR`, `GUTTER_BACKGROUND` |
| brackets, search hits | `MATCHED_BRACE_ATTRIBUTES`, `SEARCH_RESULT_ATTRIBUTES` |
| error / warning / weak warning | `ERRORS_ATTRIBUTES`, `WARNING_ATTRIBUTES`, `WEAK_WARNING_ATTRIBUTES` (EFFECT_COLOR) |
| debugger, VCS, console | `EXECUTIONPOINT_ATTRIBUTES`, `ADDED/MODIFIED/DELETED_LINES_COLOR`, `CONSOLE_BACKGROUND_KEY` |
| syntax | `PY.*` first, then `DEFAULT_*` (keyword, string, number, comment, function, class, decorator, builtin, self, …) |

### JSON

```json
{
  "name": "My Scheme",
  "parent": "islands-dark",
  "colors": { "editorBackground": "#1b1c1f", "currentLine": "#232428" },
  "tokens": {
    "keyword": "#cf8e6d",
    "comment": { "foreground": "#7a7e85", "italic": true },
    "function": { "foreground": "#56a8f5", "bold": true }
  }
}
```

`parent` is a built-in id or name; anything not listed comes from it. `dark` may be given; otherwise
it is worked out from the background.

Color names: `editorBackground`, `editorForeground`, `currentLine`, `selection`, `lineNumber`,
`lineNumberCurrent`, `gutterBackground`, `matchingBracket`, `searchHit`, `errorUnderline`,
`warningUnderline`, `infoUnderline`, `breakpoint`, `executionLine`, `vcsAdded`, `vcsModified`,
`vcsDeleted`, `consoleBackground`.

Token names: `keyword`, `string`, `escape`, `comment`, `number`, `function`, `function.builtin`,
`decorator`, `constant`, `constant.builtin`, `type`, `property`, `operator`, `variable.builtin`,
`variable`, `punctuation`. A token is a color string or an object with `foreground`, `background`,
`bold` and `italic`.

## For plugins

`ThemeManager::registerColorSchemeFile(path)` adds a `.icls` or `.json` file without copying it; the
scheme's id is `file:<file name without extension>`.

## Scaling and fonts

- *UI scale* (Automatic, 100 %–200 %) is applied through `QT_SCALE_FACTOR` at the next start;
  Automatic leaves it to Qt's per-monitor DPI handling. A `QT_SCALE_FACTOR` set in the environment
  always wins.
- UI font and editor font (family and size) apply at once.
- `Ctrl`+mouse wheel, *Zoom In* (`Ctrl+Shift+.`), *Zoom Out* (`Ctrl+Shift+,`) and *Reset Zoom*
  (`Ctrl+0`) change the font of every editor, the terminal and the debug console for this session.
