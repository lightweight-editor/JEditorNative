---
title: 自訂
parent: 繁體中文
nav_order: 12
---

# 自訂

用 `Ctrl+Alt+S`（**檔案 › 設定…**）開啟 **設定**。頁面照 PyCharm 分組（外觀與行為、編輯器、專案、語言與框架、工具）；
頂端的搜尋框會比對頁名與每頁裡的選項文字，輸入某個選項就會列出有它的頁面。

| 頁面 | 可設定的內容 |
| --- | --- |
| 一般 | 介面語言、在目前視窗或新視窗開啟專案、編輯器分頁數量上限、閒置或切換應用程式時自動儲存、貼上時縮排 |
| 外觀 | 介面主題、編輯器配色、介面元件樣式（Fusion 或 Windows 11）、介面縮放、字型 |
| 編輯器 | 行號、空白字元、縮排輔助線、右邊界、自動換行等顯示選項 |
| 程式碼樣式與範本 | 各語言的縮排、即時範本、檔案範本 |
| 按鍵對應 | 所有快捷鍵 |
| Python 直譯器 | 專案的直譯器、`.venv`、套件（套件管理器：自動、pip 或 uv）、下載 Python |
| Python 整合式工具 | 測試執行器、docstring 格式等工具 |
| 語言 | 各語言的語言伺服器命令與格式化工具（Python：ruff、black、autopep8、yapf） |
| 執行與終端機 | 終端機 Shell（偵測到的 Shell 或任何命令列）、繪圖視窗 |
| 版本控制 | Git 選項 |
| 遠端直譯器 | SSH 與 Docker 設定檔（請參考[遠端工作](remote.md)） |
| 資料庫 | SQLite、PostgreSQL 與 MySQL／MariaDB 連線 |
| 外掛 | 已安裝的外掛與市集 |

**檔案 › 專案結構…**（`Ctrl+Alt+Shift+S`）可以新增內容根目錄，並標記原始碼、測試與排除的資料夾。

## 主題與配色

- 介面主題：Feather（預設）、Feather Light、Islands Dark、Dark、Darcula、High Contrast、Islands Light、Light、Paper，或
  **與作業系統同步**。圖示、按鈕與捲軸的顏色都由主題決定。
- **檢視 › 外觀 › 主選單獨立一列** 讓主選單一直顯示，不收進 ☰。
- 編輯器配色：PyCharm 的內建配色、Monokai、GitHub、Solarized 等；可以從 **設定 › 外觀** 匯入 IntelliJ 的 `.icls` 檔案。
  ``Ctrl+` ``（**檢視 › 外觀 › 快速切換配置…**）會開啟快顯視窗，讓你切換主題或配色。檔案格式請參考[配色](../color-schemes.md)。
- 字型、介面縮放與縮放比例：所有尺寸都跟隨介面字型。用 `Alt+Shift+=` / `Alt+Shift+-` 縮放 IDE。

## 專注模式

**檢視 › 外觀** 提供 **切換無干擾模式**（隱藏工具視窗、工具列、狀態列、分頁與行號區，文字以右邊界寬度置中）、**切換禪模式**
（全螢幕的無干擾模式）、**切換簡報模式**（禪模式加上大字型，適合展示程式碼）與 **切換全螢幕**。再選一次同一項就回到原本的版面；
模式不會在重新啟動後保留。

**設定 › 外觀與行為 › 系統設定** 可以在系統匣顯示圖示（並可 **最小化到系統匣**）與系統通知：視窗在背景時，執行或測試結束、
長時間工作完成或除錯器暫停都會通知你，點通知會開啟對應的工具視窗。

在編輯器裡，Git 推送、更新與擷取、失敗、語言伺服器當掉、套件安裝等事件會在右下角跳出泡泡，並保存在 **檢視 › 工具視窗 › 通知**；
狀態列最右邊的鈴鐺顯示未讀數。**設定 › 外觀與行為 › 通知** 可為每個群組選擇 **泡泡通知**、**不跳出** 或 **只放進工具視窗**。

## 按鍵對應

**設定 › 按鍵對應** 列出所有動作。選取一個動作、按下新的快捷鍵再套用即可；**移除快速鍵** 會解除綁定，
**重設為預設值** 會還原 PyCharm 的按鍵。新的快捷鍵已經屬於其他動作時，編輯器會問要從那些動作 **移除**、兩邊都 **保留**
（兩個動作同時有效時 Qt 一個都不執行），還是 **取消**。快捷鍵以 `keymap/<Action>` 的形式儲存在設定檔中。

## 介面語言

內建 English、繁體中文、简体中文與日本語；外掛可以再新增其他語言，例如韓文。可在 **設定 › 一般** 或歡迎畫面中變更，
下次啟動時生效。

## 外掛

**設定 › 外掛 › 市集** 會從 [JEditorNative_Plugins](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins)
目錄安裝外掛：約 80 個外掛，涵蓋 31 種程式語言、語言伺服器整合（TypeScript、Rust、Go、C/C++ 等）、框架（Django、Flask、
FastAPI、React、Vue、Angular）、格式化與 Lint 工具（Prettier、ESLint、Stylelint）、Docker、HTTP 用戶端與配色。每個外掛的
頁面都會列出它需要的程式，這些程式需要另外安裝。

TextMate 語法與套件也可以在同一個頁面匯入。想撰寫自己的外掛，請參考[外掛格式](../plugins.md)。

## 在電腦之間搬移設定

- **檔案 › 管理 IDE 設定 › 匯出設定…** 會把外觀、編輯器、按鍵對應、語言伺服器、工具與外掛設定、即時範本與配色寫進一個
  JSON 檔案；**匯入設定…** 則把它讀回來。視窗版面、專案、直譯器、資料庫連線與提交歷史記錄絕不會包含在內。
- **設定倉庫…** 會把這個檔案保存在你複製下來的 Git 儲存庫中：**推送設定到倉庫** 與 **從倉庫拉取設定** 讓多台電腦保持一致。
  登入交由 git 處理。
- **自動同步設定** 會像 JetBrains 的 Settings Sync 一樣自動處理：啟動後不久與之後每十分鐘，編輯器會拉取倉庫；只有倉庫改過時採用
  倉庫的設定，只有這台電腦改過時推送；兩邊都改過時保留這台電腦的設定、推送並告訴你。從沒同步過的電腦會先採用倉庫的設定。
  結果顯示在狀態列。
- 匯入或同步的設定若會新增或改變編輯器要執行的程式（語言與檢查伺服器、git、終端機 Shell、JavaScript 偵錯用的 Node.js），
  會先詢問你。預設是 **保留目前的程式**，其他設定照常套用。自動同步會等你回到編輯器才詢問，同一個已拒絕的變更不會再問。

## 設定檔

所有設定都存放在 `%APPDATA%\JEditorNative\JEditorNative.ini`。以下是幾個你可能會直接編輯的鍵：

| 鍵 | 意義 |
| --- | --- |
| `lsp/<language id>` | 語言伺服器命令，例如 `lsp/python=pylsp`。依引號規則拆分參數，絕不經過 Shell。 |
| `keymap/<Action>` | 某個動作的快捷鍵；留空即解除綁定 |
| `run/interpreter` | 專案沒有指定時使用的預設 Python |
| `terminal/shell` | 預設的終端機命令，例如 `cmd.exe` |
| `format/<language id>` | 格式化工具：留空（自動）、`server`、`ruff`、`black`、`autopep8`、`yapf` 或 `plugin:<id>` |
| `python/packageManager` | `pip` 或 `uv`；留空自動選擇 |
| `newProject/environmentTool` | `auto`、`venv`、`uv`、`virtualenv` 或 `conda` |
| `assistant/backend` | AI 助理的後端：`api`、`claude`、`codex`、`gemini`、`agy` 或 `custom` |
| `assistant/command/<id>` | 該 AI 工具修改過的命令列 |
| `docker/engine` | `auto`、`docker` 或 `podman` |
| `profile/profiler` | 「執行 › 分析效能」用的分析工具 |
| `debug/nodeExecutable` | JavaScript 偵錯用的 Node.js；留空則用 `PATH` 上的 `node` |
| `todo/words`、`todo/caseSensitive` | TODO 視窗要找的字詞 |
| `ui/language` | `en`、`zh_TW`、`zh_CN`、`ja` 或外掛提供的語系；留空則跟隨系統 |
| `mcp/port` | MCP 伺服器的連接埠（預設 64342） |

| 環境變數 | 意義 |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | 改用其他資料夾存放設定、外掛與配色（可攜式安裝） |
| `JEDITOR_FONT_ENGINE=directwrite` | 改用 DirectWrite 而非 GDI，以顯示彩色表情符號（使用 GDI 顯示中日韓文字約可省下 35 MB） |
