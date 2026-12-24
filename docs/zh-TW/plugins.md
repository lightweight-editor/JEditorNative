---
title: 外掛格式
parent: 繁體中文
nav_order: 22
---

# 外掛格式

外掛是一個有 `plugin.json` 的資料夾，可以加入：

- **程式語言**：檔案名稱、註解、縮排、語言伺服器，以及用規則運算式、TextMate 語法或 Tree-sitter 文法上色；
- **介面語言、配色、主題和即時範本**；
- 執行外部程式的 **指令**、**格式化工具**、**檔案範本** 和 **設定**。

編輯器內附的語言也是外掛。啟動時只讀 `plugin.json`，其他檔案第一次用到時才載入，所以裝很多外掛也不會拖慢編輯器。

要自己寫，從[完整範例](#完整範例)開始。要安裝，用 **設定 › 外掛**。

## 位置與載入

| 種類 | 位置 | 說明 |
| --- | --- | --- |
| 內建 | `:/plugins/<id>/plugin.json`（Qt 資源，來自 `native/plugins/`） | 編譯進程式裡；新檔案要列在 `native/plugins/plugins.qrc` |
| 使用者 | `<config dir>/plugins/<folder>/plugin.json` | `<config dir>` 是[設定資料夾](settings-file.md#設定放在哪裡) |

- 使用者外掛的 `id` 和內建外掛相同時，會取代內建的，所以可以改寫內建的語言。
- 停用的外掛記在 `plugins/disabled` 設定裡，由 **設定** 的 **外掛** 頁面修改。
- 開啟某種語言的檔案時，背景工作執行緒會載入並編譯它的規則。開啟中的分頁可以共用編譯好的文法。文法 DLL 需要時才載入，之後一直留到程式結束。
- 變更只套用到之後開啟的分頁。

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

只有 `id` 是必要的，其他欄位都可以省略。檔案路徑相對於外掛的資料夾。

### 語言

| 欄位 | 意義 |
| --- | --- |
| `id` | 語言代號，也會傳給語言伺服器（`"python"`、`"typescriptreact"`） |
| `name` | 顯示在 **設定** 裡的名稱 |
| `extensions` | 副檔名，不含點，不分大小寫 |
| `filenames` | 完整的檔名，不分大小寫，比副檔名優先（`"Dockerfile"`、`".gitignore"`、`"requirements.txt"`） |
| `lineComment` | `Ctrl+/` 使用的註解符號 |
| `blockComment` | `["start", "end"]`；沒有行註解時，`Ctrl+/` 會用它 |
| `indentAfter` | 規則運算式；游標前的文字符合時，按 `Enter` 會多縮排一層 |
| `servers` | 依序嘗試的語言伺服器指令，每個都是參數清單；使用第一個在專案虛擬環境或 `PATH` 找得到的。`lsp/<id>` 設定優先於這份清單 |
| `highlight` | 規則運算式的上色規則（見下方） |
| `treeSitter` | `{ "library": "grammar.dll", "symbol": "tree_sitter_kotlin", "highlights": "highlights.scm" }`；優先於 `highlight` |
| `textMate` | TextMate 語法的相對路徑，例如 `Syntaxes/Notes.tmLanguage.json` |

### TextMate 語法

在 **設定 › 外掛** 的 **已安裝** 分頁按 **TextMate**，可以匯入語法檔（`.tmLanguage.json`、`.tmLanguage` 或 XML 格式的 `.plist`），或選擇套件
資料夾。匯入時會找 `Syntaxes`、`syntaxes` 和 `Contents/Resources/Syntaxes`，最多 32 個語法，每個檔案 1 MiB，總共 4 MiB。只安裝語法檔，
不安裝套件裡的指令碼。重新開啟檔案就會看到上色。副檔名已經屬於某個語言時，會保留那個語言的代號和伺服器。

外掛可以在 `languages` 陣列裡宣告語法。

```json
{ "id": "notes", "name": "Notes", "extensions": ["jn"], "textMate": "Syntaxes/Notes.tmLanguage.json" }
```

支援的樣式包括 `match`、`begin` / `end`、擷取群組、`contentName`、結尾分隔符號裡的反向參照、語法內部的 repository，以及 `$self`、`$base`
這類引用同一份語法的 include。運算式使用 Qt 的 PCRE 語法；只有 Oniguruma 才有的寫法要先改寫再匯入。
不支援零寬度規則、跨語法的參照、`while` 和 injection。

外掛的上色由兩個低優先權的背景工作執行緒處理，掃描的快照最多 256 Ki 個 UTF-16 碼元。TextMate 和規則運算式的掃描會略過超過 32 Ki 碼元的行。
每項工作在各個步驟之間檢查是否已取消，以及是否用完 500 毫秒的時間。介面套用樣式時，每批最多 192 個區塊或大約 4 毫秒，並丟棄過時的掃描結果。

### 用規則運算式上色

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

- 每一行由左到右掃描。在每個位置，由最先開始符合的規則優先；起點相同時，依序是 `regions`、`keywords`，再來是其他規則（照列出的順序）。
  已經符合某條規則的文字不會再檢查。
- `keywords` 比對完整的單字，單字可以用連字號開頭（`-eq`）。`ignoreCase` 只影響 `keywords`；規則要不分大小寫時，在規則裡加上 `(?i)`。
- `regions` 可以跨行：前一行的區段還沒結束時，下一行就從區段裡面開始。`begin` 和 `end` 裡的 `^` 表示一行的開頭。
- `style` 替整段符合的文字上色，`captures` 替編號的群組上色，兩者可以一起用。
- 規則運算式的語法是 PCRE2，和 Qt 的 `QRegularExpression` 相同。
- 樣式名稱就是 Tree-sitter 的擷取名稱，所以同一份配色對外掛和 Tree-sitter 文法都有效：`keyword`、`string`、`string.escape`、`comment`、
  `number`、`function`、`function.builtin`、`decorator`、`attribute`、`constant`、`constant.builtin`、`boolean`、`type`、`constructor`、
  `property`、`operator`、`variable`、`variable.builtin`、`punctuation`。較長的名稱會退回已知的最長前綴（`keyword.control` → `keyword`）。

### Tree-sitter 文法

文法 DLL 只匯出一個函式，名稱寫在 `symbol`，傳回 `const TSLanguage*`。用文法的 `src/parser.c`（有的話再加上 `src/scanner.c`）建置，例如：

```powershell
cl /LD /O2 /I src src\parser.c src\scanner.c /Fe:kotlin.dll /link /EXPORT:tree_sitter_kotlin
```

- 文法的 ABI 版本必須在編輯器的 Tree-sitter 接受的範圍內：Tree-sitter 0.27 是 13 到 15。
- `highlights` 就是文法的 `queries/highlights.scm`；支援 `#match?`、`#eq?` 和它們的否定形式。
- 原生程式碼只能安裝來源可信任的，因為它會在編輯器的處理程序裡執行。載入文法之前，背景工作執行緒會確認外掛仍在啟用中，而且仍然宣告同樣的語言、DLL、
  進入點和查詢檔。DLL 上限是 64 MiB，查詢檔是 256 KiB。
- 載入或掃描失敗時，檔案仍然可以編輯，只是沒有文法上色。

### 翻譯

`file` 是一個 JSON 物件，把英文原文對應到譯文：

```json
{
  "Find in Files…": "ファイル内検索…",
  "MainWindow|Run": "実行"
}
```

`Context|source` 形式的鍵只在該情境有效，情境就是 C++ 類別名稱，不含 `je::` 命名空間。一般的鍵到處都有效。介面語言在 **設定** 裡選擇，重新啟動後
生效。

### 配色與主題

`colorSchemes` 加入編輯器配色，可以是 JSON 或 IntelliJ/PyCharm 的 `.icls` 格式。`themes` 的項目則指向視窗顏色的 JSON 檔。下面的主題繼承
Feather，並更換強調色和選取的顏色。在 **設定 › 外觀** 選用。

```json
{
  "parent": "feather",
  "scheme": "github-dark",
  "colors": { "accent": "#68C7B0", "uiSelection": "#244F5A" }
}
```

`parent` 必須是內建主題的代號。省略時預設是 `feather`；`dark` 是 false 時則是 `light`。其他可用的顏色欄位有 `windowBackground`、
`panelBackground`、`foreground` 和 `mutedForeground`。顏色必須是六位十六進位的 RGB 數字，編輯器會略過含有無效顏色的主題。
配色和主題最多讀取 512 個檔案，總共 16 MiB。

### 即時範本

`snippets` 列出即時範本的 JSON 檔案。`language` 是檔案裡各範本的預設語言（空白表示所有語言），個別範本也可以指定自己的 `language`。

```json
[
  { "trigger": "fun", "description": "Function", "body": ["fun ${1:name}(${2}) {", "    $0", "}"] },
  { "trigger": "todo", "description": "TODO comment", "body": "// TODO: $0", "language": "" }
]
```

`body` 是一個字串，或由各行組成的陣列。`$1`、`$2` 等是用 `Tab` 依序前往的欄位（`Shift+Tab` 往回），`${1:default}` 給欄位一個初始文字，
同一個編號用兩次會同步更新，`$0` 是游標最後停留的位置。`\$` 表示錢字號本身。輸入縮寫（`trigger`）後按 `Tab`，或按 `Ctrl+J` 從清單選。
使用者也可以把自己的範本放在 `<config dir>/snippets.json`，格式相同。

用 `$SELECTION$` 可以讓範本出現在 **用即時範本包圍…**（`Ctrl+Alt+J`）裡。`$INDENT$` 插入一層縮排。選取的程式碼會照原樣放入，即使裡面有錢字號或
欄位記號也一樣。縮寫最多 128 個 UTF-16 碼元，內容最多 16 Ki，選取的內容最多 32 Ki 或 1,024 行，展開後的結果最多 64 Ki。
範本檔需要時才在背景工作執行緒載入。

## 完整範例

`%APPDATA%\JEditorNative\plugins\kotlin\plugin.json`：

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

把資料夾放進 `plugins` 資料夾，或在 **設定 › 外掛** 按 **從資料夾安裝外掛…**，然後開啟一個 `.kt` 檔案。

## 第 2 版格式：指令、格式化工具、檔案範本與設定

第 2 版格式讓外掛可以執行外部工具，例如 Docker、npm、Prettier 或 Mercurial：`commands` 加入選單動作，`formatters` 提供格式化工具，
`fileTemplates` 加入新檔案的範本，`settings` 讓使用者填寫外掛自己的設定值。

在 `plugin.json` 宣告 `"formatVersion": 2`。舊版的編輯器會忽略新的陣列，同時含有語言的外掛不會因此失效。

### 指令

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

| 欄位 | 意義 |
| --- | --- |
| `id` | 在外掛裡不可重複；動作在按鍵對應裡的名稱是 `plugin.<plugin id>.<id>` |
| `title` | 選單文字（外掛的翻譯表裡有這段文字時會翻譯） |
| `menu` | `Tools/<Submenu>`（預設是 `Tools/<plugin name>`）、`Run`、`Code` 或 `VCS`，每一種都可以再加上 `/<Submenu>`（例如 `VCS/Mercurial`）；`ProjectView` 是專案樹的右鍵選單，`Editor` 是編輯器的右鍵選單。ProjectView 和 Editor 的指令也會列在 `Tools/<plugin name>` 底下，所以可以用 **尋找動作** 找到，也可以設定快捷鍵 |
| `command` | 參數清單；第一個元素是程式，先在專案的虛擬環境找，再找 `PATH`（在 Windows 上會加上 `.cmd`／`.exe`，所以 `npm` 和 `npx` 可以用） |
| `workingDirectory` | 預設是 `${projectRoot}` |
| `output` | `run`（**執行** 視窗的分頁，可以輸入）、`terminal`（新的終端機分頁；需要 `cmd.exe` 的批次檔會改在 **執行** 視窗執行）、`log`（**記錄** 面板）、`replaceSelection` / `replaceDocument`（用標準輸出取代選取的內容或整份文字，算一個復原步驟；標準輸入會收到同一段文字；結束代碼不是零時，文字保持不變，並在 **記錄** 顯示標準錯誤；執行期間文件有變動就不取代）、`silent` |
| `when` | 可省略。`files`：目前的檔案必須符合的 glob 樣式；`languages`：語言代號；`projectFiles`：專案根目錄至少要有其中一個。條件不成立時會隱藏動作 |
| `shortcut` | 可省略，預設的快捷鍵；已經被使用時會忽略 |
| `confirm` | 可省略，執行前要詢問的問題（用於有破壞性的指令） |
| `env` | 可省略，額外的環境變數物件（值可以使用變數） |

下列變數在參數清單拆好之後才代入，所以檔名裡的空白或引號不會變成另一個參數：`${file}`（目前的檔案）、`${fileDir}`、`${fileName}`、
`${fileBase}`（不含副檔名的檔名）、`${relativeFile}`（一律使用正斜線）、`${projectRoot}`、`${selection}`、`${line}` 和 `${column}`
（從 1 開始）、`${python}`（專案的直譯器）、`${pluginDir}`（內建外掛會先複製到暫存資料夾）、`${setting:<key>}`（外掛設定）、
`${input:<prompt>}`（每次執行詢問使用者一次）。參數裡的變數全都是空的時，會省略那個參數。`${file}`、`${fileDir}` 和 `${projectRoot}`
使用平台的分隔符號。找不到程式時會在狀態列說明，不會自動安裝任何東西。未知的變數照原樣保留。

程式先在專案的虛擬環境找，再找 `PATH`；在 Windows 上會套用 `PATHEXT` 的副檔名（`npm.cmd` 旁邊沒有副檔名的 `npm` 是 Unix 指令碼，會略過）。
批次檔無法用參數清單啟動（Windows 會把整行交給 `cmd.exe`，CVE-2024-24576），所以 `npm` 和 `npx` 會用旁邊的 `node.exe` 執行它們的 JavaScript
進入點，其他的 `.cmd` / `.bat` 則以 `cmd.exe /d /v:off /s /c "…"` 執行，每個參數都加上引號；批次檔的參數含有 `"`、`%`、`!` 或換行時會拒絕執行。
環境是系統的環境，並啟用專案的虛擬環境，再加上 `env`。

### 格式化工具

```json
"formatters": [
  { "languages": ["javascript", "typescript", "css", "json", "markdown", "yaml", "vue", "html"],
    "command": ["npx", "--no-install", "prettier", "--stdin-filepath", "${file}"],
    "when": { "projectFiles": [".prettierrc", ".prettierrc.json", "prettier.config.js", "package.json"] } }
]
```

有適用的外掛格式化工具時，**重新格式化程式碼**（`Ctrl+Alt+L`）會在這些語言使用它：文件送到標準輸入，標準輸出取代文件，算一個復原步驟；結束代碼
不是零時，文字保持不變，並在 **記錄** 面板顯示標準錯誤。**設定 › 語言** 的 **格式化工具** 欄可以替每種語言選擇：**自動**（有適用的外掛格式化工具就用它，
否則用語言伺服器）、**語言伺服器**、`ruff format`、black、autopep8 或 yapf（Python），或指定的外掛；選擇存在 `format/<language id>`
（空白、`server`、`ruff`、`black`、`autopep8`、`yapf` 或 `plugin:<id>`）。

指令和格式化工具共用兩個背景工作名額。取代文件或選取的內容時，輸入和結果都不能超過 128 Ki 個 UTF-16 碼元。輸出太多，或執行期間目標文字被改過，
就不會取代。記錄裡每個輸出串流最多保留 64 KiB 的預覽。

### 檔案範本

```json
"fileTemplates": [
  { "name": "Vue Component", "extension": "vue", "body": ["<script setup lang=\"ts\">", "$0", "</script>", "", "<template>", "</template>"] }
]
```

它們會出現在專案樹的 **新增** 選單。`${NAME}`、`${DATE}`、`${YEAR}`、`${USER}` 和 `${PROJECT_NAME}` 會代入實際的值，`$0` 是游標的位置。

### 設定

```json
"settings": [
  { "key": "deployHost", "title": "Deployment host", "default": "user@example.com" },
  { "key": "deployPath", "title": "Remote path", "default": "/var/www/app" }
]
```

每個外掛的設定在 **設定 › 外掛** 修改（存成 `plugins/<id>/<key>`），在指令裡用 `${setting:<key>}` 取得。機密不該放在這裡：需要認證的指令應該
使用工具自己的認證儲存區（SSH agent、Git 認證管理員、Docker 登入）。

### 主要語言伺服器

第 2 版格式的外掛可以替既有的語言提供主要的語言伺服器。例如，下面的外掛替含有 `tools.toml` 的專案提供 Python 伺服器。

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

啟用的外掛依登錄的先後提供符合條件的指令，排在語言定義的 `servers` 清單之前。找不到程式時，編輯器會試下一個。隨使用者外掛附上的伺服器用
`${pluginDir}`，專案路徑用 `${projectRoot}`。省略 `when` 就符合每個專案。主要伺服器負責導覽和補全；只要另外提供診斷的伺服器，請用下面的
`languageServers`。

### 替既有語言加上語言伺服器

```json
"languageServers": [
  { "language": "javascript", "command": ["vscode-eslint-language-server", "--stdio"],
    "when": { "projectFiles": ["eslint.config.js", ".eslintrc.json", ".eslintrc.js"] } }
]
```

外掛可以替不是它定義的語言加上額外的伺服器，就像 ruff 加在 Python 上一樣：它們的診斷會和主要伺服器的合併，補全會加入清單（去掉重複的，主要伺服器的
排在前面），快速修正會加入 `Alt+Enter`。每種語言會執行所有 `when` 成立而且找得到程式的額外伺服器，所以 ESLint 和 Tailwind 可以同時服務一個專案：
內建的排第一（Python 是 ruff，自訂檢查工具設定時會換成它），再依外掛登錄的先後排列其他項目。要由某個伺服器格式化整份文件時，在它的項目加上
`"formatting": true`；否則由主要伺服器格式化。`command` 可以使用 `${projectRoot}` 和 `${pluginDir}`。變更在
**執行 › 重新啟動語言伺服器** 之後生效。

### 取代內建外掛

使用者外掛的語言宣告了內建外掛已有的副檔名或檔名（例如 `.properties` 或 `.editorconfig`）時，會由使用者外掛接手，因為使用者外掛在內建外掛
之後載入。

## EditorConfig

從檔案所在的資料夾往上讀取 `.editorconfig`，直到某個檔案寫著 `root = true`；距離較近的檔案優先。`indent_style`、`indent_size`、
`tab_width`、`end_of_line`、`charset`（utf-8、utf-8-bom、latin1、utf-16le、utf-16be）、`trim_trailing_whitespace`、
`insert_final_newline` 和 `max_line_length`（右邊界線）會取代編輯器自己的設定，只影響那個檔案。換行符號和編碼在下次儲存時生效；開啟檔案絕不會
讓它變成已修改。

## 外掛市集

**設定 › 外掛** 的 **市集** 分頁列出一個倉庫裡的外掛，可以安裝、更新和移除。預設的倉庫是
`https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins.git`（可以用 `plugins/repository` 設定更換）。編輯器用 `git` 把它抓到
`<config dir>/plugin-cache/`（淺層複製，在背景進行），所以私人倉庫可以透過使用者的 Git 認證管理員使用，也不必連結網路函式庫。
倉庫的根目錄有 `index.json`：

```json
{
  "formatVersion": 2,
  "plugins": [
    { "id": "docker", "name": "Docker", "version": "1.0.0", "path": "plugins/docker",
      "description": "Dockerfile and Compose support, docker compose commands.", "tags": ["deployment"] }
  ]
}
```

第一次開啟市集時，會在暫存目錄進行淺層的 Git 複製。重新整理失敗或取消時，原有的快取仍然可以使用。不要把認證寫進倉庫網址。
安裝時會用索引核對外掛的 ID 並驗證資料夾，然後才取代 `<config dir>/plugins/` 裡已安裝的版本。編輯器會讓變更排隊進行，成功後更新指令、檔案範本、
即時範本、主題和配色。語言外掛可能需要重新啟動語言伺服器。在 **設定 › 一般** 選了新的介面語言之後，請重新啟動編輯器。
