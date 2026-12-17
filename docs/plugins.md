# Plugins

## 摘要（繁體中文）

外掛是一個資料夾，裡面有一個 `plugin.json`，可以為 JEditor Native 加上：

- **程式語言**：副檔名或檔名、註解符號、自動縮排規則、語言伺服器（LSP）指令，以及上色方式——正規表示式規則，或 Tree-sitter 文法 DLL。
- **介面語言**：JSON 翻譯表。
- **配色與主題**：JSON 或 IntelliJ／PyCharm 的 `.icls` 檔。
- **即時範本**（Live Templates）：輸入縮寫按 Tab 展開，支援 `$1`、`${2:預設}`、`$0` 欄位。

內建的語言（Python、Markdown、JSON、TOML、YAML、JavaScript／TypeScript、C／C++、Rust、Go 等）本身就是外掛，編進程式的資源裡，所以 Nuitka 打包時不必另外帶檔案。使用者自己的外掛放在設定檔旁邊的 `plugins` 資料夾（Windows 上是 `%APPDATA%\JEditorNative\plugins`；設了 `JEDITOR_CONFIG_DIR` 時是那個資料夾底下的 `plugins`）。與內建外掛同 `id` 的使用者外掛會取代內建的那個。

啟動時只讀各外掛的 `plugin.json`；上色規則、文法 DLL 與翻譯都要等到真的用到才載入，所以裝很多外掛也不會變慢或多吃記憶體。外掛可以在「設定 → 外掛」裡停用、安裝或打開外掛資料夾。

## Location and loading

| Kind | Where | Notes |
| --- | --- | --- |
| Built-in | `:/plugins/<id>/plugin.json` (Qt resources, from `native/plugins/`) | Compiled into the program; list new files in `native/plugins/plugins.qrc` |
| User | `<config dir>/plugins/<folder>/plugin.json` | `<config dir>` is the folder holding `JEditorNative.ini` (`%APPDATA%\JEditorNative` on Windows, or `JEDITOR_CONFIG_DIR`) |

- A user plugin with the same `id` as a built-in one replaces it, so you can override a built-in language.
- Disabled plugins are listed in the `plugins/disabled` setting; the Plugins page of the Settings dialog edits it.
- Only manifests are read at start-up. Rules are compiled the first time a file of that language opens, and then shared by every tab. A grammar DLL loads the first time its language is used, and stays loaded.
- Changes apply to tabs opened afterwards.

## `plugin.json`

```json
{
  "id": "kotlin",
  "name": "Kotlin",
  "version": "1.0.0",
  "description": "Kotlin highlighting and the kotlin-language-server.",
  "languages": [ ... ],
  "translations": [ { "locale": "ja", "name": "日本語", "file": "ja.json" } ],
  "colorSchemes": [ { "name": "Night Owl", "file": "night-owl.icls" } ],
  "themes": [ { "name": "Night Owl", "file": "night-owl-theme.json" } ],
  "snippets": [ { "language": "kotlin", "file": "snippets.json" } ]
}
```

`id` is required; every other field is optional. File paths are relative to the plugin folder.

### Languages

| Field | Meaning |
| --- | --- |
| `id` | The language id, also sent to the language server (`"python"`, `"typescriptreact"`) |
| `name` | Shown in the Settings dialog |
| `extensions` | File extensions without the dot, matched case-insensitively |
| `filenames` | Whole file names, matched case-insensitively before extensions (`"Dockerfile"`, `".gitignore"`, `"requirements.txt"`) |
| `lineComment` | Marker used by `Ctrl+/` |
| `blockComment` | `["start", "end"]`; used by `Ctrl+/` when there is no line comment |
| `indentAfter` | A regular expression; when the text before the caret matches, Enter indents one step deeper |
| `servers` | Language-server commands to try in order, as argument lists; the first one found in the project's virtual environment or on `PATH` is used. The `lsp/<id>` setting overrides them |
| `highlight` | Regex highlighting rules (below) |
| `treeSitter` | `{ "library": "grammar.dll", "symbol": "tree_sitter_kotlin", "highlights": "highlights.scm" }`; takes precedence over `highlight` |

### Regex highlighting

```json
"highlight": {
  "ignoreCase": false,
  "keywords": { "keyword": ["fun", "val", "var"], "constant.builtin": ["true", "false", "null"] },
  "regions": [ { "begin": "/\\*", "end": "\\*/", "style": "comment" } ],
  "rules": [
    { "match": "//.*$", "style": "comment" },
    { "match": "\"(?:[^\"\\\\]|\\\\.)*\"", "style": "string" },
    { "match": "\\b([A-Za-z_]\\w*)(?=\\s*\\()", "captures": { "1": "function" } }
  ]
}
```

- Each line is scanned left to right. At each point, the rule whose match starts first wins. On a tie, regions come first, then keywords, then the other rules in their listed order. Text a rule matched is not looked at again.
- `keywords` match whole words; a word may start with a hyphen (`-eq`). `ignoreCase` applies to keywords only; add `(?i)` to a rule for case-insensitive rules.
- `regions` can span lines: the line after an unfinished region starts inside it. `^` in `begin` and `end` means the start of a line.
- `style` colours the whole match. `captures` colours numbered groups and may be combined with `style`.
- The regex syntax is PCRE2, as in Qt's `QRegularExpression`.
- Style names are Tree-sitter capture names, so a scheme colours plugins and Tree-sitter grammars alike: `keyword`, `string`, `string.escape`, `comment`, `number`, `function`, `function.builtin`, `decorator`, `attribute`, `constant`, `constant.builtin`, `boolean`, `type`, `constructor`, `property`, `operator`, `variable`, `variable.builtin`, `punctuation`. A longer name falls back to its longest known prefix (`keyword.control` → `keyword`).

### Tree-sitter grammars

A grammar DLL exports one function, named by `symbol`, that returns `const TSLanguage*`. Build it from the grammar's `src/parser.c` (and `src/scanner.c` when there is one), for example:

```powershell
cl /LD /O2 /I src src\parser.c src\scanner.c /Fe:kotlin.dll /link /EXPORT:tree_sitter_kotlin
```

- The grammar's ABI version must be within the range the editor's Tree-sitter accepts: 13 to 15 for Tree-sitter 0.27.
- `highlights` is the grammar's `queries/highlights.scm`; `#match?`, `#eq?` and their negations are supported.
- When the DLL or the query fails to load, the reason goes to the log and the file opens as plain text.

### Translations

`file` is a JSON object mapping English source text to its translation:

```json
{
  "Find in Files…": "ファイル内検索…",
  "MainWindow|Run": "実行"
}
```

A `Context|source` key applies only in that context, which is the C++ class name without the `je::` namespace. A plain key applies everywhere. Translations are chosen in the Settings dialog and take effect after a restart.

### Colour schemes and themes

`colorSchemes` lists editor colour schemes: IntelliJ/PyCharm `.icls` files exported from *Settings → Editor → Color Scheme*, or JSON. `themes` lists window themes. The Appearance settings describe both formats.

### Live templates

`snippets` lists JSON files of live templates. `language` is the default language for the file's
templates (empty for every language); a template may set its own `language`.

```json
[
  { "trigger": "fun", "description": "Function", "body": ["fun ${1:name}(${2}) {", "    $0", "}"] },
  { "trigger": "todo", "description": "TODO comment", "body": "// TODO: $0", "language": "" }
]
```

`body` is a string or an array of lines. `$1`, `$2`, … are fields visited with Tab (Shift+Tab goes
back), `${1:default}` gives a field its starting text, a number used twice is mirrored, and `$0` is
where the caret ends. `\$` is a literal dollar sign. Type the trigger and press Tab, or choose a
template with Ctrl+J. Users can also keep their own templates in `<config dir>/snippets.json` in the
same format.

## A complete example

`%APPDATA%\JEditorNative\plugins\kotlin\plugin.json`:

```json
{
  "id": "kotlin",
  "name": "Kotlin",
  "version": "1.0.0",
  "description": "Kotlin highlighting and the kotlin-language-server.",
  "languages": [
    {
      "id": "kotlin",
      "name": "Kotlin",
      "extensions": ["kt", "kts"],
      "lineComment": "//",
      "blockComment": ["/*", "*/"],
      "indentAfter": "[{(\\[]\\s*$",
      "servers": [["kotlin-language-server"]],
      "highlight": {
        "keywords": {
          "keyword": ["package", "import", "class", "interface", "object", "fun", "val", "var", "if", "else",
                      "when", "for", "while", "do", "return", "break", "continue", "try", "catch", "finally",
                      "throw", "in", "is", "as", "data", "sealed", "enum", "override", "open", "private",
                      "protected", "internal", "public", "companion", "suspend", "inline", "typealias"],
          "constant.builtin": ["true", "false", "null"],
          "variable.builtin": ["this", "super", "it"]
        },
        "regions": [
          { "begin": "/\\*", "end": "\\*/", "style": "comment" },
          { "begin": "\"\"\"", "end": "\"\"\"", "style": "string" }
        ],
        "rules": [
          { "match": "//.*$", "style": "comment" },
          { "match": "\"(?:[^\"\\\\]|\\\\.)*\"", "style": "string" },
          { "match": "'(?:[^'\\\\]|\\\\.)'", "style": "string" },
          { "match": "@\\w+", "style": "decorator" },
          { "match": "\\b[A-Z]\\w*\\b", "style": "type" },
          { "match": "\\b([a-z_]\\w*)(?=\\s*\\()", "captures": { "1": "function" } },
          { "match": "\\b\\d[\\d_]*(\\.\\d+)?[fFL]?\\b", "style": "number" }
        ]
      }
    }
  ]
}
```

Put the folder in the plugins directory, or use *Settings → Plugins → Install Plugin from Folder…*, then open a `.kt` file.
