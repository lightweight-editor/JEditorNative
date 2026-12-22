# Plugin format

A plugin is a folder with a `plugin.json`. It can add:

- **languages**: file names, comments, indentation, a language server, and highlighting by regular expressions, a TextMate grammar
  or a Tree-sitter grammar;
- **interface languages, colour schemes, themes and live templates**;
- **commands** that run external programs, **formatters**, **file templates** and **settings**.

The languages that come with the editor are plugins as well. Only `plugin.json` is read at start; everything else loads when it is
first used, so many plugins do not slow the editor down.

To write one, start from [the complete example](#a-complete-example). To install one, use **Settings › Plugins**.

*繁體中文摘要：外掛是一個有 `plugin.json` 的資料夾，可以加入程式語言、介面語言、配色、主題、即時範本、指令、排版程式、檔案範本與
設定。放進[設定資料夾](settings-file.md#where-it-is)的 `plugins`，或從「設定 › 外掛」安裝。*

## Location and loading

| Kind | Where | Notes |
| --- | --- | --- |
| Built-in | `:/plugins/<id>/plugin.json` (Qt resources, from `native/plugins/`) | Compiled into the program; list new files in `native/plugins/plugins.qrc` |
| User | `<config dir>/plugins/<folder>/plugin.json` | `<config dir>` is the [settings folder](settings-file.md#where-it-is) |

- A user plugin with the same `id` as a built-in one replaces it, so you can override a built-in language.
- Disabled plugins are listed in the `plugins/disabled` setting; the Plugins page of the Settings dialog edits it.
- Opening a language starts a worker that loads and compiles its rules. Open tabs can share the compiled grammar. A grammar DLL loads on demand and stays loaded until exit.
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
| `textMate` | Relative path to a TextMate grammar, for example `Syntaxes/Notes.tmLanguage.json` |

### TextMate grammars

In **Settings › Plugins**, on the **Installed** tab, choose **TextMate** to import a grammar file (`.tmLanguage.json`,
`.tmLanguage` or XML `.plist`) or pick a bundle directory. The importer checks `Syntaxes`,
`syntaxes` and `Contents/Resources/Syntaxes`. It takes up to 32 grammars, 1 MiB per file
and 4 MiB in total. It installs the grammar files without bundle scripts. Reopen the file
to see the highlighting. If an existing language already handles that extension, it keeps
its language ID and server.

A plugin can declare a grammar in its `languages` array.

```json
{ "id": "notes", "name": "Notes", "extensions": ["jn"], "textMate": "Syntaxes/Notes.tmLanguage.json" }
```

Supported patterns include `match`, `begin` / `end`, captures, `contentName`, backreferences in
closing delimiters, local repositories and same-grammar includes such as `$self` and `$base`.
Expressions use Qt's PCRE syntax. Convert Oniguruma-only constructs before importing.
Zero-width rules, cross-grammar references, `while` and injections are unsupported.

Plugin highlighting scans snapshots of up to 256 Ki UTF-16 code units on two low-priority
workers. TextMate and regular expression scans skip lines longer than 32 Ki units. Each job
checks for cancellation and a 500 ms time budget between operations. The GUI applies styles
in batches of up to 192 blocks or about 4 ms and discards stale scans.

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
- Install native code only from sources you trust. It executes inside the editor process. Before loading
  a grammar, the worker verifies that the installed plugin is enabled and still declares the selected
  language, DLL, entry point and query. DLLs are limited to 64 MiB and queries to 256 KiB.
- If loading or scanning fails, the file remains editable without grammar highlighting.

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

Use `colorSchemes` for editor colour schemes in JSON or IntelliJ/PyCharm `.icls` format. A `themes`
entry points to a JSON file for window colours. The following theme inherits Feather and changes the
accent and selection colours. Select it in **Settings › Appearance**.

```json
{
  "parent": "feather",
  "scheme": "github-dark",
  "colors": { "accent": "#68C7B0", "uiSelection": "#244F5A" }
}
```

The parent must name a built-in theme. Omitting it selects `feather` by default or `light` when
`dark` is false. The other supported colour fields are `windowBackground`, `panelBackground`,
`foreground` and `mutedForeground`. A colour must contain six RGB hex digits. The editor skips
themes with invalid colour values. The scheme and theme loader reads up to 512 assets and 16 MiB.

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

Use `$SELECTION$` to make a template available through **Surround with Live Template**
(`Ctrl+Alt+J`). `$INDENT$` inserts one indentation level. Selected code stays literal even
when it contains dollar signs or field markers. A trigger may use up to 128 UTF-16 code
units, a body up to 16 Ki, and a selection up to 32 Ki or 1,024 lines. The expanded result
can use up to 64 Ki. Template files load on a worker when needed.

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

Put the folder into the `plugins` folder, or choose **Install Plugin from Folder…** in **Settings › Plugins**, and open a `.kt` file.

## Format version 2: commands, formatters, file templates, settings

繁中摘要：第 2 版格式讓外掛能執行外部工具（Docker、npm、Prettier、Mercurial 等）：`commands` 加選單動作，
`formatters` 提供排版程式，`fileTemplates` 加新檔範本，`settings` 讓使用者填外掛自己的設定值。指令一律以參數清單
啟動，不經過殼層；變數在拆好參數之後才代入，所以檔名裡的空白或引號不會變成另一個參數。

A manifest may declare `"formatVersion": 2`. Older editors ignore the new arrays; they never break a
plugin that also has languages.

### Commands

```json
"commands": [
  {
    "id": "docker.compose.up",
    "title": "Compose Up",
    "menu": "Tools/Docker",
    "command": ["docker", "compose", "up", "-d"],
    "workingDirectory": "${projectRoot}",
    "output": "run",
    "when": { "projectFiles": ["compose.yaml", "compose.yml", "docker-compose.yml"] },
    "shortcut": ""
  },
  {
    "id": "node.run.file",
    "title": "Run with Node.js",
    "menu": "Run",
    "command": ["node", "${file}"],
    "output": "run",
    "when": { "files": ["*.js", "*.mjs", "*.cjs"] }
  }
]
```

| Field | Meaning |
| --- | --- |
| `id` | Unique within the plugin; the action's keymap name is `plugin.<plugin id>.<id>` |
| `title` | Menu text (translated through the plugin's translation tables if they contain it) |
| `menu` | `Tools/<Submenu>` (default `Tools/<plugin name>`), `Run`, `Code` or `VCS`, each optionally with `/<Submenu>` (e.g. `VCS/Mercurial`), `ProjectView` (the project tree's context menu) or `Editor` (the editor's context menu). ProjectView and Editor commands are also listed under `Tools/<plugin name>`, so they can be found with Find Action and given shortcuts |
| `command` | Argument list; the first element is the program, looked up in the project's virtual environment, then on `PATH` (with `.cmd`/`.exe` on Windows, so `npm` and `npx` work) |
| `workingDirectory` | Default `${projectRoot}` |
| `output` | `run` (a tab in the Run window, with stdin), `terminal` (a new terminal tab; a batch file that needs `cmd.exe` runs in the Run window instead), `log` (the Log panel), `replaceSelection` / `replaceDocument` (stdout replaces the selection or the whole editor text as one undo step; stdin receives the same text; a non-zero exit leaves the text unchanged and shows stderr in the Log; nothing is replaced if the document changed meanwhile), `silent` |
| `when` | Optional. `files`: glob patterns the current file must match; `languages`: language ids; `projectFiles`: at least one of these exists in the project root. Unmet conditions hide the action |
| `shortcut` | Optional default shortcut; ignored when it is already taken |
| `confirm` | Optional question shown before running (for destructive commands) |
| `env` | Optional object of extra environment variables (values may use variables) |

Variables, substituted after the argument list is split: `${file}` (current file), `${fileDir}`,
`${fileName}`, `${fileBase}` (name without extension), `${relativeFile}` (always with forward
slashes), `${projectRoot}`, `${selection}`, `${line}` and `${column}` (1-based), `${python}` (the
project's interpreter), `${pluginDir}` (a built-in plugin is copied to a temporary folder first),
`${setting:<key>}` (a plugin setting), `${input:<prompt>}` (asks the user once per run). An argument
whose variables are all empty is dropped. `${file}`, `${fileDir}` and `${projectRoot}` use the
platform's separators. Missing programs are reported in the status bar; nothing is installed
automatically. Unknown variables are left as written.

Programs are looked up in the project's virtual environment, then on `PATH`, with the `PATHEXT`
extensions on Windows (a bare `npm` file next to `npm.cmd` is a Unix script and is skipped). Batch
files cannot be started from an argument list (Windows hands the line to `cmd.exe`, CVE-2024-24576),
so `npm` and `npx` run their JavaScript entry point through the `node.exe` beside them, and any other
`.cmd` / `.bat` runs as `cmd.exe /d /v:off /s /c "…"` with each argument quoted; an argument that
contains `"`, `%`, `!` or a line break is refused for batch files. The environment is the system's
with the project's virtual environment activated, plus `env`.

### Formatters

```json
"formatters": [
  { "languages": ["javascript", "typescript", "css", "json", "markdown", "yaml", "vue", "html"],
    "command": ["npx", "--no-install", "prettier", "--stdin-filepath", "${file}"],
    "when": { "projectFiles": [".prettierrc", ".prettierrc.json", "prettier.config.js", "package.json"] } }
]
```

Reformat Code (`Ctrl+Alt+L`) uses a plugin formatter for these languages when one applies: the
document goes to stdin, stdout replaces it as one undo step, and a non-zero exit leaves the text
unchanged and shows stderr in the Log panel. **Settings › Languages** has a Formatter column per
language: Automatic (an applicable plugin formatter, else the language server), Language server,
`ruff format`, black, autopep8 or yapf (Python) or a named plugin; it is stored as `format/<language id>`
(empty, `server`, `ruff`, `black`, `autopep8`, `yapf` or `plugin:<id>`).

Commands and formatters share two worker slots. Document and selection replacements accept
up to 128 Ki UTF-16 units for the input and result. Excess output or an edit to the target
during execution prevents replacement. The log keeps a preview of up to 64 KiB per stream.

### File templates

```json
"fileTemplates": [
  { "name": "Vue Component", "extension": "vue", "body": ["<script setup lang=\"ts\">", "$0", "</script>", "", "<template>", "</template>"] }
]
```

They appear under New in the project tree. `${NAME}`, `${DATE}`, `${YEAR}`, `${USER}` and
`${PROJECT_NAME}` are substituted; `$0` places the caret.

### Settings

```json
"settings": [
  { "key": "deployHost", "title": "Deployment host", "default": "user@example.com" },
  { "key": "deployPath", "title": "Remote path", "default": "/var/www/app" }
]
```

Each plugin's settings are edited in **Settings › Plugins** (stored as `plugins/<id>/<key>`) and used in
commands as `${setting:<key>}`. Secrets do not belong here: commands that need credentials rely on
the tool's own credential store (SSH agent, Git credential manager, Docker login).

### Primary language servers

A format 2 plugin can provide the main language server for an existing language. For example,
this plugin supplies a Python server for projects that contain `tools.toml`.

```json
{
  "id": "tools",
  "formatVersion": 2,
  "primaryLanguageServers": [
    {
      "language": "python",
      "command": ["${pluginDir}/server", "--stdio"],
      "when": { "projectFiles": ["tools.toml"] }
    }
  ]
}
```

Enabled plugins contribute matching commands in registry order, before the language definition's
`servers` list. The editor tries the next candidate when it cannot find the program. Use
`${pluginDir}` for a server shipped with a user plugin and `${projectRoot}` for the project path.
Omit `when` to match every project. The primary server provides navigation and completion.
Use `languageServers` below for a separate diagnostic server.

### Language servers for existing languages

```json
"languageServers": [
  { "language": "javascript", "command": ["vscode-eslint-language-server", "--stdio"],
    "when": { "projectFiles": ["eslint.config.js", ".eslintrc.json", ".eslintrc.js"] } }
]
```

A plugin can attach extra servers to a language it does not define, as ruff is attached to Python:
their diagnostics merge with the primary server's, their completions join the list (duplicates
dropped, the primary's first) and their quick fixes join `Alt+Enter`. A language runs every extra
server whose `when` holds and whose program is found, so ESLint and Tailwind can both serve one
project: the built-in one first (ruff for Python, replaced by a custom linter setting), then the
plugin entries in registry order. Add `"formatting": true` to the entry that should format whole
documents; otherwise the primary server formats. `command` may use `${projectRoot}` and
`${pluginDir}`. Changes apply after **Run › Restart Language Servers**.

### Overriding built-ins

A user plugin whose language claims an extension or file name a built-in plugin already has (for
example `.properties` or `.editorconfig`) takes it over: user plugins load after built-ins.

## EditorConfig

`.editorconfig` files are read from a file's folder upwards until one says `root = true`; nearer files
win. `indent_style`, `indent_size`, `tab_width`, `end_of_line`, `charset` (utf-8, utf-8-bom, latin1,
utf-16le, utf-16be), `trim_trailing_whitespace`, `insert_final_newline` and `max_line_length` (the
right margin) override the editor's own settings for that file. The line separator and encoding take
effect when the file is next saved; opening a file never marks it modified.

## Plugin marketplace

The **Marketplace** tab of **Settings › Plugins** lists the plugins of a repository and installs, updates and removes
them. The default repository is `https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins.git`
(the `plugins/repository` setting changes it). The editor fetches it with `git` into
`<config dir>/plugin-cache/` (shallow, asynchronous), so private repositories work through the user's
Git credential manager and no network library is linked. The repository root has `index.json`:

```json
{
  "formatVersion": 2,
  "plugins": [
    { "id": "docker", "name": "Docker", "version": "1.0.0", "path": "plugins/docker",
      "description": "Dockerfile and Compose support, docker compose commands.", "tags": ["deployment"] }
  ]
}
```

The first request for the marketplace starts a shallow Git clone in a staging directory. A failed or
cancelled refresh leaves the existing cache available. Do not put credentials in the repository URL.
Installation checks the plugin ID against the index and validates the folder before replacing the
installed copy in `<config dir>/plugins/`. The editor queues changes and updates commands, templates,
snippets, themes and colour schemes when a change succeeds. Language plugins can require restarting
the language servers. After selecting a new interface language in **Settings › General**, restart the editor.
