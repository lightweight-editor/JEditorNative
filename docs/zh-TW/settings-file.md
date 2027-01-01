---
title: 設定檔與環境變數
parent: 繁體中文
nav_order: 19
---

# 設定檔與環境變數

一般設定請用 **檔案 › 設定…**（`Ctrl+Alt+S`）變更。這一頁是給要寫指令碼、在電腦之間複製設定，或要改少數沒有設定頁面的選項時看的。

## 設定放在哪裡

| 系統 | 資料夾 |
| --- | --- |
| Windows | `%APPDATA%\JEditorNative` |
| Linux 和 macOS | `~/.config/JEditorNative` |

| 名稱 | 內容 |
| --- | --- |
| `JEditorNative.ini` | 編輯器偏好和個別專案的設定，包含儲存的 MCP 權限 |
| `workflows/templates/` | [個人工作流程](agent-workflows.md)、版本和匯入摘要 |
| `workflows/runs/` | 依專案保存歷程與嘗試紀錄。重新開啟時須重填輸入並配對檢查。 |
| `workflow-shares/` | 暫存的 [MCP 步驟摘要](collaboration-ai.md#分享一個流程步驟)和各項最新回報。複製這些檔案無法取得分享權限。 |
| `snippets.json` | [你自己的即時範本](plugins.md#即時範本) |
| `plugins` | [你自己的外掛](plugins.md) |
| `colors` | [你自己的配色](color-schemes.md) |

編輯檔案前先關閉編輯器。`editor/fontSize` 這樣的鍵，就是 `[editor]` 區段裡的 `fontSize=` 那一行。

## 編輯器會啟動的程式

命令列依一般的引號規則拆成參數，絕不經過 Shell。

| 鍵 | 意義 |
| --- | --- |
| `lsp/<語言>` | 語言伺服器的指令，例如 `lsp/python=pylsp` |
| `linter/python` | 和語言伺服器一起執行的檢查工具；`none` 關閉 |
| `format/<語言>` | `server`、`ruff`、`black`、`autopep8`、`yapf` 或 `plugin:<id>`；空白表示自動選擇 |
| `run/interpreter` | 專案沒有自己的 Python 時使用的 Python |
| `terminal/shell` | 新終端機分頁的 Shell |
| `vcs/gitExecutable` | Git 程式；空白表示使用 `PATH` |
| `debug/justMyCode` | 只在自己的程式碼停下與逐步執行，預設 `true` |
| `debug/childProcesses` | 也偵錯程式啟動的 Python 子程序，預設 `true` |
| `debug/nodeExecutable` | 偵錯 JavaScript 用的 Node.js；空白表示使用 `PATH` |
| `python/packageManager` | `pip` 或 `uv`；空白表示自動選擇 |
| `newProject/environmentTool` | `auto`、`venv`、`uv`、`virtualenv` 或 `conda` |
| `docker/engine` | `auto`、`docker` 或 `podman` |

匯入或同步的設定要改變語言伺服器、檢查工具、Git 程式、Shell 或 Node.js 時，編輯器會先問你。

## AI 與補完

| 鍵 | 意義 |
| --- | --- |
| `assistant/backend` | AI 助理由誰回答：`api`、`openai`、`claude`、`codex`、`gemini`、`agy` 或 `custom` |
| `assistant/command/<backend>` | 你修改過的程式命令列 |
| `assistant/claude/model` | Claude 模型代號，不是預設的 `claude-opus-5-5` 時才有 |
| `assistant/openai/baseUrl`、`assistant/openai/model` | OpenAI 相容伺服器的位址和模型 |
| `completion/localUrl`、`completion/localModel` | 以本機模型補完時的位址和模型 |

這個檔案絕不會存放金鑰和密碼。

## 外觀與編輯器

| 鍵 | 意義 | 預設值 |
| --- | --- | --- |
| `ui/language` | `en`、`zh_TW`、`zh_CN`、`ja` 或外掛提供的語言 | 系統的語言 |
| `appearance/theme`、`appearance/colorScheme` | 主題和編輯器配色 | Feather |
| `appearance/uiScale` | 介面大小 | 系統的設定 |
| `appearance/menuBarRow` | 主選單獨立一列 | `false` |
| `editor/fontFamily`、`editor/fontSize` | 程式碼的字型 | |
| `editor/tabLimit` | 保持開啟的分頁數量 | `10` |
| `editor/rightMargin` | 右邊界線的欄位 | `120` |
| `editor/visualGuides` | 另外要畫線的欄位 | 無 |
| `editor/stickyLineLimit` | 固定在最上面的行數 | `5` |
| `editor/softWrapFiles` | 長行要自動換行的檔案 | `*.md; *.txt; *.rst; *.adoc` |
| `editor/stripTrailingSpaces` | 儲存時哪些行要移除行尾空白 | `modified` |
| `editor/semanticColors` | 依語言伺服器的判斷為名稱上色 | `true` |
| `problems/wholeProject` | 列出沒有開啟的檔案的問題。Python 語言伺服器會把整個專案留在記憶體裡。 | `false` |
| `editor/reformatOnSave` | 按 `Ctrl+S` 時格式化 | `false` |
| `editor/autoSaveOnDeactivate` | 切換到其他程式時儲存 | `true` |
| `editor/autoSaveIdleSeconds` | 閒置幾秒後也儲存；`0` 關閉 | `0` |
| `keymap/<指令>` | 指令的快捷鍵，例如 `keymap/DeleteLine=Ctrl+Y`；空白表示移除 | PyCharm 的按鍵 |

## 其他

| 鍵 | 意義 | 預設值 |
| --- | --- | --- |
| `project/openMode` | 專案開在哪裡：`ask`（詢問）、`new`（新視窗）或 `this`（目前視窗） | `ask` |
| `vcs/updateMethod` | **Git › 更新專案…** 合併提交的方式：`ff-only`、`rebase` 或 `merge` | `ff-only` |
| `vcs/commitMessageMargin` | 提交訊息的邊界線欄位 | `72` |
| `todo/words`、`todo/caseSensitive` | **TODO** 視窗收集的字詞 | `TODO`、`FIXME` |
| `updates/check` | 每天向 GitHub 查一次新版本 | `true` |
| `agents/updateApiPrices` | 顯示 **代理** 面板時，每天從 models.dev 下載公開 API 價目表 | `true` |
| `mcp/port` | [MCP 伺服器](collaboration-ai.md#mcp-伺服器)的連接埠 | `64342` |
| `plugins/repository` | 外掛市集的 Git 倉庫 | 官方的倉庫 |

## 環境變數

| 變數 | 意義 |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | 改用這個資料夾存放設定，例如做成可攜式安裝 |
| `JEDITOR_MCP_TOKEN` | [無頭模式的 HTTP 連線](collaboration-ai.md#不開啟編輯器也能使用-mcp)需要此變數。在伺服器環境設定新產生的隨機值，至少 32 個可見 ASCII 字元。請勿寫入設定檔或紀錄。 |
| `JEDITOR_FONT_ENGINE=directwrite` | 只適用於 Windows：用 DirectWrite 繪製文字，表情符號會有顏色。畫面上有中文、日文或韓文時會多用約 35 MB 記憶體。 |
| `ANTHROPIC_API_KEY`、`OPENAI_API_KEY` | [AI 助理](collaboration-ai.md#選擇由誰回答)的金鑰 |
| `JIRA_API_TOKEN`、`YOUTRACK_TOKEN` | [議題系統](tools.md#工作與情境)的權杖 |

用來自動檢查編輯器本身：

| 變數 | 意義 |
| --- | --- |
| `JEDITOR_EXIT_AFTER_MS` | 過這麼多毫秒後結束，不儲存工作階段 |
| `JEDITOR_AGENT_HOME` | 到這個資料夾找代理的紀錄，而不是你的家目錄 |
| `JEDITOR_SCREENSHOT` | 結束前把視窗畫面存到這個檔案 |
| `JEDITOR_DUMP_ACTIONS` | 把所有指令和快捷鍵寫到這個檔案 |
| `JEDITOR_PERF_SCRIPT`、`JEDITOR_PERF_REPORT` | 執行這個[效能腳本](tools.md#效能腳本)，把 JSON 報告寫到第二個檔案後結束 |
