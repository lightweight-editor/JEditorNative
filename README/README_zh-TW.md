# JEditor Native

以 C++（Qt 6 Widgets）寫成的輕量 Python IDE：有 PyCharm 日常會用到的操作，記憶體與 CPU 只用一小部分。
編輯器本身是 C++ 擴充模組（`_core`），由一層很薄的 Python 啟動，Nuitka 從這一層建出執行檔。

[English](../README.md) · [简体中文](README_zh-CN.md)

**[使用指南](https://lightweight-editor.github.io/JEditorNative/zh-TW/)**（[English](https://lightweight-editor.github.io/JEditorNative/)）：
安裝、第一個專案、編輯、瀏覽、重構、執行與偵錯、Git、工具、遠端工作、Code With Me、AI 助理、自訂、快捷鍵速查與疑難排解。
原始檔在 [`docs/`](../docs/zh-TW/index.md)。

## 下載

Windows 10、11（x64）：從 **[最新的發行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)** 下載
`JEditorNative-<版本>-windows-x64.zip`，解壓縮到任何地方後執行 `JEditorNative.exe`，不需要安裝 Python、Visual Studio 或 Qt。
每次推送到 `main`、建置與所有測試通過後，都會發佈新版本。

## 為什麼

在 Windows 11（1920×1080、100% 縮放）上量測，各編輯器開啟同一個含中文註解的 Python 檔，啟動後約 20 秒：

| | 編輯器工作集 | 編輯器私有記憶體 | 啟動 CPU | 子行程 |
| --- | --- | --- | --- | --- |
| JEditor（PySide6） | 419 MB | 297 MB | 6.2 秒 | QtWebEngine，223 MB |
| JEditor Native（`python -m jeditor_native`） | 76 MB | 30 MB | 0.8 秒 | 語言伺服器（可不裝），約 150 MB |
| JEditor Native（Nuitka 執行檔） | 80 MB | 32 MB | 0.7 秒 | 語言伺服器（可不裝），約 150 MB |

上表為舊版使用外部 Python 語言伺服器的紀錄。目前版本的歡迎畫面約使用 18 MB 私有記憶體。比較重的部分都是需要時才啟動的獨立程式：
語言伺服器、偵錯器、Jupyter 核心，以及下列輔助程式。

| 輔助程式 | 什麼時候啟動 | 讓編輯器不必載入的函式庫 |
| --- | --- | --- |
| `JEditorMcp` | 工具 › MCP 伺服器 | QtNetwork |
| `JEditorShare` | 工具 › Code With Me | QtNetwork |
| `JEditorWidgets` | 在 Notebook 元件上按「開啟互動檢視」 | Qt WebEngine（磁碟上約 240 MB） |
| `JEditorMedia` | 開啟音訊或影片檔 | Qt Multimedia 與 FFmpeg（約 48 MB） |

Windows 發行版現已內建 **ty**，並為 JSON、JSONC、Markdown 內建 **JEditorDocs**，提供診斷、文件符號、折疊和基本補全。伺服器按需啟動。若已安裝對應外掛及其執行檔，JSON 與 Markdown 優先使用外掛。
新設定檔預設使用 **Feather** 主題，左側工具列可以開啟專案樹、搜尋、Git、問題、終端機和設定。

## 功能

快速鍵依照 Windows 上的 PyCharm，並採用使用者的按鍵對應（"Windows Proper Redo"：`Ctrl+Y` 是重做）。
每個快速鍵都能在「設定 › 按鍵對應」中修改。[docs/pycharm-feature-map.md](../docs/pycharm-feature-map.md)
逐一列出 PyCharm 預設按鍵對應的 398 個動作與各功能領域，在 JEditor Native 中對應到什麼。

按 `Ctrl+Shift+N` 或連按兩次 `Shift`，輸入 `src/main.py:12:3` 後按 `Enter` 跳到第 12 行第 3 欄，按 `Shift+Enter` 則在右側開啟。
在 Python 函式上按 `Alt+Enter` 補齊標註後，請檢查並修改 `object` 佔位型別。為簡單的匯入加上別名時，會同步更新語言伺服器在目前檔案標出的引用。
使用 tox、Sphinx、Twisted 或 Nose 前，請先在所選的 Python 環境安裝對應套件。

按 `Alt+8` 管理執行與測試，`F10` 切換 C/C++ 標頭與原始檔，`Ctrl+Alt+Q` 切換 Markdown 預覽。在 HTML 空行輸入 `ul>li.item*2` 後按 `Tab` 即可展開。

| 類別 | 內容 | 快速鍵 |
| --- | --- | --- |
| 編輯 | Python 用 Tree-sitter 上色，20 種外掛語言用規則運算式上色；聰明的縮排、括號與引號配對、聰明的 Home 與退格 | |
| | 分割編輯器、階層連結列、固定行、縮圖、嵌入提示、右邊界與視覺輔助線、縮排輔助線、空白字元 | 檢視 › 編輯器分頁、設定 › 編輯器 |
| | 移動陳述式／元素、完成目前陳述式、環繞／解除包裝、後置範本、循環展開單字、分割行、自動縮排行、區塊註解、對應的括號、欄選取模式 | `Ctrl+Shift+Up/Down`、`Ctrl+Alt+Shift+Left/Right`、`Ctrl+Shift+Enter`、`Ctrl+Alt+T`、`Ctrl+Shift+Delete`、`Alt+/`、`Ctrl+Enter`、`Ctrl+Alt+I`、`Ctrl+Shift+/`、`Ctrl+Shift+M`、`Alt+Shift+Insert` |
| | 以行註解加上註解、重複行或選取範圍、上移／下移行；開始新行（或在目前行之前） | `Ctrl+/`、`Ctrl+D`、`Alt+Shift+Up/Down`、`Shift+Enter`、`Ctrl+Alt+Enter` |
| | 多重游標 | `Alt+J`、`Alt+Shift+J`、`Ctrl+Alt+Shift+J`、`Alt+Shift`＋點擊 |
| | 程式碼摺疊（Tree-sitter、LSP、縮排、`# region`） | `Ctrl+-` / `Ctrl+=`、`Ctrl+Shift+-` / `Ctrl+Shift+=`、`Ctrl+.`、`Ctrl+Alt+.` |
| | 擴大／縮小選取範圍 | `Ctrl+W` / `Ctrl+Shift+W` |
| | 含預留位置的即時範本 | `Tab`、`Ctrl+J` |
| | 文字工具：大小寫、合併行、排序（含自然排序）、移除重複行、移除行尾空白、命名風格、Base64／URL／HTML／JSON、進位制、依分隔符號對齊、統計資訊 | `Ctrl+Shift+U`、`Ctrl+Shift+J`、編輯 › 文字 |
| | 從歷史記錄貼上、貼上時縮排至游標位置、巨集、書籤（編號與助憶鍵）、本機歷程記錄、草稿檔案 | `Ctrl+Shift+V`、`F11`、`Shift+F11`、`Ctrl+F11`、`Ctrl+Shift+0-9`、`Ctrl+Alt+Shift+Insert` |
| | 編碼（UTF-8/16、Big5、GB18030、Shift_JIS…）、換行符號、自動換行、失去焦點時自動儲存、外部變更時重新載入 | 「檔案」選單、狀態列 |
| 程式碼智慧（LSP） | 補全、快速文件、前往宣告、尋找使用處、重新命名、重新格式化程式碼（伺服器、ruff、black、autopep8、yapf、外掛格式化工具或內建 JSON，可選擇存檔時執行） | `Ctrl+Space`、`Ctrl+Q`、`Ctrl+B`、`Alt+F7`、`Shift+F6`、`Ctrl+Alt+L` |
| | 快速修正與 Python 意圖動作（含函式型別標註與匯入別名）、參數資訊、醒目提示使用處、型別資訊、快速定義、語言伺服器與選用的 Ruff 即時診斷、下一個／上一個錯誤 | `Alt+Enter`、`Ctrl+P`、`Ctrl+Shift+F7`、`Ctrl+Shift+P`、`Ctrl+Shift+I`、`Alt+6`、`F2` / `Shift+F2` |
| 重構 | 重新命名、變更簽章、移動、複製、安全刪除、擷取方法、引入變數／常數／欄位／參數、內嵌（rope）、同檔案內上移或下移方法、將方法轉成函式、模組與單檔套件互轉、最佳化匯入、產生（覆寫／實作方法）、檢查程式碼 | `Shift+F6`、`Ctrl+F6`、`F6`、`F5`、`Alt+Delete`、`Ctrl+Alt+M/V/C/F/P/N`、`Ctrl+Alt+O`、`Alt+Insert`、`Alt+Shift+I` |
| 導覽 | 隨處搜尋、前往檔案／類別／符號／實作／型別宣告／父類別方法／測試、檔案結構、最近的檔案與位置、切換器、尋找動作、前往行、呼叫階層 | Double `Shift`、`Ctrl+Shift+N`、`Ctrl+N`、`Ctrl+Alt+Shift+N`、`Ctrl+Alt+B`、`Ctrl+Shift+B`、`Ctrl+U`、`Ctrl+Shift+T`、`Ctrl+F12`、`Ctrl+E`、`Ctrl+Shift+E`、`Ctrl+Tab`、`Ctrl+Shift+A`、`Ctrl+G`、`Ctrl+Alt+H` |
| | 返回／前進、上次編輯位置、下一個／上一個方法、選取於、複製路徑/參考、複製絕對路徑 | `Ctrl+Alt+Left/Right`、`Ctrl+Shift+Backspace`、`Alt+Up/Down`、`Alt+F1`、`Ctrl+Alt+Shift+C`、`Ctrl+Shift+C` |
| 搜尋 | 檔案內尋找／取代（在選取範圍內、歷史記錄），在背景執行緒上於檔案中尋找與取代，可指定範圍與檔案遮罩 | `Ctrl+F` / `Ctrl+R`、`Ctrl+Shift+F` / `Ctrl+Shift+R`、`Ctrl+F3` |
| 執行 | 執行組態（指令碼、模組、pytest、unittest、doctest、tox、Sphinx、Twisted Trial、Nose、指定直譯器的 Shell 指令碼；參數、環境變數、`.env`），自動匯入 PyCharm 的組態；每個組態一個分頁，支援 ANSI 色彩、進度列與輸入；裝訂邊執行標記；以涵蓋範圍執行 | `Shift+F10`、`Ctrl+Shift+F10`、`Alt+Shift+F10`、`Ctrl+F5`、`Ctrl+F2`、`Ctrl+Alt+F6` |
| | 在 Python 主控台中執行選取範圍 | `Alt+Shift+E` |
| | 顯示 matplotlib 圖表的「圖表」工具視窗 | |
| 偵錯 | debugpy：中斷點（條件、命中次數、記錄訊息、暫時中斷點）、檢視中斷點、逐步執行（含智慧逐步執行）、堆疊框架、變數、監看式、評估運算式、例外狀況中斷點、附加至 debugpy；以 Node.js 偵錯 JavaScript（「執行 › Node.js 直譯器…」選擇使用哪一個） | `Shift+F9`、`Ctrl+F8`、`Ctrl+Shift+F8`、`F7`/`F8`/`Shift+F8`、`Shift+F7`、`F9`、`Alt+F9`、`Alt+F8`、`Ctrl+Alt+F8`、`Alt+F10`、`Ctrl+Alt+F5` |
| 測試 | pytest 樹狀檢視：重新執行失敗的測試、執行選取項目、跳至失敗處 | 「執行」選單、專案樹 |
| 終端機 | ConPTY 終端機（PowerShell，或命令提示字元、Git Bash、WSL… 可設為預設或只開一個分頁）、分頁、自動啟用專案的 venv、中日韓文字輸入；Python 主控台 | `Alt+F12`、`Ctrl+Shift+T` |
| Python | 相關 Python 符號與方法階層 | `Ctrl+Alt+Home`, `Ctrl+Shift+H` |
| 專案與 Git | 額外的專案根目錄、來源與測試資料夾、排除規則、Git 變更清單和分段暫存 | `Ctrl+Alt+Shift+S`, `Alt+Shift+M`, `Ctrl+Space` |
| Git | 裝訂邊變更標記、提交工具視窗、含線圖的 Git 記錄、VCS 操作快顯視窗、推送、更新專案、分支、還原、Git Blame 標註、歷史記錄、暫存、揀選、重設、從版本控制取得（clone）、並排差異；推送新分支時詢問要推到哪個遠端 | `Ctrl+K`、`Alt+9`、``Alt+` ``、`Ctrl+Shift+K`、`Ctrl+T`、`` Ctrl+Shift+` ``、`Ctrl+Alt+A`、`Ctrl+Alt+Z` |
| 專案 | 歡迎畫面、新增專案（`.venv` 可用 venv、uv、virtualenv 或 conda 建立，並執行 `git init`）、專案樹：新增／重新命名／刪除（移至資源回收筒）、排除的目錄、`.gitignore`、在終端機或檔案總管中開啟；每個專案各自的工作階段；在此視窗或新視窗開啟專案 | `Alt+1`、`Alt+0`、`Alt+7`、`Alt+2`、`Ctrl+Shift+F12`、`F12`、`Shift+F12`、`Ctrl+Alt+]` / `[` |
| Python | 每個專案各自的直譯器、建立 `.venv`、安裝／升級／解除安裝套件（pip 或 uv，自動或自選）；找不到 Python 時可選版本下載（uv、winget，或比對固定 SHA-256 的 python.org 安裝程式；只裝給目前使用者，不需系統管理員權限） | 設定 › Python 直譯器 |
| Markdown | 即時預覽：僅編輯器、分割或僅預覽 | 分頁右上角的按鈕 |
| Notebook | 建立或開啟 nbformat 4 筆記本、編輯程式碼與 Markdown 儲存格、在常駐的 Python 核心執行單一或全部儲存格；顯示文字、PNG 與 DataFrame 等靜態 HTML 輸出，儲存格的 `input()` 會跳出輸入框；ipywidgets（滑桿、下拉選單、按鈕…）以原生控制項顯示 | 檔案 › 新增 Jupyter 筆記本、`Ctrl+Enter`、`Shift+Enter` |
| 資料庫 | SQLite、PostgreSQL 或 MySQL／MariaDB、獨立的查詢分頁、結構與資料預覽、匯出 CSV、實體關聯圖；寫入前一律確認 | 工具 › 資料庫、`Ctrl+Enter` |
| 服務與 Docker | 執行中的組態；Docker 或 Podman 容器依 Compose 專案分組（啟動、停止、重新啟動、記錄）、Compose Up／Down、映像、磁碟區與網路 | `Alt+8` |
| 圖表與檢視 | UML 類別圖與模組匯入圖、Endpoints（Flask、FastAPI、Django 路由）、CSV 圖表、JSONPath、效能分析（cProfile、yappi 或 pyinstrument）與基準測試 | `Ctrl+Alt+Shift+U`、檢視 › 端點、工具、執行 › 分析效能 |
| 工作 | 開啟檔案的情境、從 Jira、YouTrack、GitHub（`gh`）或 GitLab（`glab`）開啟工作並依工作累計時間 | `Alt+Shift+N`、`Alt+Shift+S` / `L` / `X` |
| 遠端 | SSH 與 Docker 直譯器、遠端主機（瀏覽、傳輸、執行）、儲存時自動上傳的部署、遠端開發：把 SSH 主機上的專案鏡像到本機開啟並同步，附遠端終端機，Python 語言伺服器在主機上執行 | 工具 › 遠端主機、工具 › 部署、工具 › 遠端開發 |
| 嵌入式開發板 | 透過 SSH 開發 Raspberry Pi（新增 Raspberry Pi 設定、測試連線、經 SSH 以 debugpy 在遠端主機上偵錯、GPIO 專案範本）；以 mpremote 操作 Raspberry Pi Pico、ESP32 等 MicroPython 開發板（執行、上傳、板上檔案、重設、REPL）；編輯器本身也能在 Raspberry Pi OS 的 Linux ARM64 上建置 | 設定 › 遠端直譯器、執行 › 在遠端主機上偵錯…、工具 › MicroPython |
| Code With Me | 在區網分享目前的分頁，對方用邀請碼加入即時共同編輯；以 AES-256-GCM 加密 | 工具 › Code With Me |
| AI | 用 Claude API、OpenAI 相容伺服器（OpenAI、Ollama、LM Studio…）或你已登入的本機 CLI（`claude -p`、`codex exec`、`gemini -p`、`agy -p` 或自訂指令）討論目前檔案的 AI 助理、代理模式（Claude 讀取、搜尋並修改專案檔案，每項修改都要你核准）、以 AI 補完這一行、給 Claude Code 等 AI 用戶端用的本機 MCP 伺服器 | 工具 › AI 助理、`Alt+Shift+\`、工具 › MCP 伺服器 |
| 離線補全 | 在本機補完這一行：從專案自己的程式碼學習（n-gram 模型，最多約 25 MB）；以本機模型補完這一行：使用你自己在這台電腦執行的 Ollama、llama.cpp 或 LM Studio | `Ctrl+Alt+\`、`Ctrl+Alt+Shift+\`、工具 › 設定本機模型 |
| 圖片與影音 | 圖片（PNG、JPEG、GIF、WebP、TIFF、SVG…）在分頁中檢視並可縮放；音訊與影片（MP3、WAV、FLAC、MP4、MKV、WebM…）在需要時才啟動的獨立播放器中播放 | 開啟檔案 |
| 學習 | 五堂互動課程，實際做出每一步才會前進 | 說明 › 學習 IDE 功能 |
| 設定同步 | 把設定匯出／匯入成一個 JSON 檔、放在 Git 倉庫（設定倉庫），或像 JetBrains Settings Sync 一樣每十分鐘自動同步；會改變編輯器要執行的程式時先詢問 | 檔案 › 管理 IDE 設定 |
| 效能腳本 | 在真正的視窗執行腳本步驟（開檔、打字、執行動作、等背景工作），列出每一步的時間與記憶體 | 說明 › 執行效能腳本 |
| 外觀 | 介面主題（預設 Feather，另有 Islands Dark、Dark、Darcula、High Contrast、Islands Light、Light、Paper、與作業系統同步）、編輯器配色（PyCharm 內建配色、Monokai、GitHub、Solarized；可匯入 `.icls`）、Fusion 或 Windows 11 元件樣式、介面縮放、字型、放大縮小；所有尺寸都跟著介面字型 | `Alt+Shift+.` / `Alt+Shift+,`（編輯器）、`Alt+Shift+=` / `-` / `0`（IDE）、``Ctrl+` ``、`Ctrl+Alt+S` |
| 語言 | 內建 English、繁體中文、简体中文、日本語；外掛可再增加 | 設定 › 一般 |
| 外掛 | [市集](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins)提供 82 個外掛，包含 31 個程式語言外掛、15 個涵蓋 22 種內建語言識別碼的伺服器整合，以及 36 個框架、版本控制、排版等工具。外掛列出的伺服器和工具需另行安裝。[外掛格式](../docs/plugins.md) | 設定 › 外掛 |
| EditorConfig | `.editorconfig` 的縮排、換行符號、編碼、行尾空白、結尾換行與行長度 | |

存檔時保留原本的編碼、BOM 與換行，並以原子方式寫入。

## 需求

- Windows 10 或 11，x64（提供封裝版本）。Linux x64 與 ARM64（包括 Raspberry Pi OS 64 位元）可從原始碼建置：
  步驟見[嵌入式開發板](../docs/zh-TW/embedded.md)（`cmake --preset linux`）。
- 建置：Visual Studio 2026（MSVC 14.50）與它自帶的 CMake、Qt 6.10 for MSVC 2022 x64、Python 3.11 ～ 3.14
- 首次打包會下載指定版本的 ty 並核對 SHA-256。從原始碼執行可使用 basedpyright、pyright、pylsp 或 jedi-language-server。
- 其他語言請到「設定 → 外掛 → 市集」安裝整合外掛，並將對應的伺服器加入 `PATH`。
  [外掛目錄](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins/blob/main/README_zh-TW.md)列出各項依賴。
  「設定 → 語言」手動指定的伺服器命令優先。
- 選用、放在 `PATH` 的程式：遠端工作用 OpenSSH 用戶端、Docker 頁面用 `docker` 或 `podman`、開啟工作用 `gh` 或 `glab`、
  JavaScript 偵錯用 `node`；AI 功能用 Windows 內建的 `curl.exe` 搭配 `ant auth login` 或 `ANTHROPIC_API_KEY`，
  或已登入的 `claude`、`codex`、`gemini`、`agy` CLI。
- 選用，裝在專案的直譯器裡：偵錯用 `debugpy`、重構用 `rope`、「以涵蓋範圍執行」用 `coverage`（這三個
  編輯器會提議安裝）、「測試」視窗用 `pytest`、「圖表」視窗用 `matplotlib`、MySQL 用 `PyMySQL`、
  對應的分析工具用 `yappi` 或 `pyinstrument`、選為格式化工具時用 `black`、`autopep8` 或 `yapf`；即時 PEP 8 之類的檢查需要 venv 裡
  或 `PATH` 上有 `ruff`；Git 功能需要 `PATH` 上有 `git`。

## 建置

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # Qt 安裝的位置
cmake --preset windows
cmake --build --preset release
ctest --preset release                                # C++ 測試
cmake --install build --config Release                # 把 _core.pyd 與 Qt 放進 src/jeditor_native
.venv\Scripts\python.exe -m pytest                    # Python 層的測試
```

Qt 可以不註冊帳號安裝：`uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt
--archives qtbase qtsvg`。Tree-sitter 與它的 Python 文法由 CMake 下載，以版本與 SHA-256 釘住。

## 執行

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native [資料夾或檔案]
```

資料夾會當作專案開啟。檔案會在它所屬的專案裡開啟：往上找第一個含有 `.git`、`pyproject.toml`、`setup.py`、
`setup.cfg`、`.venv`、`.idea` 或 `requirements.txt` 的資料夾。沒有參數時還原上次的工作階段。
`build\native\Release\JEditorNative.exe` 是不經 Python 的同一個編輯器，給開發與量測用。

## 執行檔（Nuitka）

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py            # 加 --skip-native 沿用已安裝的模組
```

產出 `dist\launcher.dist\JEditorNative.exe`，旁邊放著 C++ 模組、Qt 的 DLL、Windows 平台外掛，以及穩定 ABI
模組所連結的 `python3.dll`。腳本最後會啟動一次執行檔，沒有正常結束就視為失敗。

## 設定

在「設定」（`Ctrl+Alt+S`）中修改，存放在 `%APPDATA%\JEditorNative\JEditorNative.ini`。
使用者外掛（`plugins\`）、配色（`colors\`）與 `snippets.json` 也放在同一個資料夾。

| 鍵 | 意義 |
| --- | --- |
| `lsp/<language id>` | 某語言的語言伺服器命令，例如 `lsp/python=pylsp`。依引號規則拆分，絕不透過 shell 執行。 |
| `keymap/<Action>` | 某個選單動作的快速鍵，例如 `keymap/DeleteLine=Ctrl+Y`；留空表示取消綁定 |
| `run/interpreter` | 專案沒有自己的直譯器時，預設使用的 Python |
| `terminal/shell` | 預設的終端機命令；可在「設定 › 執行與終端機」從偵測到的 Shell 選擇或自行輸入，例如 `cmd.exe`（預設：`pwsh.exe -NoLogo`，沒有 pwsh 時用 `powershell.exe -NoLogo`） |
| `format/<language id>` | 格式化工具：留空（自動）、`server`、`ruff`、`black`、`autopep8`、`yapf` 或 `plugin:<id>` |
| `python/packageManager` | `pip` 或 `uv`；留空自動選擇 |
| `newProject/environmentTool` | `auto`、`venv`、`uv`、`virtualenv` 或 `conda`，新增專案與「建立 .venv」共用 |
| `assistant/backend`、`assistant/command/<id>` | AI 助理的後端（`api`、`claude`、`codex`、`gemini`、`agy`、`custom`）與各工具修改過的命令列 |
| `docker/engine` | `auto`、`docker` 或 `podman` |
| `profile/profiler` | 「執行 › 分析效能」用的分析工具：cProfile、yappi（實際時間或 CPU 時間）或 pyinstrument |
| `debug/nodeExecutable` | JavaScript 偵錯用的 Node.js；留空則用專案以外 `PATH` 上的 `node` |
| `todo/words`、`todo/caseSensitive` | TODO 視窗要找的字詞 |
| `ui/language` | `en`、`zh_TW`、`zh_CN`、`ja` 或外掛提供的語系；留空則與系統相同 |
| `appearance/*`、`editor/*` | 主題、配色、元件樣式、介面縮放、字型、分頁上限、自動儲存 |

匯入或同步的設定若會改變編輯器要執行的程式（`lsp/*`、`linter/*`、`vcs/gitExecutable`、`terminal/shell`、
`debug/nodeExecutable`），一律先詢問。

| 環境變數 | 意義 |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | 改用這個資料夾存放設定、外掛與配色（可攜式安裝、測試） |
| `JEDITOR_FONT_ENGINE=directwrite` | 改用 DirectWrite 而不是預設的 GDI 字型引擎（例如要彩色表情符號時）。畫面上有中日韓文字時，GDI 約省 35 MB。 |
| `JEDITOR_EXIT_AFTER_MS`、`JEDITOR_SCREENSHOT` | 無人值守的冒煙測試：經過指定毫秒後結束，結束前可先存一張視窗截圖。不會寫入工作階段。 |

## 目錄結構

```
native/core     只用 QtCore：LSP／DAP 用戶端、Git、ConPTY 終端機模擬器、執行組態、外掛、文字工具
native/syntax   Tree-sitter 與規則運算式上色、大綱、摺疊、選取範圍
native/plugins  內建語言外掛（內嵌）
native/i18n     內建翻譯（內嵌）
native/ui       元件：編輯器、工具視窗、對話方塊、主題、主視窗
native/app      應用程式啟動；main.cpp 是獨立執行檔；McpServer.cpp 與 ShareServer.cpp 建出 JEditorMcp 與
                JEditorShare 輔助程式，只有它們連結 QtNetwork
native/python   _core CPython 擴充模組（穩定 ABI，Python 3.11 起）
src/jeditor_native   薄薄的 Python 啟動層
exe/            Nuitka 建置、翻譯字串收集工具
tests/native    Qt Test 測試（CTest）· tests/python  pytest 測試
docs/           使用指南（GitHub Pages）與參考文件
```

各部分怎麼接在一起見 [architecture.md](../architecture.md)。

## 文件網站

`docs/` 裡的使用指南是用 [just-the-docs](https://github.com/just-the-docs/just-the-docs) 主題（在 `docs/_config.yml`
固定為 v0.12.0）的 Jekyll 網站。要發佈時，到倉庫的 **Settings › Pages** 選 **Deploy from a branch**，再選 `main`
分支與 `/docs` 資料夾，之後每次推送到該分支 GitHub 都會重建網站。私有倉庫使用 GitHub Pages 需要付費方案，而且發佈出去的
網站是公開的。

本機預覽（需已安裝 Ruby）：`gem install bundler jekyll github-pages`，再執行 `jekyll serve --source docs`，開啟
`http://127.0.0.1:4000/`。

## 授權

MIT
