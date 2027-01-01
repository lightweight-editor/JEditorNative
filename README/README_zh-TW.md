# JEditor Native

在同一個 Python 編輯器裡審查代理的修改、偵錯失敗的測試，再接手修正。JEditor Native 會記住你看過的修改，即使代理已經提交也能繼續審查。
支援 Windows、Linux 和 macOS，預設沿用 PyCharm 快捷鍵。

**[使用指南](https://lightweight-editor.github.io/JEditorNative/zh-TW/)** ·
[下載](https://github.com/lightweight-editor/JEditorNative/releases/latest) ·
[English](../README.md) · [简体中文](README_zh-CN.md)

[![從免運測試到跨工作樹的退款修正，JEditor Native 完整功能導覽](../Promo/Tour/JEditor-Native-zh-TW.jpg)](../Promo/Tour/JEditor-Native-zh-TW.md)

滿 50 元免運，為什麼還收 5 元？跟著這筆訂單審查修改、偵錯，再看如何從兩棵工作樹挑出修正退款所需的程式碼。

[逐段看完整導覽與快捷鍵](../Promo/Tour/JEditor-Native-zh-TW.md)

[三語指令表與 Windows 快捷鍵](../Promo/Commands/JEditor-Native-Commands-zh-TW.md) · [操作範例](#操作範例) · [匯入工作流程](#把清單變成工作流程) · [無頭 MCP](#不開啟編輯器也能連接-mcp)

## 下載

從 **[最新的發行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)** 下載符合你系統的檔案。編輯器可以獨立啟動。要執行 Python 程式，請先在專案中選擇直譯器。

| 系統 | 檔案 | 啟動方式 |
| --- | --- | --- |
| Windows 10 或 11，x64 | `…-windows-x64.zip` | 解壓縮後執行 `JEditorNative.exe` |
| Linux x64 | `…-linux-x64.tar.gz` | 解壓縮後執行 `JEditorNative/install.sh` |
| Linux ARM64，Raspberry Pi 4 和 5 | `…-linux-arm64.tar.gz` | 同上 |
| macOS 15 以上，Apple 晶片 | `…-macos-arm64.zip` | 把 App 移到「應用程式」。它沒有經過公證，要在「隱私權與安全性」允許一次。 |

Linux 封裝版需要 glibc 2.38 以上，例如 Ubuntu 24.04 或 Debian 13。詳細步驟、選用的程式和各系統的差別見[安裝](../docs/zh-TW/install.md)。

## 操作範例

工作流程和無頭 MCP 範例使用 `v0.1.0.141` 之後加入的功能。可[選用開發版或單獨建置伺服器](../docs/zh-TW/install.md#代理工作流程與無頭-mcp)。

### 審查 Git 專案裡的修改

開啟有修改的專案，按 `Ctrl+Alt+Shift+K`。如果已將 `JEditorNative` 加入 PATH，也可以在專案資料夾執行
`JEditorNative --review`。第一次審查會將目前的檔案和最近一次提交比對。

1. 按 `H` 逐一查看提示，例如這次修改略過了哪個測試。
2. 在要留言的那一行按 `C`，輸入「折價券過期時會怎麼處理？」，再按 `Ctrl+Enter` 儲存。
3. 確認沒問題後按 `M` 標記為已看過。編輯器會自動跳到下一處還沒看過的修改。

[查看審查流程，將意見交給代理](../docs/zh-TW/review-ai-changes.md)

### 執行折扣計算，觀察兩次呼叫的差別

選擇「新增專案…」，到「設定 › Python 直譯器」選定直譯器，將以下程式存成 `main.py`。

```python
def discount(amount, code):
    if code == "WELCOME10":
        return amount * 0.10
    return 0.0


print(discount(80, "WELCOME10"))
print(discount(80, "EXPIRED"))
```

按 `Ctrl+Shift+F10`，「執行」視窗會依序顯示 `8.0` 和 `0.0`。在 `if code` 那一行左側點一下，設好中斷點後按
`Ctrl+Shift+F9`。第一次停下來時，`code` 是 `"WELCOME10"`。按 `F9` 繼續，第二次就會看到 `"EXPIRED"`。
第一次偵錯時，編輯器可能會詢問是否安裝 `debugpy`。[第一個專案教學](../docs/zh-TW/first-project.md)

### 把清單變成工作流程

開啟專案，選擇**工具 › 代理工作流程… › 範本 › 匯入…**。按**貼上文字…**，選擇 **Markdown**，貼上這兩行。

```markdown
- [x] 核對退款幣別
- [ ] 複查兩位顧客先後交易的測試
```

1. 按**選取可帶入的項目**，保留**依勾選順序串接清單項目**的勾選，再按**繼續編輯**。
2. ID 填 `refund-check`，名稱填「退款複查」，按**核對定義**。
3. 確認有兩個階段。第二步會等第一步完成，原本的 `[x]` 在這次執行仍須重新確認。
   按**使用這份定義**並確認即可儲存為個人範本，也可以取消捨棄草稿。

| 選取要匯入的步驟 | 儲存前核對順序 |
| --- | --- |
| [![匯入清單時並列勾選的兩項和原文](../docs/assets/images/workflow-import-zh-tw.png)](../docs/assets/images/workflow-import-zh-tw.png) | [![退款複查的兩個手動步驟分成兩個階段](../docs/assets/images/workflow-preview-zh-tw.png)](../docs/assets/images/workflow-preview-zh-tw.png) |

試排不會改動專案檔案、聯絡代理或執行指令。接著可搭配[退款練習](#重現單獨執行會通過一起執行卻失敗的測試)，
匯入[單人複查](../plans/agent-workflows/review.workflow.json)或[雙人分工](../plans/agent-workflows/refund.workflow.yaml)。

### 不開啟編輯器也能連接 MCP

先儲存修改。將 `JEditorMcp` 加入 PATH 後，在信任的專案資料夾執行下列指令。

```sh
JEditorMcp --headless --project . --access read
```

伺服器會等待來自標準輸入的 MCP 訊息。也可以讓用戶端指定專案絕對路徑並啟動伺服器，再呼叫 `list_files` 確認連線。
詳見[用戶端設定](../docs/zh-TW/collaboration-ai.md#不開啟編輯器也能使用-mcp)和[工具與權限](../docs/zh-TW/mcp-tools.md)。

### 重現單獨執行會通過、一起執行卻失敗的測試

先安裝 Git、Python 和 pytest。在 JEditor Native 原始碼目錄執行以下指令，練習用的 `refund-practice` 資料夾必須尚未存在。

```sh
python exe/agent_rehearsal.py ../refund-practice
cd ../refund-practice/integration
python -m pytest -q test_order.py -k test_refund
python -m pytest -q test_order.py
```

單獨跑退款測試會通過。整份檔案一起跑時，第一個測試把另一位顧客的幣別設成 JPY，退款測試就收到 JPY，預期的卻是 TWD。
跟著[三棵工作樹的練習](../docs/zh-TW/collaboration-ai.md#用三棵工作樹練習接手)，從另外兩棵工作樹帶回修正和回歸測試。
整個練習都能在本機完成，不必啟動代理。

## 能做什麼

- **[審查 AI 的修改](../docs/zh-TW/review-ai-changes.md)**：按幾個鍵就能看完上次審查之後的所有修改，已經提交的、從沒開啟過的檔案也包括在內。
  跳過的測試、新增的相依套件、沒有測試執行過的新程式碼都會有提示。
- **同時和多個代理合作**：在獨立的工作樹啟動 Claude Code、Codex 或其他代理，看得到誰在工作、誰在等你、誰做完了，並把審查意見、失敗的測試、
  問題或偵錯器的狀態交給它。你可以[依順序重現 pytest 失敗](../docs/zh-TW/run-debug-test.md#重現與執行順序有關的失敗)、
  [分派工作與驗收](../docs/zh-TW/collaboration-ai.md#分派工作與整合驗收)，再[把選定段落帶回編輯器](../docs/zh-TW/git.md#把選定段落帶入編輯器)，每個檔案可一次復原。
  也可以[用三棵工作樹離線練習](../docs/zh-TW/collaboration-ai.md#用三棵工作樹練習接手)，在交辦前核對兩份分工。
- **[沿用自己的工作流程](../docs/zh-TW/agent-workflows.md)**，把清單、`SKILL.md` 或 `AGENTS.md` 裡的指引和本機測試放在一起。
  [匯入](../docs/zh-TW/workflow-import.md) JSON、受限 YAML、腳本或選定的 CI 步驟後，核對帶入的內容並配對本機組態。
  中斷後可從歷程接續，最後由你驗收。
- **看得到每個代理和它的花費**：不用設定就找出這台電腦上執行中的代理，支援 Claude Code、Codex、Gemini CLI、Antigravity CLI、Copilot CLI、OpenCode
  等 20 多種。大部分都看得到 token 與估計花費，並可依模型、代理、專案或日期分組。
- **設定每個專案的 MCP 權限**，讓代理查詢語言伺服器、執行測試或共用偵錯工作階段。
  也可以[分享一個流程步驟](../docs/zh-TW/collaboration-ai.md#分享一個流程步驟)讓代理回報進度。關閉分享視窗即可撤回，成果仍由你核對。
- **用 Git 提交**：並排比較、只提交或還原檔案的一部分、變更清單、歷史圖、互動式 rebase、三方合併、擱置、子模組、GitHub 的 Pull Request 與
  GitLab 的 Merge Request。
- **執行與偵錯**：執行組態（可匯入 PyCharm 的）、中斷點、監看式、在程式碼裡顯示變數值、pytest 與 unittest、涵蓋範圍與效能分析。認得
  Django、Flask 和 FastAPI 專案。
- **詢問 AI 助理**：對話和整行補完可用 Claude、Codex、Gemini 或本機模型，代理模式的每個修改都要你同意。
- **編輯**：補全、多重游標、即時範本與後置範本、摺疊、分割畫面、縮圖、書籤、本機歷程記錄。
- **看懂程式碼**：前往宣告、尋找使用處、呼叫與類別階層、類別圖、結構化搜尋、即時錯誤提示。
- **重構**：重新命名、變更簽章、擷取、內嵌、移動、安全刪除等，動手前都有預覽。
- **工具**：終端機、Python 主控台、支援互動元件的 Jupyter 筆記本、資料庫、HTTP 請求、Docker 與 Podman。
- **在別處工作**：SSH 主機和容器裡的專案、在 Raspberry Pi 上偵錯、MicroPython 開發板。
- **協作**：在區域網路上一起編輯檔案。
- **自訂**：九種主題、PyCharm 的配色、任何快捷鍵、四種語言、80 多個外掛。

| 審查 AI 的修改 | 偵錯，變數值顯示在程式碼旁 |
| --- | --- |
| ![審查視窗提示有一個測試被跳過](../docs/assets/images/review-zh-tw.png) | ![偵錯器停在中斷點](../docs/assets/images/debug-zh-tw.png) |
| **比較差異並提交** | **九種主題** |
| ![檔案和上次提交的內容比較](../docs/assets/images/commit-zh-tw.png) | ![使用 Feather Light 主題的編輯器](../docs/assets/images/light-zh-tw.png) |

用過 PyCharm？[功能對照表](../docs/zh-TW/pycharm-feature-map.md)說明哪些相同、哪些不同、哪些沒有。

## 為什麼

程式大多由 AI 寫的時候，開編輯器是為了看，不是為了整天打字，所以應該幾乎沒有負擔。下表是從啟動程式到看見第一個差異的時間，以及私有記憶體；
記憶體包含編輯器啟動的所有程式，例如語言伺服器：

| | 看到第一個差異 | 一個工作樹 | 三個工作樹 |
| --- | --- | --- | --- |
| **JEditor Native** | **1.1 秒** | **72 MiB** | **211 MiB** |
| VS Code，安裝後的預設狀態 | 2.7 秒 | 1,054 MiB | 1,997 MiB |
| VS Code，加上 Python 擴充功能 | 2.8 秒 | 1,616 MiB | 3,536 MiB |
| PyCharm，沒有訂閱 Pro | 3.9 秒 | 2,077 MiB | 2,005 MiB |

*Windows 11，2026 年 12 月，最多啟動五次的中位數。其他編輯器用這些記憶體多做了一些事：PyCharm 會為整個專案建立索引，VS Code 的擴充功能多很多。
測量方法、腳本，以及 JEditor Native 比較差的地方，見[比較](../docs/zh-TW/comparison.md)。*

編輯器以 C++ 和 Qt 6 Widgets 寫成。比較重的部分都是獨立的程式，用到才啟動，用完就結束：語言伺服器、偵錯器、筆記本核心，以及這些輔助程式。

| 輔助程式 | 用途 | 讓編輯器不必載入 |
| --- | --- | --- |
| `JEditorDocs` | JSON 和 Markdown | |
| `JEditorMcp`、`JEditorShare` | MCP 伺服器；一起編輯 | Qt Network |
| `JEditorWidgets`、`JEditorBrowser` | 自帶 JavaScript 的筆記本元件；網頁瀏覽器 | Qt WebEngine，磁碟上約 240 MB |
| `JEditorMedia` | 音訊和影片檔案 | Qt Multimedia 和 FFmpeg，磁碟上約 48 MB |

## 文件

[使用指南](https://lightweight-editor.github.io/JEditorNative/zh-TW/)的原始檔在 [`docs/zh-TW/`](../docs/zh-TW/index.md)。

| 目標 | 說明文件 |
| --- | --- |
| 入門 | [安裝](../docs/zh-TW/install.md) · [第一個專案](../docs/zh-TW/first-project.md) · [視窗介面](../docs/zh-TW/interface.md) · [快捷鍵](../docs/zh-TW/shortcuts.md) |
| 寫程式 | [編輯](../docs/zh-TW/editing.md) · [導覽與搜尋](../docs/zh-TW/navigation.md) · [程式碼智慧](../docs/zh-TW/code-intelligence.md) |
| 執行與分享 | [執行、偵錯與測試](../docs/zh-TW/run-debug-test.md) · [Git](../docs/zh-TW/git.md) |
| 代理協作 | [工作流程](../docs/zh-TW/agent-workflows.md) · [匯入來源](../docs/zh-TW/workflow-import.md) · [本機檢查](../docs/zh-TW/workflow-checks.md) · [分享步驟](../docs/zh-TW/collaboration-ai.md#分享一個流程步驟) · [MCP 工具](../docs/zh-TW/mcp-tools.md) |
| 更多功能 | [工具](../docs/zh-TW/tools.md) · [遠端工作](../docs/zh-TW/remote.md) · [嵌入式開發板](../docs/zh-TW/embedded.md) · [協作與 AI](../docs/zh-TW/collaboration-ai.md) |
| 查資料 | [自訂](../docs/zh-TW/customize.md) · [設定檔](../docs/zh-TW/settings-file.md) · [外掛格式](../docs/zh-TW/plugins.md) · [疑難排解](../docs/zh-TW/troubleshooting.md) |

## 從原始碼建置

在 Windows 上，需要 Visual Studio 2026、Qt 6.10 和 Python 3.11 以上：

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # Qt 的安裝位置
cmake --preset windows
cmake --build --preset release
cmake --install build --config Release
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native
```

[從原始碼建置](../docs/zh-TW/building.md)說明 Linux、Raspberry Pi 和 macOS 的步驟、怎麼安裝 Qt、測試和製作封裝版。
[architecture.md](../architecture.md) 說明各部分怎麼組合。修改請送到 `dev` 分支，也歡迎[回報問題](https://github.com/lightweight-editor/JEditorNative/issues)。

## 授權

[MIT](../LICENSE)
