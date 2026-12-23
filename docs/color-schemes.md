# Colour schemes and themes

A **theme** colours the window, panels and lists. A **colour scheme** colours the editor: background, gutter and syntax. Choose
both in **Settings › Appearance**, or from the popup of ``Ctrl+` ``. They change at once.

## Built in

| | |
| --- | --- |
| Themes | Feather (the default), Feather Light, Islands Dark, Dark, Darcula, High Contrast, Islands Light, Light, Paper. **Sync with OS** follows the system's light or dark mode. |
| Colour schemes | PyCharm's Islands Dark, Dark, Darcula, High Contrast, Light and IntelliJ Light; Monokai, GitHub Dark, GitHub Light and Solarized Light. **Match Theme** uses the scheme that belongs to the theme. |
| Widget styles | Fusion, which follows the theme, and the styles of your system |

## Your own schemes

Put files into the `colors` folder of the [settings folder](settings-file.md#where-it-is), or choose **Import…** in
**Settings › Appearance**, which copies a file there. Two formats work.

### IntelliJ / PyCharm `.icls`

Export a scheme in PyCharm (Settings › Editor › Color Scheme, the gear, Export, IntelliJ IDEA color scheme) and import the
file. Values that it does not define come from the scheme named in its `parent_scheme`. These entries are used:

| Here | In the file |
| --- | --- |
| Background and text | `TEXT` BACKGROUND and FOREGROUND |
| Current line, selection | `CARET_ROW_COLOR`, `SELECTION_BACKGROUND` |
| Line numbers | `LINE_NUMBERS_COLOR`, `LINE_NUMBER_ON_CARET_ROW_COLOR`, `GUTTER_BACKGROUND` |
| Brackets, search matches | `MATCHED_BRACE_ATTRIBUTES`, `SEARCH_RESULT_ATTRIBUTES` |
| Errors, warnings, weak warnings | `ERRORS_ATTRIBUTES`, `WARNING_ATTRIBUTES`, `WEAK_WARNING_ATTRIBUTES` (EFFECT_COLOR) |
| Debugger, Git, console | `EXECUTIONPOINT_ATTRIBUTES`, `ADDED/MODIFIED/DELETED_LINES_COLOR`, `CONSOLE_BACKGROUND_KEY` |
| Syntax | `PY.*` first, then `DEFAULT_*` |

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

`parent` is the id or name of a built-in scheme; anything you leave out comes from it. `dark` can be `true` or `false`;
otherwise the background decides.

| Section | Names |
| --- | --- |
| `colors` | `editorBackground`, `editorForeground`, `currentLine`, `selection`, `lineNumber`, `lineNumberCurrent`, `gutterBackground`, `matchingBracket`, `searchHit`, `errorUnderline`, `warningUnderline`, `infoUnderline`, `breakpoint`, `executionLine`, `vcsAdded`, `vcsModified`, `vcsDeleted`, `consoleBackground` |
| `tokens` | `keyword`, `string`, `escape`, `comment`, `number`, `function`, `function.builtin`, `decorator`, `constant`, `constant.builtin`, `type`, `property`, `operator`, `variable.builtin`, `variable`, `punctuation`, `parameter` |

A token is a colour, or an object with `foreground`, `background`, `bold` and `italic`.

## Themes

Your own themes for the window come from plugins; see
[Colour schemes and themes](plugins.md#colour-schemes-and-themes) in the plugin format.

## Size

- **UI scale:** in **Settings › Appearance** (automatic, or 100 % to 200 %) applies at the next start. An environment variable
  `QT_SCALE_FACTOR` takes precedence.
- `Alt+Shift+=`, `Alt+Shift+-` and `Alt+Shift+0` change the size of the whole interface at once.
- `Alt+Shift+.`, `Alt+Shift+,` and `Ctrl`+mouse wheel change the font size of the editors, the terminal and the debug
  console until you close the editor.
