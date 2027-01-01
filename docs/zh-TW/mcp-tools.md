---
title: MCP 工具
parent: 繁體中文
nav_order: 14.4
---

# MCP 工具與權限

[English](../mcp-tools.md) · [連接編輯器](collaboration-ai.md#mcp-伺服器) · [使用無頭模式](collaboration-ai.md#不開啟編輯器也能使用-mcp)

兩種模式提供相同的工具名稱。用 `tools/list` 查詢這次連線可用的工具與參數格式。
專案儲存的權限可降低 `--access` 指定的上限。每一級都包含上面各級的工具。

| 權限 | 工具總數 | 可執行的操作 |
| --- | ---: | --- |
| `off` | 0 | 無法呼叫工具。 |
| `read` | 17 | 預設權限。可以讀檔、查詢程式碼、回覆意見和記錄進度。查詢時可能啟動外部語言伺服器或檢查工具。 |
| `run` | 26 | 另可執行測試、啟動偵錯和執行運算式。已儲存的組態也可能執行啟動前任務。 |
| `change` | 27 | 另可在整個專案套用重新命名。 |

名稱後有問號代表選填，傳送 JSON 時請省略問號。`{}` 代表不需要參數。
檔案路徑可用專案相對路徑或專案內的絕對路徑。行號和欄號從 1 開始。
`line`、`id`、`run_id`、`frame`、`revision`、`limit`（1 至 1,000）和 `wait_seconds`（0 至 45）都使用整數。
`ready_for_review` 參數使用布林值。其餘參數使用字串，包含 `reply_revision` 和偵錯器的 `parameters`。

## 從標準輸入確認連線

在信任的專案資料夾執行 `JEditorMcp --headless --project . --access read`。
以下每一行都是一則獨立的 JSON-RPC 訊息。先送出第一行，收到請求 1 的回應再送出第二行的通知。
通知沒有回應。接著送出請求 2，確認工具清單有 `list_files` 之後，再送出請求 3。

```text
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"guide","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"list_files","arguments":{"limit":3}}}
```

`id` 為 3 的回應最多列出三個檔案。先檢查 JSON-RPC 回應是否有 `error`，再看 `result.isError` 和 `result.content` 的說明。
關閉標準輸入即可結束工作階段。

## 讀檔與導覽

這些工具需要 `read` 權限。剛啟動無頭模式時，先用 `open_file` 指定檔案，再查詢目前檔案。

| 工具 | 參數 | 用途 |
| --- | --- | --- |
| `list_files` | `filter`?、`limit`? | 列出相對路徑包含篩選文字的檔案。 |
| `search_text` | `query`、`limit`? | 在專案檔案中找出指定原文，回傳路徑和行號。 |
| `read_file` | `path` | 讀取最多 1 MiB。編輯器模式包含未存檔的修改，無頭模式從磁碟讀取 UTF-8 檔案。 |
| `open_file` | `path`、`line`? | 在編輯器開啟檔案，或在無頭工作階段選取檔案。 |
| `get_open_files` | `{}` | 列出已開啟的檔案並標明目前檔案。 |
| `get_current_editor` | `{}` | 取得目前路徑、位置和選取文字。無頭模式的選取文字一律為空。 |

在[退款練習](collaboration-ai.md#用三棵工作樹練習接手)中，把下列物件當作 `tools/call` 的 `params`。
結果會列出 `test_order.py`。

```json
{"name":"list_files","arguments":{"filter":"test_order.py","limit":10}}
```

## 查詢程式碼

這些工具需要 `read` 權限。查詢符號時，名稱要與指定行上的寫法相同。

| 工具 | 參數 | 用途 |
| --- | --- | --- |
| `get_problems` | `changed_since`?、`path`? | 檢查一個檔案，或檢查自 `last_commit`（預設）或 `last_review` 以來有變更的檔案。 |
| `get_symbols` | `path` | 列出類別、函式、變數和所在行號。 |
| `go_to_definition` | `path`、`line`、`symbol` | 依指定行上的符號名稱找出定義。 |
| `find_references` | `path`、`line`、`symbol`、`limit`? | 尋找符號的使用處，包含宣告。 |
| `preview_rename` | `path`、`line`、`symbol`、`new_name` | 預覽重新命名會影響的內容。具備 `change` 權限後，可用相同參數套用修改。 |

## 取得結果與回報進度

這些工具也需要 `read` 權限。用戶端結束後，審查回覆和工作樹的進度說明仍可保留。

| 工具 | 參數 | 用途 |
| --- | --- | --- |
| `get_test_results` | `limit`?、`run_id`?、`wait_seconds`? | 取得測試狀態和失敗案例。省略 ID 時查詢最近一次執行。 |
| `get_review_comments` | `{}` | 取得未解決的審查意見、ID 和目前位置。 |
| `resolve_review_comment` | `id`、`note`、`reply_revision`? | 回覆一則審查意見。若意見附有 `reply_revision`，回覆時必須帶回。 |
| `report_progress` | `note`、`ready_for_review`? | 在工作樹留下一行最多 200 個字的進度。設 `ready_for_review` 為 `true` 可請人審查。 |
| `get_workflow_step` | `{}` | 取得目前分享的項目與各項版次。分享必須仍然有效。 |
| `report_workflow_progress` | `share_id`、`step_id`、`version`、`attempt_id`、`item_id`、`revision`、`status`、`note`? | 回報一個分享項目的進度，供分享者核對。詳見[欄位對應](#回報一個流程項目)。 |

### 回報一個流程項目

流程負責人先在執行中的工作流程[分享一個步驟](collaboration-ai.md#分享一個流程步驟)。
分享仍有效且視窗保持開啟時，使用相同設定資料夾且能讀取同一專案的所有用戶端都看得到勾選的文字。
用戶端能看到各項版次，無法讀取其他人回報的說明。

1. 以 `{}` 呼叫 `get_workflow_step`，取回結果中的 `structuredContent` 物件。
2. 將 `share_id`、`step_id`、`version`、`attempt_id` 原樣複製到 `report_workflow_progress` 的參數。
3. 從 `items` 選取一項。把它的 `id` 填入 `item_id`，以整數帶回該項目前的 `revision`。目標的 ID 是 `@goal`。
4. 將 `status` 設為 `working`、`blocked` 或 `ready_for_review`。選填的 `note` 限一行，最多 200 個字，請勿放入機密或本機路徑。

回報成功後會收到 `item_id`、`status` 和下一個 `revision`。若沒收到回應，可以用完全相同的參數重送。
若另一人已更新該項，請先跟負責人核對，再使用新版次回報。回報不會讓驗收條件通過。
負責人須在編輯器中[驗收成果](agent-workflows.md)。

## 執行測試與偵錯

這些工具需要 `run` 權限。請選擇信任的專案。指定 `configuration` 時，請同時省略 `target` 和 `parameters`。
將執行 ID 傳給 `get_test_results`，即使後來啟動另一批測試，也能取得原來的結果。

| 工具 | 參數 | 用途 |
| --- | --- | --- |
| `run_tests` | `configuration`?、`target`? | 指定測試檔案、資料夾、pytest 節點 ID 或已存的組態。兩個參數都省略時跑整個專案。請保留回傳的執行 ID。 |
| `stop_tests` | `run_id` | 停止指定的測試。 |
| `start_debugging` | `configuration`?、`parameters`?、`stop_on`?、`target`?、`wait_seconds`? | 選擇 Python 腳本、pytest 節點或已存的組態。`stop_on` 可用 `unhandled`（預設）或 `raised`。 |
| `get_debug_state` | `frame`?、`wait_seconds`? | 取得停下原因、控制者、呼叫堆疊、變數和新輸出。框架編號從 0 起算。 |
| `debug_control` | `action`、`wait_seconds`? | 可用 `continue`、`step_over`、`step_into`、`step_out`、`pause` 或 `stop`。 |
| `evaluate` | `expression`、`frame`? | 在暫停的框架內執行 Python 運算式。運算式可能改變程式狀態。 |
| `list_breakpoints` | `{}` | 列出這個工作階段的中斷點。 |
| `set_breakpoint` | `path`、`line`、`condition`?、`log_message`? | 設定或更新中斷點。填寫 `log_message` 時，偵錯器會輸出訊息並繼續執行。 |
| `remove_breakpoint` | `path`、`line` | 刪除指定行的中斷點。 |

無頭模式在本機執行，每個工作階段各自管理中斷點。若需遠端環境或由人接手偵錯，
請[連接編輯器](collaboration-ai.md#一起偵錯)。

## 套用重新命名

這個工具需要 `change` 權限。

| 工具 | 參數 | 用途 |
| --- | --- | --- |
| `rename_symbol` | `path`、`line`、`symbol`、`new_name` | 在專案內重新命名符號。請先核對 `preview_rename` 的結果。無頭模式會修改磁碟上的檔案。 |
