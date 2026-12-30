globalThis.JEditorPromo = {
  "tours": {
    "zh-TW": {
      "chapters": [
        {
          "start": 0,
          "title": "審查與偵錯"
        },
        {
          "start": 48,
          "title": "與代理協作"
        },
        {
          "start": 96,
          "title": "編輯與導覽"
        },
        {
          "start": 144,
          "title": "重構與測試"
        },
        {
          "start": 192,
          "title": "版本控制與資料"
        },
        {
          "start": 240,
          "title": "工具與遠端開發"
        },
        {
          "start": 288,
          "title": "進階開發工具"
        },
        {
          "start": 336,
          "title": "工作樹整合實例"
        }
      ],
      "scenes": [
        {
          "start": 0,
          "title": "滿 50 元免運，怎麼多收了 5 元？",
          "keys": "Python IDE",
          "text": "用 JEditor Native 審查 AI 寫的 Python，看看哪一行算錯了運費。"
        },
        {
          "start": 6,
          "title": "這一行，少了等號",
          "keys": "Ctrl + Alt + Shift + K",
          "text": "開啟審查，對照上次看過的版本。已提交的修改也看得到。"
        },
        {
          "start": 12,
          "title": "哪一項測試沒跑？",
          "keys": "H",
          "text": "按 H 逐則看提示。這次略過的，正好是滿 50 元的測試。"
        },
        {
          "start": 18,
          "title": "還有哪些風險？",
          "keys": "M",
          "text": "留意相依套件、CI 和程式碼診斷。看完按 M，跳到下一處。"
        },
        {
          "start": 24,
          "title": "直接在這行提問",
          "keys": "C / Ctrl + Enter",
          "text": "按 C 寫下預期結果，儲存意見。按 T 貼到代理終端機，確認後再送。"
        },
        {
          "start": 30,
          "title": "重跑被略過的測試",
          "keys": "R / U",
          "text": "按 R 移除略過標記，按 U 能復原。重跑後，運費是 5 元，預期是 0。"
        },
        {
          "start": 36,
          "title": "停在計算運費這行",
          "keys": "Ctrl + F8",
          "text": "加上中斷點，選取失敗案例偵錯。看行內數值，訂單金額正好是 50。"
        },
        {
          "start": 42,
          "title": "補回等號，再跑一次",
          "keys": "pytest",
          "text": "50 元也符合免運條件。這次三項測試全都通過。"
        },
        {
          "start": 48,
          "title": "哪個代理在等我？",
          "keys": "Ctrl + Alt + Shift + A",
          "text": "看狀態、接續對話，讓做完的代理休息。用快捷鍵切到下一個等你的代理。"
        },
        {
          "start": 54,
          "title": "這次花了多少？",
          "keys": "Tokens",
          "text": "依模型、專案或日期查用量。估算費用取決於可讀取的紀錄。"
        },
        {
          "start": 60,
          "title": "各自在分支上工作",
          "keys": "Git worktree",
          "text": "讓代理在不同工作樹開工。比對修改，挑出要帶回編輯器的段落。"
        },
        {
          "start": 66,
          "title": "把失敗案例交給代理",
          "keys": "pytest",
          "text": "把意見和失敗測試放進草稿。貼入前先存檢查點，方便回頭比對。"
        },
        {
          "start": 72,
          "title": "先分工，再一起驗收",
          "keys": "Work plan",
          "text": "約定修改範圍、先後順序與驗收條件。交接後逐項追問，再整合重驗。"
        },
        {
          "start": 78,
          "title": "由你決定代理權限",
          "keys": "MCP",
          "text": "各專案分開設定。可讓代理讀取、跑測試、共用偵錯或修改檔案。"
        },
        {
          "start": 84,
          "title": "帶著檔案問問題",
          "keys": "AI Assistant",
          "text": "用雲端或本機模型聊天、補完一行。Claude API 代理模式讓你逐項核准。"
        },
        {
          "start": 90,
          "title": "兩個人改同一份檔案",
          "keys": "Code With Me",
          "text": "把邀請碼交給同一網路的夥伴。一起編輯時，來賓可另存自己的副本。"
        },
        {
          "start": 96,
          "title": "為專案選好 Python",
          "keys": ".venv",
          "text": "建立專案、選直譯器與虛擬環境。安裝或更新套件前，先確認環境。"
        },
        {
          "start": 102,
          "title": "檔名只記得一半？",
          "keys": "Shift Shift",
          "text": "連按兩下 Shift 搜尋檔案、符號、指令與代理。也能直接跳到行號。"
        },
        {
          "start": 108,
          "title": "這個檔案有哪些測試？",
          "keys": "Ctrl + F12",
          "text": "用檔案結構跳到函式。開啟書籤，或回到最近編輯過的位置。"
        },
        {
          "start": 114,
          "title": "誰會呼叫這個函式？",
          "keys": "Ctrl + B / Alt + F7",
          "text": "跳到宣告，列出所有使用處。沿著呼叫與類別階層往回查。"
        },
        {
          "start": 120,
          "title": "在整個專案找寫法",
          "keys": "Ctrl + Shift + F",
          "text": "用正規表示式尋找與取代文字。想比對程式碼形狀，改用結構化搜尋。"
        },
        {
          "start": 126,
          "title": "接著可以輸入什麼？",
          "keys": "Ctrl + Space",
          "text": "從補全清單挑選成員，查參數和文件。行內提示也會標出型別。"
        },
        {
          "start": 132,
          "title": "一次改好幾行",
          "keys": "Alt + Shift",
          "text": "按住 Alt 和 Shift 點選多處。每個游標都會輸入相同的內容。"
        },
        {
          "start": 138,
          "title": "少打幾次重複的程式碼",
          "keys": "Tab",
          "text": "用即時範本展開縮寫，或在運算式後輸入 .print 再按 Tab。"
        },
        {
          "start": 144,
          "title": "把測試放在程式旁邊",
          "keys": "Ctrl + Shift + F12",
          "text": "分割分頁，用快捷鍵收起工具視窗。也能摺疊程式碼、開縮圖和固定行。"
        },
        {
          "start": 150,
          "title": "找回剛才那段程式碼",
          "keys": "Local History",
          "text": "從本機歷程還原存過的版本。用草稿試寫，錄製巨集重播操作。"
        },
        {
          "start": 156,
          "title": "在出錯的地方修正",
          "keys": "Alt + Enter",
          "text": "按 F2 跳到問題，Alt + Enter 看修正。用 Ruff 檢查與格式化，再整理匯入。"
        },
        {
          "start": 162,
          "title": "改名之前先看影響",
          "keys": "Shift + F6",
          "text": "重新命名、改簽章、擷取或搬移函式。預覽要動的檔案，也能內聯或安全刪除。"
        },
        {
          "start": 168,
          "title": "記住每次怎麼啟動",
          "keys": "Shift + F10",
          "text": "儲存參數與環境，或匯入 PyCharm 組態。支援 Django、Flask 和 FastAPI。"
        },
        {
          "start": 174,
          "title": "逐行走過函式",
          "keys": "F8 / F7 / Shift + F8",
          "text": "跨過、進入或離開函式。查看堆疊、監看變數，或在停點計算運算式。"
        },
        {
          "start": 180,
          "title": "單獨跑就不會錯？",
          "keys": "pytest + unittest",
          "text": "保留 pytest 的執行順序，縮短重現步驟。逐案比對，再換組態重驗。"
        },
        {
          "start": 186,
          "title": "哪些行沒跑過？",
          "keys": "Ctrl + Alt + F6",
          "text": "比較涵蓋範圍，用 cProfile 找耗時處。用基準測試比較多次執行結果。"
        },
        {
          "start": 192,
          "title": "只提交挑過的修改",
          "keys": "Ctrl + K",
          "text": "並排看差異，逐段選擇提交或還原。其他工作先移到不同的變更清單。"
        },
        {
          "start": 198,
          "title": "沿著分支查歷史",
          "keys": "Alt + 9",
          "text": "用 Blame 查一行的來歷。挑出特定提交，或用互動式 rebase 重排順序。"
        },
        {
          "start": 204,
          "title": "兩邊都改了同一行",
          "keys": "F7",
          "text": "三方合併逐處解決衝突。臨時要切換工作，可用 stash 或擱置變更。"
        },
        {
          "start": 210,
          "title": "從議題開始工作",
          "keys": "Alt + Shift + N",
          "text": "連接 Jira、YouTrack、GitHub 或 GitLab。儲存情境，切換時重開同一批檔案。"
        },
        {
          "start": 216,
          "title": "推送後請同事審查",
          "keys": "Ctrl + Shift + K",
          "text": "管理 Git 子模組，送出 GitHub PR 或 GitLab 合併請求。"
        },
        {
          "start": 222,
          "title": "試跑一段程式",
          "keys": "Alt + F12 / Alt + Shift + E",
          "text": "開啟多個終端機分頁，或把選取的程式送到 Python 主控台，檢視變數和陣列。"
        },
        {
          "start": 228,
          "title": "在筆記本驗算運費",
          "keys": "Shift + Enter",
          "text": "接上 Jupyter 核心，逐格執行。檢視表格、圖形與互動元件。"
        },
        {
          "start": 234,
          "title": "從訂單資料查運費",
          "keys": "SQL",
          "text": "查詢預設唯讀。看資料表關聯、匯出 CSV。支援 SQLite、PostgreSQL 與 MySQL 等。"
        },
        {
          "start": 240,
          "title": "把請求存在專案裡",
          "keys": "Ctrl + Enter",
          "text": "在 .http 檔送出請求，沿用回應值。用 JSONPath 找出要看的欄位。"
        },
        {
          "start": 246,
          "title": "圈出網頁上要改的地方",
          "keys": "Ctrl + Shift + C",
          "text": "在內建瀏覽器選取元素，寫下意見。檢查選擇器與樣式後交給代理。"
        },
        {
          "start": 252,
          "title": "並排預覽說明文件",
          "keys": "Ctrl + Alt + Q",
          "text": "編寫 Markdown、檢視圖片與影音。也能畫類別圖或把 CSV 畫成圖表。"
        },
        {
          "start": 258,
          "title": "在遠端主機工作",
          "keys": "SSH + SFTP",
          "text": "同步專案、開遠端終端機，執行與偵錯。也能把檔案部署到指定的主機。"
        },
        {
          "start": 264,
          "title": "在容器裡重建環境",
          "keys": "Docker + Podman",
          "text": "從 Dev Container 開啟專案。在服務視窗管理容器、映像與 Compose。"
        },
        {
          "start": 270,
          "title": "把程式帶到開發板",
          "keys": "Raspberry Pi + USB",
          "text": "用 SSH 偵錯 Raspberry Pi，或透過 USB 上傳 MicroPython，開啟 REPL。"
        },
        {
          "start": 276,
          "title": "調成習慣的編輯環境",
          "keys": "Ctrl + Alt + S",
          "text": "九種主題、四種介面語言、自訂快捷鍵。匯入 PyCharm 配色，從市集安裝外掛。"
        },
        {
          "start": 282,
          "title": "換電腦也用同一套設定",
          "keys": "JSON + Git",
          "text": "用 JSON 匯出偏好，或用私人 Git 倉庫同步。專案與直譯器留在各自的電腦上。"
        },
        {
          "start": 288,
          "title": "不記得按鍵也能開始",
          "keys": "Ctrl + Shift + A",
          "text": "用名稱搜尋指令，跟著五堂互動課練習。Windows 也能加上檔案總管右鍵選單。"
        },
        {
          "start": 294,
          "title": "比較兩份專案",
          "keys": ".editorconfig",
          "text": "並排比較檔案、資料夾或剪貼簿內容。可調整編碼、換行與縮排規則。"
        },
        {
          "start": 300,
          "title": "產生方法骨架",
          "keys": "Alt + Insert",
          "text": "覆寫或實作父類別的方法。收集 TODO，從問題清單跳到錯誤。"
        },
        {
          "start": 306,
          "title": "依語言選工具",
          "keys": "LSP",
          "text": "封裝版內附 Python 語言伺服器 ty。從市集新增語言，或匯入 TextMate 語法。"
        },
        {
          "start": 312,
          "title": "追查網址對應的程式",
          "keys": "FastAPI / Flask / Django",
          "text": "端點視窗整理路由，跨檔追蹤前綴。也能執行 Django 管理指令。"
        },
        {
          "start": 318,
          "title": "只在特定情況停下來",
          "keys": "Ctrl + Shift + F8",
          "text": "設定條件、次數或例外中斷點。也能只記錄訊息，讓程式繼續跑。"
        },
        {
          "start": 324,
          "title": "偵錯執行中的程式",
          "keys": "Ctrl + Alt + F5",
          "text": "附加到已啟用 debugpy 的程序。偵錯 JavaScript 可用 Node.js 或 Chrome。"
        },
        {
          "start": 330,
          "title": "測量編輯器的反應時間",
          "keys": "Run Anything",
          "text": "連按兩下 Ctrl 可執行指令。從說明選單執行效能腳本，查看各步驟的耗時與記憶體。"
        },
        {
          "start": 336,
          "title": "換一筆訂單，幣別錯了",
          "keys": "Git worktree",
          "text": "用原始碼裡的腳本建立三棵工作樹。分別修改快取、補測試，再整合驗收。"
        },
        {
          "start": 342,
          "title": "為什麼單跑退款會過？",
          "keys": "pytest",
          "text": "先跑換幣，再跑退款。這次本該退台幣，讀到的卻是上一位顧客的日圓。"
        },
        {
          "start": 348,
          "title": "留下能重現的順序",
          "keys": "test_order.py",
          "text": "比較試跑紀錄，縮短前置步驟。依順序偵錯，在指定步驟核對變數。"
        },
        {
          "start": 354,
          "title": "把順序一起交接",
          "keys": "handoff.json + sequence.json",
          "text": "配對交接檔和順序檔，確認後在本機試跑。逐項回覆，對照雙方最先出現差異的步驟。"
        },
        {
          "start": 360,
          "title": "先確認誰能改哪裡",
          "keys": "billing.py + test_order.py",
          "text": "核對共用與受保護的路徑。移交分工時，確認修改範圍，追蹤尚未回答的問題。"
        },
        {
          "start": 366,
          "title": "挑出兩邊需要的段落",
          "keys": "Git / worktrees",
          "text": "比對工作樹的 Python 呼叫與參數。預覽後帶入選定段落，每個檔案可各自復原。"
        },
        {
          "start": 372,
          "title": "修正後，照原順序重跑",
          "keys": "pytest / integration",
          "text": "先確認換幣不再影響退款，再跑完整組態。核對下游修改與驗收條件。"
        },
        {
          "start": 378,
          "title": "換你的專案試試",
          "keys": "MIT",
          "text": "開啟專案，按 Ctrl + Alt + Shift + K，看看上次審查後改了什麼。片尾的 QR Code 可開啟最新版下載頁。"
        }
      ]
    },
    "en": {
      "chapters": [
        {
          "start": 0,
          "title": "Review and debug"
        },
        {
          "start": 48,
          "title": "Work with agents"
        },
        {
          "start": 96,
          "title": "Edit and navigate"
        },
        {
          "start": 144,
          "title": "Refactor and test"
        },
        {
          "start": 192,
          "title": "Git and data"
        },
        {
          "start": 240,
          "title": "Tools and remote work"
        },
        {
          "start": 288,
          "title": "Advanced tools"
        },
        {
          "start": 336,
          "title": "Worktree rehearsal"
        }
      ],
      "scenes": [
        {
          "start": 0,
          "title": "Free shipping. Why the $5 fee?",
          "keys": "Python IDE",
          "text": "Review an AI edit in JEditor Native. Find out what happened to a $50 order."
        },
        {
          "start": 6,
          "title": "A missing equals sign",
          "keys": "Ctrl + Alt + Shift + K",
          "text": "Compare against your last review. Even committed edits appear here."
        },
        {
          "start": 12,
          "title": "A skipped test",
          "keys": "H",
          "text": "Press H to visit each hint. This test checked the exact shipping threshold."
        },
        {
          "start": 18,
          "title": "What else changed?",
          "keys": "M",
          "text": "Check dependencies, CI and diagnostics. Press M to mark a change as reviewed."
        },
        {
          "start": 24,
          "title": "Leave an inline comment",
          "keys": "C / Ctrl + Enter",
          "text": "Press C and save your comment. Press T to paste it in the agent terminal."
        },
        {
          "start": 30,
          "title": "Run the missing test",
          "keys": "R / U",
          "text": "Press R to revert the skip. U undoes it. Run again. Expected $0, got $5."
        },
        {
          "start": 36,
          "title": "Pause on the rule",
          "keys": "Ctrl + F8",
          "text": "Set a breakpoint and debug the failure. The inline value shows exactly $50."
        },
        {
          "start": 42,
          "title": "Include $50 again",
          "keys": "pytest",
          "text": "Restore the equals sign and run again. All three tests pass."
        },
        {
          "start": 48,
          "title": "Who needs you?",
          "keys": "Ctrl + Alt + Shift + A",
          "text": "Resume a chat or put idle agents to sleep. Jump to the next agent waiting for you."
        },
        {
          "start": 54,
          "title": "Check the cost",
          "keys": "Tokens",
          "text": "Filter usage by model, project or day. Estimates depend on available logs."
        },
        {
          "start": 60,
          "title": "Give each job a branch",
          "keys": "Git worktree",
          "text": "Start agents in separate worktrees. Compare changes and take selected hunks."
        },
        {
          "start": 66,
          "title": "Hand off a failure",
          "keys": "pytest",
          "text": "Combine comments and tests in a draft. Save a checkpoint before pasting."
        },
        {
          "start": 72,
          "title": "Divide the work",
          "keys": "Work plan",
          "text": "Set scope, dependencies and checks. Follow up and retest the combined result."
        },
        {
          "start": 78,
          "title": "Set project permissions",
          "keys": "MCP",
          "text": "Decide whether MCP clients can read, run tests, share a debugger or edit."
        },
        {
          "start": 84,
          "title": "Ask about this file",
          "keys": "AI Assistant",
          "text": "Use hosted or local chat and completion. Approve each edit in Claude API agent mode."
        },
        {
          "start": 90,
          "title": "Edit a file together",
          "keys": "Code With Me",
          "text": "Invite someone on your local network. Guests can save their own copy."
        },
        {
          "start": 96,
          "title": "Choose your Python",
          "keys": ".venv",
          "text": "Create a project and pick an interpreter. Check the environment before installing."
        },
        {
          "start": 102,
          "title": "Find a file by part of its name",
          "keys": "Shift Shift",
          "text": "Press Shift twice to find files, symbols, actions and agents. Jump to a line."
        },
        {
          "start": 108,
          "title": "Map the file",
          "keys": "Ctrl + F12",
          "text": "Jump to a function with File Structure. Return via bookmarks or recent edits."
        },
        {
          "start": 114,
          "title": "Trace a call",
          "keys": "Ctrl + B / Alt + F7",
          "text": "Visit the declaration and find usages. Explore call and type hierarchies."
        },
        {
          "start": 120,
          "title": "Search across files",
          "keys": "Ctrl + Shift + F",
          "text": "Find and replace with regular expressions. Use structural search to match code patterns."
        },
        {
          "start": 126,
          "title": "Complete the expression",
          "keys": "Ctrl + Space",
          "text": "Pick a member and look up its parameters. Read docs and inline type hints."
        },
        {
          "start": 132,
          "title": "Type on several lines",
          "keys": "Alt + Shift",
          "text": "Hold Alt and Shift, then click to add carets. Type the same change at each one."
        },
        {
          "start": 138,
          "title": "Expand a template",
          "keys": "Tab",
          "text": "Use a live template or add .print after an expression and press Tab."
        },
        {
          "start": 144,
          "title": "Keep the test in sight",
          "keys": "Ctrl + Shift + F12",
          "text": "Split tabs and hide tool windows. Fold code, turn on sticky lines or open the minimap."
        },
        {
          "start": 150,
          "title": "Recover a saved edit",
          "keys": "Local History",
          "text": "Restore a version from Local History. Try scratch files and record macros."
        },
        {
          "start": 156,
          "title": "Fix a problem in place",
          "keys": "Alt + Enter",
          "text": "F2 jumps to the next issue. See quick fixes, format with Ruff and optimize imports."
        },
        {
          "start": 162,
          "title": "Preview a refactor",
          "keys": "Shift + F6",
          "text": "Rename, change signatures, extract or move. Preview the files before you apply changes."
        },
        {
          "start": 168,
          "title": "Save a run configuration",
          "keys": "Shift + F10",
          "text": "Import PyCharm run configurations. Run Django, Flask or FastAPI projects."
        },
        {
          "start": 174,
          "title": "Step through the code",
          "keys": "F8 / F7 / Shift + F8",
          "text": "Step over, into or out of a function. Inspect frames, watches and expressions."
        },
        {
          "start": 180,
          "title": "Only fails in a suite?",
          "keys": "pytest + unittest",
          "text": "Replay pytest cases in order. Trim the list, compare results and rerun across configs."
        },
        {
          "start": 186,
          "title": "Which lines ran?",
          "keys": "Ctrl + Alt + F6",
          "text": "Compare coverage, profile with cProfile and benchmark repeated runs."
        },
        {
          "start": 192,
          "title": "Choose what to commit",
          "keys": "Ctrl + K",
          "text": "Compare side by side. Commit or undo hunks. Move unrelated edits to another changelist."
        },
        {
          "start": 198,
          "title": "Follow a branch",
          "keys": "Alt + 9",
          "text": "Use blame to trace a line. Cherry-pick a commit or reorder commits with interactive rebase."
        },
        {
          "start": 204,
          "title": "Resolve a conflict",
          "keys": "F7",
          "text": "Use a three-way merge and visit each conflict. Set work aside with stash or the shelf."
        },
        {
          "start": 210,
          "title": "Start with an issue",
          "keys": "Alt + Shift + N",
          "text": "Connect Jira, YouTrack, GitHub or GitLab. Save a context to reopen the same files."
        },
        {
          "start": 216,
          "title": "Ask for a review",
          "keys": "Ctrl + Shift + K",
          "text": "Manage submodules. Create or inspect GitHub pull requests and GitLab merge requests."
        },
        {
          "start": 222,
          "title": "Try a few lines",
          "keys": "Alt + F12 / Alt + Shift + E",
          "text": "Open terminal tabs or send a selection to the Python console. Inspect arrays and variables."
        },
        {
          "start": 228,
          "title": "Check a notebook",
          "keys": "Shift + Enter",
          "text": "Connect a Jupyter kernel. Run cells and inspect tables, plots and interactive widgets."
        },
        {
          "start": 234,
          "title": "Query the orders",
          "keys": "SQL",
          "text": "Start read-only. View relations and export CSV. Use SQLite, PostgreSQL, MySQL or MariaDB."
        },
        {
          "start": 240,
          "title": "Save an HTTP request",
          "keys": "Ctrl + Enter",
          "text": "Run an HTTP request and reuse response data. Find fields with JSONPath."
        },
        {
          "start": 246,
          "title": "Point to a page element",
          "keys": "Ctrl + Shift + C",
          "text": "Select an element in the built-in browser. Check the selector and styles before sending."
        },
        {
          "start": 252,
          "title": "Preview your notes",
          "keys": "Ctrl + Alt + Q",
          "text": "View Markdown, images and media. Draw class diagrams or chart a CSV file."
        },
        {
          "start": 258,
          "title": "Work over SSH",
          "keys": "SSH + SFTP",
          "text": "Sync a project, open a remote terminal, run and debug. Deploy files to a host."
        },
        {
          "start": 264,
          "title": "Rebuild a dev container",
          "keys": "Docker + Podman",
          "text": "Open the project in its dev container. Manage containers, images and Compose."
        },
        {
          "start": 270,
          "title": "Take it to a board",
          "keys": "Raspberry Pi + USB",
          "text": "Debug on a Raspberry Pi over SSH. Upload MicroPython over USB and open a REPL."
        },
        {
          "start": 276,
          "title": "Set up your workspace",
          "keys": "Ctrl + Alt + S",
          "text": "Nine themes, four UI languages and custom keys. Import PyCharm colors and browse plugins."
        },
        {
          "start": 282,
          "title": "Take your settings along",
          "keys": "JSON + Git",
          "text": "Export preferences to JSON or sync via Git. Projects and interpreters stay local."
        },
        {
          "start": 288,
          "title": "Find a command by name",
          "keys": "Ctrl + Shift + A",
          "text": "Try five interactive lessons. On Windows, add the editor to the Explorer menu."
        },
        {
          "start": 294,
          "title": "Compare two copies",
          "keys": ".editorconfig",
          "text": "Compare files, folders or clipboard text. Check encoding, line endings and indentation."
        },
        {
          "start": 300,
          "title": "Generate methods",
          "keys": "Alt + Insert",
          "text": "Override or implement inherited methods. Collect TODOs and jump to reported issues."
        },
        {
          "start": 306,
          "title": "Choose language tools",
          "keys": "LSP",
          "text": "The app ships with ty for Python. Install plugins or import TextMate grammars."
        },
        {
          "start": 312,
          "title": "Trace an API route",
          "keys": "FastAPI / Flask / Django",
          "text": "Trace route prefixes across files. Run Django management commands too."
        },
        {
          "start": 318,
          "title": "Pause only when needed",
          "keys": "Ctrl + Shift + F8",
          "text": "Set conditions, hit counts or exception breaks. Log a message without stopping the program."
        },
        {
          "start": 324,
          "title": "Attach to a running app",
          "keys": "Ctrl + Alt + F5",
          "text": "Attach to Python with debugpy. Debug JavaScript in Node.js or Chrome."
        },
        {
          "start": 330,
          "title": "Measure editor actions",
          "keys": "Run Anything",
          "text": "Press Ctrl twice to run a command. Use Help to time editor steps with a performance script."
        },
        {
          "start": 336,
          "title": "Try three Git worktrees",
          "keys": "Git worktree",
          "text": "Create three worktrees with the source script. Separate the fix, its tests and integration."
        },
        {
          "start": 342,
          "title": "Why does it pass alone?",
          "keys": "pytest",
          "text": "Run the currency test before the refund. The refund picks up JPY instead of TWD."
        },
        {
          "start": 348,
          "title": "Save a failing sequence",
          "keys": "test_order.py",
          "text": "Compare trials and remove unneeded steps. Debug in order and check a value at a step."
        },
        {
          "start": 354,
          "title": "Share the test order",
          "keys": "handoff.json + sequence.json",
          "text": "Pair the handoff and sequence files. Run locally and find the first difference."
        },
        {
          "start": 360,
          "title": "Check overlapping edits",
          "keys": "billing.py + test_order.py",
          "text": "Review shared and protected paths. Reassign work and track open questions."
        },
        {
          "start": 366,
          "title": "Bring the fixes together",
          "keys": "Git / worktrees",
          "text": "Check calls across trees and preview hunks. Apply the selection with one undo per file."
        },
        {
          "start": 372,
          "title": "Repeat the original order",
          "keys": "pytest / integration",
          "text": "Replay the sequence and run the full suite. Check downstream edits and acceptance criteria."
        },
        {
          "start": 378,
          "title": "Try it on your project",
          "keys": "MIT",
          "text": "Open a project. Press Ctrl + Alt + Shift + K to review changes since your last pass. The last frame links to the latest release."
        }
      ]
    },
    "zh-CN": {
      "chapters": [
        {
          "start": 0,
          "title": "审查与调试"
        },
        {
          "start": 48,
          "title": "与代理协作"
        },
        {
          "start": 96,
          "title": "编辑与导航"
        },
        {
          "start": 144,
          "title": "重构与测试"
        },
        {
          "start": 192,
          "title": "版本控制与数据"
        },
        {
          "start": 240,
          "title": "工具与远程开发"
        },
        {
          "start": 288,
          "title": "高级开发工具"
        },
        {
          "start": 336,
          "title": "工作树集成实例"
        }
      ],
      "scenes": [
        {
          "start": 0,
          "title": "满 50 元免运费，怎么多收了 5 元？",
          "keys": "Python IDE",
          "text": "用 JEditor Native 审查 AI 写的 Python，看看哪一行算错了运费。"
        },
        {
          "start": 6,
          "title": "这一行，少了等号",
          "keys": "Ctrl + Alt + Shift + K",
          "text": "打开审查，对比上次看过的版本。已提交的修改也看得到。"
        },
        {
          "start": 12,
          "title": "哪一项测试没跑？",
          "keys": "H",
          "text": "按 H 逐条看提示。这次跳过的，正好是满 50 元的测试。"
        },
        {
          "start": 18,
          "title": "还有哪些风险？",
          "keys": "M",
          "text": "留意依赖包、CI 和代码诊断。看完按 M，跳到下一处。"
        },
        {
          "start": 24,
          "title": "直接在这行提问",
          "keys": "C / Ctrl + Enter",
          "text": "按 C 写下预期结果，保存意见。按 T 粘贴到代理终端，确认后再发送。"
        },
        {
          "start": 30,
          "title": "重新运行被跳过的测试",
          "keys": "R / U",
          "text": "按 R 移除跳过标记，按 U 能撤销。重新运行后，运费是 5 元，预期是 0。"
        },
        {
          "start": 36,
          "title": "停在计算运费这行",
          "keys": "Ctrl + F8",
          "text": "加上断点，选中失败用例调试。看行内数值，订单金额正好是 50。"
        },
        {
          "start": 42,
          "title": "补回等号，再跑一次",
          "keys": "pytest",
          "text": "50 元也符合免运费条件。这次三项测试全都通过。"
        },
        {
          "start": 48,
          "title": "哪个代理在等我？",
          "keys": "Ctrl + Alt + Shift + A",
          "text": "看状态、继续对话，让做完的代理休息。用快捷键切到下一个等你的代理。"
        },
        {
          "start": 54,
          "title": "这次花了多少？",
          "keys": "Tokens",
          "text": "依模型、项目或日期查用量。估算费用取决于可读取的记录。"
        },
        {
          "start": 60,
          "title": "各自在分支上工作",
          "keys": "Git worktree",
          "text": "让代理在不同工作树开工。对比修改，挑出要带回编辑器的改动。"
        },
        {
          "start": 66,
          "title": "把失败用例交给代理",
          "keys": "pytest",
          "text": "把意见和失败测试放进草稿。粘贴前先存检查点，方便回头对比。"
        },
        {
          "start": 72,
          "title": "先分工，再一起验收",
          "keys": "Work plan",
          "text": "约定修改范围、先后顺序与验收条件。交接后逐项追问，再集成重新测试。"
        },
        {
          "start": 78,
          "title": "由你决定代理权限",
          "keys": "MCP",
          "text": "各项目分开设置。可让代理读取、运行测试、共享调试会话或修改文件。"
        },
        {
          "start": 84,
          "title": "带着文件问问题",
          "keys": "AI Assistant",
          "text": "用云端或本地模型聊天、补全一行。Claude API 代理模式让你逐项批准。"
        },
        {
          "start": 90,
          "title": "两个人改同一份文件",
          "keys": "Code With Me",
          "text": "把邀请码交给同一网络的伙伴。一起编辑时，访客可另存自己的副本。"
        },
        {
          "start": 96,
          "title": "为项目选好 Python",
          "keys": ".venv",
          "text": "创建项目、选解释器与虚拟环境。安装或更新包前，先确认环境。"
        },
        {
          "start": 102,
          "title": "文件名只记得一半？",
          "keys": "Shift Shift",
          "text": "连按两下 Shift 搜索文件、符号、命令与代理。也能直接跳到行号。"
        },
        {
          "start": 108,
          "title": "这个文件有哪些测试？",
          "keys": "Ctrl + F12",
          "text": "用文件结构跳到函数。打开书签，或回到最近编辑过的位置。"
        },
        {
          "start": 114,
          "title": "谁会调用这个函数？",
          "keys": "Ctrl + B / Alt + F7",
          "text": "跳到声明，列出所有用法。沿着调用与类层次结构往回查。"
        },
        {
          "start": 120,
          "title": "在整个项目找写法",
          "keys": "Ctrl + Shift + F",
          "text": "用正则表达式查找和替换文本。要匹配代码结构，改用结构化搜索。"
        },
        {
          "start": 126,
          "title": "接着可以输入什么？",
          "keys": "Ctrl + Space",
          "text": "从补全列表挑选成员，查参数和文档。行内提示也会标出类型。"
        },
        {
          "start": 132,
          "title": "一次改好几行",
          "keys": "Alt + Shift",
          "text": "按住 Alt 和 Shift 点击多处。每个光标都会输入相同的内容。"
        },
        {
          "start": 138,
          "title": "少打几次重复的代码",
          "keys": "Tab",
          "text": "用实时模板展开缩写，或在表达式后输入 .print 再按 Tab。"
        },
        {
          "start": 144,
          "title": "把测试放在程序旁边",
          "keys": "Ctrl + Shift + F12",
          "text": "分屏显示，用快捷键收起工具窗口。也能折叠代码、打开小地图和固定行。"
        },
        {
          "start": 150,
          "title": "找回刚才那段代码",
          "keys": "Local History",
          "text": "从本地历史记录还原存过的版本。用草稿试写，录制宏回放操作。"
        },
        {
          "start": 156,
          "title": "在出错的地方修正",
          "keys": "Alt + Enter",
          "text": "按 F2 跳到问题，Alt + Enter 看修正。用 Ruff 检查与格式化，再整理导入。"
        },
        {
          "start": 162,
          "title": "改名之前先看影响",
          "keys": "Shift + F6",
          "text": "重命名、改签名、提取或移动函数。预览要动的文件，也能内联或安全删除。"
        },
        {
          "start": 168,
          "title": "记住每次怎么启动",
          "keys": "Shift + F10",
          "text": "保存参数与环境，或导入 PyCharm 配置。支持 Django、Flask 和 FastAPI。"
        },
        {
          "start": 174,
          "title": "逐行调试函数",
          "keys": "F8 / F7 / Shift + F8",
          "text": "单步跳过、进入或跳出函数。查看堆栈、监视变量，或在暂停处计算表达式。"
        },
        {
          "start": 180,
          "title": "单独跑就不会错？",
          "keys": "pytest + unittest",
          "text": "保留 pytest 的运行顺序，缩短重现步骤。逐案对比，再换配置重新测试。"
        },
        {
          "start": 186,
          "title": "哪些行没跑过？",
          "keys": "Ctrl + Alt + F6",
          "text": "比较覆盖率，用 cProfile 找耗时处。用基准测试比较多次运行结果。"
        },
        {
          "start": 192,
          "title": "只提交挑过的修改",
          "keys": "Ctrl + K",
          "text": "并排看差异，逐段选择提交或还原。其他工作先移到不同的更改列表。"
        },
        {
          "start": 198,
          "title": "沿着分支查历史",
          "keys": "Alt + 9",
          "text": "用 Blame 查一行的来历。挑出特定提交，或用交互式 rebase 重排顺序。"
        },
        {
          "start": 204,
          "title": "两边都改了同一行",
          "keys": "F7",
          "text": "三方合并逐处解决冲突。临时要切换工作，可用 stash 或搁置更改。"
        },
        {
          "start": 210,
          "title": "从议题开始工作",
          "keys": "Alt + Shift + N",
          "text": "连接 Jira、YouTrack、GitHub 或 GitLab。保存上下文，切换时重开同一批文件。"
        },
        {
          "start": 216,
          "title": "推送后请同事审查",
          "keys": "Ctrl + Shift + K",
          "text": "管理 Git 子模块，创建 GitHub PR 或 GitLab 合并请求。"
        },
        {
          "start": 222,
          "title": "试跑一段程序",
          "keys": "Alt + F12 / Alt + Shift + E",
          "text": "打开多个终端标签页，或把选中的程序送到 Python 控制台，查看变量和数组。"
        },
        {
          "start": 228,
          "title": "在笔记本验算运费",
          "keys": "Shift + Enter",
          "text": "连接 Jupyter 内核，按单元格运行。查看表格、图表与交互组件。"
        },
        {
          "start": 234,
          "title": "从订单数据查运费",
          "keys": "SQL",
          "text": "查询默认只读。看数据表关联、导出 CSV。支持 SQLite、PostgreSQL 与 MySQL 等。"
        },
        {
          "start": 240,
          "title": "把请求存在项目里",
          "keys": "Ctrl + Enter",
          "text": "在 .http 文件中发送请求，沿用响应值。用 JSONPath 找出要看的字段。"
        },
        {
          "start": 246,
          "title": "圈出网页上要改的地方",
          "keys": "Ctrl + Shift + C",
          "text": "在内置浏览器选中元素，写下意见。检查选择器与样式后交给代理。"
        },
        {
          "start": 252,
          "title": "并排预览文档",
          "keys": "Ctrl + Alt + Q",
          "text": "编写 Markdown、查看图片与音视频。也能画类图或把 CSV 画成图表。"
        },
        {
          "start": 258,
          "title": "在远程主机工作",
          "keys": "SSH + SFTP",
          "text": "同步项目、开远程终端，运行与调试。也能把文件部署到指定的主机。"
        },
        {
          "start": 264,
          "title": "在容器里重建环境",
          "keys": "Docker + Podman",
          "text": "从 Dev Container 打开项目。在服务窗口管理容器、镜像与 Compose。"
        },
        {
          "start": 270,
          "title": "把程序带到开发板",
          "keys": "Raspberry Pi + USB",
          "text": "用 SSH 调试 Raspberry Pi，或通过 USB 上传 MicroPython，打开 REPL。"
        },
        {
          "start": 276,
          "title": "调成习惯的编辑环境",
          "keys": "Ctrl + Alt + S",
          "text": "九种主题、四种界面语言、自定义快捷键。导入 PyCharm 配色，从市场安装插件。"
        },
        {
          "start": 282,
          "title": "换电脑也用同一套设置",
          "keys": "JSON + Git",
          "text": "用 JSON 导出设置，或用私有 Git 仓库同步。项目与解释器留在各自的电脑上。"
        },
        {
          "start": 288,
          "title": "不记得按键也能开始",
          "keys": "Ctrl + Shift + A",
          "text": "按名称搜索命令，跟着五堂互动课练习。Windows 也能加上资源管理器右键菜单。"
        },
        {
          "start": 294,
          "title": "比较两份项目",
          "keys": ".editorconfig",
          "text": "并排比较文件、文件夹或剪贴板内容。可调整编码、换行与缩进规则。"
        },
        {
          "start": 300,
          "title": "生成方法骨架",
          "keys": "Alt + Insert",
          "text": "重写或实现父类的方法。收集 TODO，从问题列表跳到错误。"
        },
        {
          "start": 306,
          "title": "依语言选工具",
          "keys": "LSP",
          "text": "安装包自带 Python 语言服务器 ty。从市场新增语言，或导入 TextMate 语法。"
        },
        {
          "start": 312,
          "title": "查找网址对应的程序",
          "keys": "FastAPI / Flask / Django",
          "text": "端点窗口整理路由，跨文件跟踪前缀。也能运行 Django 管理命令。"
        },
        {
          "start": 318,
          "title": "只在特定情况停下来",
          "keys": "Ctrl + Shift + F8",
          "text": "设置条件、次数或异常断点。也能只记录消息，让程序继续跑。"
        },
        {
          "start": 324,
          "title": "调试运行中的程序",
          "keys": "Ctrl + Alt + F5",
          "text": "附加到已启用 debugpy 的程序。调试 JavaScript 可用 Node.js 或 Chrome。"
        },
        {
          "start": 330,
          "title": "测量编辑器的反应时间",
          "keys": "Run Anything",
          "text": "连按两下 Ctrl 可运行命令。从帮助菜单运行性能脚本，查看各步骤的耗时与内存。"
        },
        {
          "start": 336,
          "title": "换一笔订单，币种错了",
          "keys": "Git worktree",
          "text": "用源代码里的脚本建立三棵工作树。分别修改缓存、补测试，再集成验收。"
        },
        {
          "start": 342,
          "title": "为什么单测退款能通过？",
          "keys": "pytest",
          "text": "先跑换币，再跑退款。这次本该退台币，读到的却是上一位顾客的日元。"
        },
        {
          "start": 348,
          "title": "留下能重现的顺序",
          "keys": "test_order.py",
          "text": "比较试跑记录，缩短前置步骤。依顺序调试，在指定步骤核对变量。"
        },
        {
          "start": 354,
          "title": "把顺序一起交接",
          "keys": "handoff.json + sequence.json",
          "text": "配对交接文件和顺序文件，确认后在本地试跑。逐项回复，对比双方最先出现差异的步骤。"
        },
        {
          "start": 360,
          "title": "先确认谁能改哪里",
          "keys": "billing.py + test_order.py",
          "text": "核对共享和受保护的路径。移交分工时，确认修改范围，跟进尚未回答的问题。"
        },
        {
          "start": 366,
          "title": "挑出两边需要的代码块",
          "keys": "Git / worktrees",
          "text": "对比各工作树中的 Python 调用与参数。预览后应用选中的改动，每个文件可各自撤销。"
        },
        {
          "start": 372,
          "title": "修正后，照原顺序重新运行",
          "keys": "pytest / integration",
          "text": "先确认换币不再影响退款，再跑完整配置。核对下游修改与验收条件。"
        },
        {
          "start": 378,
          "title": "换你的项目试试",
          "keys": "MIT",
          "text": "打开项目，按 Ctrl + Alt + Shift + K，看看上次审查后改了什么。片尾的二维码可以打开最新版下载页面。"
        }
      ]
    }
  },
  "posts": {
    "Reels": "滿 50 元免運，剛好買 50 元，怎麼還收了 5 元？\n\nAI 改動的那一行，少了一個等號。偏偏最能抓到錯誤的測試也被跳過了。\n\n花 36 秒看我們用 JEditor Native 重跑被跳過的測試，停在算運費的那一行，再把 5 元變回 0 元。\n\n免費下載 JEditor Native\nhttps://github.com/lightweight-editor/JEditorNative/releases/latest\n\n#Python #pytest #JEditorNative",
    "Feed": "看到「2 passed, 1 skipped」，你會先看哪一項？\n\n這次被略過的，剛好是「滿 50 元免運」裡的 50 元。49 元和 60 元的訂單都算對了，剛好買 50 元的人卻多付了 5 元。\n\n影片裡，我們用 JEditor Native 審查 AI 改過的 Python 程式。按 H 找到被略過的測試，按 C 在那一行留下意見，再還原測試，跑一次 pytest。\n\n這次測試失敗了。停在中斷點一看，程式檢查的是「大於 50」。少了一個等號，剛好達標的訂單就被排除在外。\n\n補回等號，再跑一次。3 passed，這回一項都沒跳過。\n\nJEditor Native 是免費開源的 Python IDE，支援 Windows、Linux 和 macOS。\n\n下載最新版本\nhttps://github.com/lightweight-editor/JEditorNative/releases/latest\n\n繁體中文使用指南\nhttps://lightweight-editor.github.io/JEditorNative/zh-TW/\n\n#Python #程式碼審查 #pytest #JEditorNative",
    "Stories": "改之前，3 項全過。改之後，還是 3 項全過。\n\n這兩次，跑的是同樣的測試嗎？\n\n新加了收據測試，卻少了「滿 50 元免運」那一項。用 JEditor Native 審查修改，按 H 找到提示，按 R 還原測試。這才發現，剛好買 50 元的人還得付 5 元運費。\n\n把 > 改回 >=，四項全過。\n\n15 秒看懂這次修改｜JEditor Native 開發版示範\nhttps://github.com/lightweight-editor/JEditorNative\n\n#Python #pytest #JEditorNative"
  },
  "commands": {
    "chapters": [
      {
        "start": 0,
        "title": "指令、審查與代理"
      },
      {
        "start": 64,
        "title": "專案、檔案與偏好"
      },
      {
        "start": 128,
        "title": "搜尋與追蹤使用處"
      },
      {
        "start": 192,
        "title": "結構、書籤與分頁"
      },
      {
        "start": 256,
        "title": "選取與編輯"
      },
      {
        "start": 320,
        "title": "文字轉換與程式碼提示"
      },
      {
        "start": 384,
        "title": "摺疊、產生與重構"
      },
      {
        "start": 448,
        "title": "執行、偵錯與測試"
      },
      {
        "start": 512,
        "title": "Git 歷程與本機變更"
      },
      {
        "start": 576,
        "title": "送審、議題與資料分析"
      },
      {
        "start": 640,
        "title": "網頁、部署與遠端開發"
      },
      {
        "start": 704,
        "title": "工作視窗與版面"
      }
    ],
    "scenes": [
      {
        "start": 0,
        "title": "忘了快捷鍵？",
        "text": "按指令名稱找功能。連按兩下 Shift 也能找檔案、符號和代理，連按兩下 Ctrl 則能執行指令。",
        "entries": [
          {
            "tw": "尋找動作…",
            "keys": "Ctrl+Shift+A",
            "path": "導覽",
            "en": "Find Action…",
            "cn": "查找操作…"
          },
          {
            "tw": "隨處搜尋",
            "keys": "連按兩下 Shift",
            "path": "導覽",
            "en": "Search Everywhere",
            "cn": "随处搜索"
          },
          {
            "tw": "Run Anything…",
            "keys": "連按兩下 Ctrl",
            "path": "執行",
            "en": "Run Anything…",
            "cn": "Run Anything…"
          },
          {
            "tw": "學習 IDE 功能",
            "keys": "—",
            "path": "說明",
            "en": "Learn IDE Features",
            "cn": "学习 IDE 功能"
          }
        ]
      },
      {
        "start": 8,
        "title": "從提示開始審查",
        "text": "按 H 看下一則提示，Shift+H 看上一則。按 J 或 K 換檔，從該檔的提示開始。",
        "entries": [
          {
            "tw": "審查修改",
            "keys": "Ctrl+Alt+Shift+K",
            "path": "Git",
            "en": "Review Changes",
            "cn": "审查修改"
          },
          {
            "tw": "下一則／上一則提示",
            "keys": "H / Shift+H",
            "path": "審查修改",
            "en": "Next / Previous hint",
            "cn": "下一条／上一条提示"
          },
          {
            "tw": "下一檔／上一檔",
            "keys": "J / K",
            "path": "審查修改",
            "en": "Next / Previous file",
            "cn": "下一个／上一个文件"
          },
          {
            "tw": "下一處／上一處修改",
            "keys": "N / P",
            "path": "審查修改",
            "en": "Next / Previous change",
            "cn": "下一处／上一处修改"
          },
          {
            "tw": "摺疊未變更的行",
            "keys": "F",
            "path": "審查修改",
            "en": "Fold unchanged lines",
            "cn": "折叠未更改的行"
          },
          {
            "tw": "只改空白的算看過",
            "keys": "W",
            "path": "審查修改",
            "en": "Count whitespace changes as seen",
            "cn": "只改空白的算已看过"
          },
          {
            "tw": "重新整理審查",
            "keys": "G",
            "path": "審查修改",
            "en": "Refresh review",
            "cn": "刷新审查"
          }
        ]
      },
      {
        "start": 16,
        "title": "把問題交回代理",
        "text": "按 C 在該行留下意見，按 T 貼進代理終端機。要自己接手，按 Enter 回到那一行。",
        "entries": [
          {
            "tw": "留言／複製待處理意見",
            "keys": "C / Shift+C",
            "path": "審查修改",
            "en": "Comment / Copy open comments",
            "cn": "留言／复制待处理意见"
          },
          {
            "tw": "意見貼到代理終端機",
            "keys": "T",
            "path": "審查修改",
            "en": "Paste in agent terminal",
            "cn": "把意见粘贴到代理终端"
          },
          {
            "tw": "標記這一處／整個檔案看過",
            "keys": "M / Shift+M",
            "path": "審查修改",
            "en": "Mark change / file as seen",
            "cn": "标记这处修改／整个文件已看过"
          },
          {
            "tw": "還原這一處／撤銷還原",
            "keys": "R / U",
            "path": "審查修改",
            "en": "Revert change / Undo revert",
            "cn": "还原这处修改／撤销还原"
          },
          {
            "tw": "在編輯器開啟",
            "keys": "Enter",
            "path": "審查修改",
            "en": "Open in editor",
            "cn": "在编辑器中打开"
          },
          {
            "tw": "全部標記看完",
            "keys": "Shift+F",
            "path": "審查修改",
            "en": "Everything reviewed",
            "cn": "全部标记看完"
          }
        ]
      },
      {
        "start": 24,
        "title": "哪個代理在等我？",
        "text": "先找出需要回覆的代理，對照分工計畫和交接檔，決定下一步由誰接手。",
        "entries": [
          {
            "tw": "代理",
            "keys": "—",
            "path": "工具 › 代理與助理",
            "en": "Agents",
            "cn": "代理"
          },
          {
            "tw": "下一個在等你的代理",
            "keys": "Ctrl+Alt+Shift+A",
            "path": "工具 › 代理與助理",
            "en": "Next Agent That Needs You",
            "cn": "下一个在等你的代理"
          },
          {
            "tw": "分工計畫…",
            "keys": "—",
            "path": "代理視窗",
            "en": "Work plan…",
            "cn": "分工计划…"
          },
          {
            "tw": "交接檔案…",
            "keys": "—",
            "path": "代理視窗",
            "en": "Transfer handoffs…",
            "cn": "交接文件…"
          },
          {
            "tw": "從這個清單移除",
            "keys": "Del",
            "path": "代理視窗",
            "en": "Remove from This List",
            "cn": "从此列表移除"
          },
          {
            "tw": "交給代理",
            "keys": "—",
            "path": "偵錯工具列",
            "en": "Send to Agent",
            "cn": "发送给代理"
          }
        ]
      },
      {
        "start": 32,
        "title": "指定專案權限",
        "text": "在 MCP 選單替目前專案設定權限。讓用戶端先閱讀，確認需要後再開放執行或修改。",
        "entries": [
          {
            "tw": "不可存取",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "No Access",
            "cn": "不可访问"
          },
          {
            "tw": "讀取專案",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "Read the Project",
            "cn": "读取项目"
          },
          {
            "tw": "讀取、執行測試與偵錯",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "Read, Run Tests and Debug",
            "cn": "读取、运行测试与调试"
          },
          {
            "tw": "讀取、執行與修改檔案",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "Read, Run and Change Files",
            "cn": "读取、运行与修改文件"
          }
        ]
      },
      {
        "start": 40,
        "title": "接上外部工具",
        "text": "複製 MCP 用戶端設定。要讓代理回報狀態，從對應的工具名稱取得 Hook 設定。",
        "entries": [
          {
            "tw": "複製用戶端設定",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "Copy Client Configuration",
            "cn": "复制客户端配置"
          },
          {
            "tw": "Claude Code",
            "keys": "—",
            "path": "工具 › MCP 伺服器 › 複製狀態 Hook",
            "en": "Claude Code",
            "cn": "Claude Code"
          },
          {
            "tw": "Codex",
            "keys": "—",
            "path": "工具 › MCP 伺服器 › 複製狀態 Hook",
            "en": "Codex",
            "cn": "Codex"
          },
          {
            "tw": "透過 HTTP 提供服務",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "Serve over HTTP",
            "cn": "通过 HTTP 提供服务"
          },
          {
            "tw": "複製 HTTP 用戶端設定",
            "keys": "—",
            "path": "工具 › MCP 伺服器",
            "en": "Copy HTTP Client Configuration",
            "cn": "复制 HTTP 客户端配置"
          }
        ]
      },
      {
        "start": 48,
        "title": "一起看同一份檔案",
        "text": "用 Code With Me 邀請同一網路的夥伴。可以查看參與者，完成後結束工作階段。",
        "entries": [
          {
            "tw": "分享目前的檔案…",
            "keys": "—",
            "path": "工具 › Code With Me",
            "en": "Share Current File…",
            "cn": "共享当前文件…"
          },
          {
            "tw": "加入工作階段…",
            "keys": "—",
            "path": "工具 › Code With Me",
            "en": "Join Session…",
            "cn": "加入会话…"
          },
          {
            "tw": "複製邀請碼",
            "keys": "—",
            "path": "工具 › Code With Me",
            "en": "Copy Invitation",
            "cn": "复制邀请码"
          },
          {
            "tw": "參與者",
            "keys": "—",
            "path": "工具 › Code With Me",
            "en": "Participants",
            "cn": "参与者"
          },
          {
            "tw": "結束工作階段",
            "keys": "—",
            "path": "工具 › Code With Me",
            "en": "End Session",
            "cn": "结束会话"
          }
        ]
      },
      {
        "start": 56,
        "title": "選擇補完方式",
        "text": "選擇本機補完、自己設定的模型或 AI 助理。使用前確認程式碼會送到哪裡。",
        "entries": [
          {
            "tw": "AI 助理",
            "keys": "—",
            "path": "工具 › 代理與助理",
            "en": "AI Assistant",
            "cn": "AI 助手"
          },
          {
            "tw": "在本機補完這一行",
            "keys": "Ctrl+Alt+\\",
            "path": "工具 › AI 補完",
            "en": "Complete Line Locally",
            "cn": "在本地补全当前行"
          },
          {
            "tw": "以本機模型補完這一行",
            "keys": "Ctrl+Alt+Shift+\\",
            "path": "工具 › AI 補完",
            "en": "Complete Line with Local Model",
            "cn": "用本地模型补全当前行"
          },
          {
            "tw": "設定本機模型…",
            "keys": "—",
            "path": "工具 › AI 補完",
            "en": "Configure Local Model…",
            "cn": "设置本地模型…"
          },
          {
            "tw": "以 AI 補完這一行",
            "keys": "Alt+Shift+\\",
            "path": "工具 › AI 補完",
            "en": "Complete Line with AI",
            "cn": "用 AI 补全这一行"
          }
        ]
      },
      {
        "start": 64,
        "title": "建立第一份檔案",
        "text": "先建專案，再新增程式或筆記本。想試一小段寫法，可以先放進草稿。",
        "entries": [
          {
            "tw": "新增檔案…",
            "keys": "—",
            "path": "檔案 › 新增",
            "en": "New File…",
            "cn": "新建文件…"
          },
          {
            "tw": "新增 Jupyter 筆記本…",
            "keys": "—",
            "path": "檔案 › 新增",
            "en": "New Jupyter Notebook…",
            "cn": "新建 Jupyter 笔记本…"
          },
          {
            "tw": "新增專案…",
            "keys": "—",
            "path": "檔案 › 新增",
            "en": "New Project…",
            "cn": "新建项目…"
          },
          {
            "tw": "在此目錄中新增…",
            "keys": "Ctrl+Alt+Ins",
            "path": "檢視",
            "en": "New in This Directory…",
            "cn": "在此目录中新建…"
          },
          {
            "tw": "新增草稿檔案…",
            "keys": "Ctrl+Alt+Shift+Ins",
            "path": "檔案 › 新增",
            "en": "New Scratch File…",
            "cn": "新建草稿文件…"
          },
          {
            "tw": "草稿檔案…",
            "keys": "—",
            "path": "工具",
            "en": "Scratch Files…",
            "cn": "草稿文件…"
          }
        ]
      },
      {
        "start": 72,
        "title": "開啟與切換專案",
        "text": "從資料夾開啟專案，或接續最近的工作。開了多個視窗時可直接切換。",
        "entries": [
          {
            "tw": "開啟檔案…",
            "keys": "—",
            "path": "檔案",
            "en": "Open File…",
            "cn": "打开文件…"
          },
          {
            "tw": "開啟資料夾…",
            "keys": "—",
            "path": "檔案",
            "en": "Open Folder…",
            "cn": "打开文件夹…"
          },
          {
            "tw": "最近的專案…",
            "keys": "—",
            "path": "檔案",
            "en": "Recent Projects…",
            "cn": "最近的项目…"
          },
          {
            "tw": "關閉專案",
            "keys": "—",
            "path": "檔案",
            "en": "Close Project",
            "cn": "关闭项目"
          },
          {
            "tw": "下一個專案視窗",
            "keys": "Ctrl+Alt+]",
            "path": "檢視 › 視窗版面配置",
            "en": "Next Project Window",
            "cn": "下一个项目窗口"
          },
          {
            "tw": "上一個專案視窗",
            "keys": "Ctrl+Alt+[",
            "path": "檢視 › 視窗版面配置",
            "en": "Previous Project Window",
            "cn": "上一个项目窗口"
          }
        ]
      },
      {
        "start": 80,
        "title": "存檔與重新載入",
        "text": "先存好編輯中的內容。外部檔案有更新時，再選擇重新整理或從磁碟載入。",
        "entries": [
          {
            "tw": "儲存",
            "keys": "Ctrl+S",
            "path": "檔案",
            "en": "Save",
            "cn": "保存"
          },
          {
            "tw": "全部儲存",
            "keys": "Ctrl+Shift+S",
            "path": "檔案",
            "en": "Save All",
            "cn": "全部保存"
          },
          {
            "tw": "關閉分頁",
            "keys": "Ctrl+F4",
            "path": "檔案",
            "en": "Close Tab",
            "cn": "关闭标签页"
          },
          {
            "tw": "強制重新整理",
            "keys": "Ctrl+Shift+F5",
            "path": "檔案 › 重新載入",
            "en": "Force Refresh",
            "cn": "强制刷新"
          },
          {
            "tw": "全部從磁碟重新載入",
            "keys": "Ctrl+Alt+Y",
            "path": "檔案 › 重新載入",
            "en": "Reload All from Disk",
            "cn": "从磁盘全部重新加载"
          },
          {
            "tw": "結束",
            "keys": "—",
            "path": "檔案",
            "en": "Exit",
            "cn": "退出"
          }
        ]
      },
      {
        "start": 88,
        "title": "找出兩版的差異",
        "text": "對照檔案、資料夾或剪貼簿。想回到早一點的版本，打開本機歷程。",
        "entries": [
          {
            "tw": "比較檔案…",
            "keys": "—",
            "path": "檔案 › 比較",
            "en": "Compare Files…",
            "cn": "比较文件…"
          },
          {
            "tw": "比較資料夾…",
            "keys": "—",
            "path": "檔案 › 比較",
            "en": "Compare Folders…",
            "cn": "比较文件夹…"
          },
          {
            "tw": "與剪貼簿比較",
            "keys": "—",
            "path": "檢視 › 使用中的編輯器",
            "en": "Compare with Clipboard",
            "cn": "与剪贴板比较"
          },
          {
            "tw": "顯示本機歷程記錄…",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Show Local History…",
            "cn": "显示本地历史记录…"
          },
          {
            "tw": "最近的變更",
            "keys": "Alt+Shift+C",
            "path": "檢視",
            "en": "Recent Changes",
            "cn": "最近的更改"
          }
        ]
      },
      {
        "start": 96,
        "title": "帶走路徑和文字",
        "text": "可複製檔案路徑或參考。要拿回上一次複製的內容，從歷史記錄挑選再貼上。",
        "entries": [
          {
            "tw": "複製路徑/參考…",
            "keys": "Ctrl+Alt+Shift+C",
            "path": "編輯 › 複製路徑",
            "en": "Copy Path/Reference…",
            "cn": "复制路径/引用…"
          },
          {
            "tw": "複製絕對路徑",
            "keys": "Ctrl+Shift+C",
            "path": "編輯 › 複製路徑",
            "en": "Copy Absolute Path",
            "cn": "复制绝对路径"
          },
          {
            "tw": "從歷史記錄貼上…",
            "keys": "Ctrl+Shift+V",
            "path": "編輯 › 選擇性貼上",
            "en": "Paste from History…",
            "cn": "从历史记录粘贴…"
          },
          {
            "tw": "以純文字貼上",
            "keys": "Ctrl+Alt+Shift+V",
            "path": "編輯 › 選擇性貼上",
            "en": "Paste as Plain Text",
            "cn": "粘贴为纯文本"
          },
          {
            "tw": "復原",
            "keys": "Ctrl+Z",
            "path": "編輯",
            "en": "Undo",
            "cn": "撤消"
          },
          {
            "tw": "重做",
            "keys": "Ctrl+Shift+Z / Ctrl+Y",
            "path": "編輯",
            "en": "Redo",
            "cn": "重做"
          }
        ]
      },
      {
        "start": 104,
        "title": "確認 Python 環境",
        "text": "先查看專案結構與套件，再同步 Python 需求。語言服務卡住時可以單獨重啟。",
        "entries": [
          {
            "tw": "專案結構…",
            "keys": "Ctrl+Alt+Shift+S",
            "path": "檢視",
            "en": "Project Structure…",
            "cn": "项目结构…"
          },
          {
            "tw": "Python 套件",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Python Packages",
            "cn": "Python 包"
          },
          {
            "tw": "同步 Python 需求…",
            "keys": "—",
            "path": "工具 › Python",
            "en": "Sync Python Requirements…",
            "cn": "同步 Python 需求…"
          },
          {
            "tw": "顯示 Python 位元組碼",
            "keys": "—",
            "path": "工具 › Python",
            "en": "Show Python Bytecode",
            "cn": "显示 Python 字节码"
          },
          {
            "tw": "重新啟動語言伺服器",
            "keys": "—",
            "path": "執行",
            "en": "Restart Language Servers",
            "cn": "重启语言服务器"
          },
          {
            "tw": "建置專案",
            "keys": "Ctrl+F9",
            "path": "程式碼",
            "en": "Build Project",
            "cn": "构建项目"
          }
        ]
      },
      {
        "start": 112,
        "title": "換一套編輯設定",
        "text": "在設定裡調整快捷鍵或外觀。換電腦時可將偏好匯出，再從檔案匯入。",
        "entries": [
          {
            "tw": "設定…",
            "keys": "Ctrl+Alt+S",
            "path": "檔案",
            "en": "Settings…",
            "cn": "设置…"
          },
          {
            "tw": "匯出設定…",
            "keys": "—",
            "path": "檔案 › 管理 IDE 設定",
            "en": "Export Settings…",
            "cn": "导出设置…"
          },
          {
            "tw": "匯入設定…",
            "keys": "—",
            "path": "檔案 › 管理 IDE 設定",
            "en": "Import Settings…",
            "cn": "导入设置…"
          },
          {
            "tw": "快速切換配置…",
            "keys": "Ctrl+`",
            "path": "檢視 › 外觀",
            "en": "Quick Switch Scheme…",
            "cn": "快速切换方案…"
          }
        ]
      },
      {
        "start": 120,
        "title": "讓兩台電腦同步",
        "text": "先設定同步用的倉庫，分清推送與拉取的方向。需要時再開啟自動同步。",
        "entries": [
          {
            "tw": "設定倉庫…",
            "keys": "—",
            "path": "檔案 › 管理 IDE 設定",
            "en": "Settings Repository…",
            "cn": "设置仓库…"
          },
          {
            "tw": "推送設定到倉庫",
            "keys": "—",
            "path": "檔案 › 管理 IDE 設定",
            "en": "Push Settings to Repository",
            "cn": "推送设置到仓库"
          },
          {
            "tw": "從倉庫拉取設定",
            "keys": "—",
            "path": "檔案 › 管理 IDE 設定",
            "en": "Pull Settings from Repository",
            "cn": "从仓库拉取设置"
          },
          {
            "tw": "自動同步設定",
            "keys": "—",
            "path": "檔案 › 管理 IDE 設定",
            "en": "Sync Settings Automatically",
            "cn": "自动同步设置"
          }
        ]
      },
      {
        "start": 128,
        "title": "從目前這一行找起",
        "text": "在檔案內尋找和取代。游標已停在目標單字上時，也能直接跳到下一個相符位置。",
        "entries": [
          {
            "tw": "尋找…",
            "keys": "Ctrl+F",
            "path": "編輯 › 尋找",
            "en": "Find…",
            "cn": "查找…"
          },
          {
            "tw": "取代…",
            "keys": "Ctrl+R",
            "path": "編輯 › 尋找",
            "en": "Replace…",
            "cn": "替换…"
          },
          {
            "tw": "尋找下一個",
            "keys": "F3",
            "path": "編輯 › 尋找",
            "en": "Find Next",
            "cn": "查找下一个"
          },
          {
            "tw": "尋找上一個",
            "keys": "Shift+F3",
            "path": "編輯 › 尋找",
            "en": "Find Previous",
            "cn": "查找上一个"
          },
          {
            "tw": "游標處單字的下一個相符項目",
            "keys": "Ctrl+F3",
            "path": "編輯 › 尋找",
            "en": "Next Occurrence of the Word at Caret",
            "cn": "插入符处单词的下一个匹配项"
          },
          {
            "tw": "游標處單字的上一個相符項目",
            "keys": "Ctrl+Shift+F3",
            "path": "編輯 › 尋找",
            "en": "Previous Occurrence of the Word at Caret",
            "cn": "插入符处单词的上一个匹配项"
          }
        ]
      },
      {
        "start": 136,
        "title": "一次找遍整個專案",
        "text": "用文字找名稱，用結構化搜尋找相同的程式寫法。批次取代前先核對範圍。",
        "entries": [
          {
            "tw": "在檔案中尋找…",
            "keys": "Ctrl+Shift+F",
            "path": "編輯 › 尋找",
            "en": "Find in Files…",
            "cn": "在文件中查找…"
          },
          {
            "tw": "在檔案中取代…",
            "keys": "Ctrl+Shift+R",
            "path": "編輯 › 尋找",
            "en": "Replace in Files…",
            "cn": "在文件中替换…"
          },
          {
            "tw": "結構化搜尋…",
            "keys": "—",
            "path": "編輯 › 尋找",
            "en": "Search Structurally…",
            "cn": "结构化搜索…"
          },
          {
            "tw": "結構化取代…",
            "keys": "—",
            "path": "編輯 › 尋找",
            "en": "Replace Structurally…",
            "cn": "结构化替换…"
          },
          {
            "tw": "在專案中搜尋文字…",
            "keys": "Ctrl+Alt+Shift+E",
            "path": "檢視",
            "en": "Search Text in Project…",
            "cn": "在项目中搜索文本…"
          },
          {
            "tw": "尋找",
            "keys": "Alt+3",
            "path": "檢視 › 工具視窗",
            "en": "Find",
            "cn": "查找"
          }
        ]
      },
      {
        "start": 144,
        "title": "只記得部分名稱",
        "text": "知道檔名就前往檔案，記得類別或符號也可以直接查。知道行號時按 Ctrl+G。",
        "entries": [
          {
            "tw": "前往檔案…",
            "keys": "Ctrl+Shift+N",
            "path": "導覽",
            "en": "Go to File…",
            "cn": "转到文件…"
          },
          {
            "tw": "前往行…",
            "keys": "Ctrl+G",
            "path": "導覽",
            "en": "Go to Line…",
            "cn": "转到行…"
          },
          {
            "tw": "檔案結構…",
            "keys": "Ctrl+F12",
            "path": "導覽",
            "en": "File Structure…",
            "cn": "文件结构…"
          },
          {
            "tw": "最近的檔案…",
            "keys": "Ctrl+E",
            "path": "導覽",
            "en": "Recent Files…",
            "cn": "最近的文件…"
          },
          {
            "tw": "前往類別…",
            "keys": "Ctrl+N",
            "path": "導覽",
            "en": "Go to Class…",
            "cn": "转到类…"
          },
          {
            "tw": "前往符號…",
            "keys": "Ctrl+Alt+Shift+N",
            "path": "導覽",
            "en": "Go to Symbol…",
            "cn": "转到符号…"
          }
        ]
      },
      {
        "start": 152,
        "title": "沿原路回去",
        "text": "返回與前進會沿著導覽路徑移動。要回到真正改過的地方，選上次編輯位置。",
        "entries": [
          {
            "tw": "返回",
            "keys": "Ctrl+Alt+Left",
            "path": "導覽",
            "en": "Back",
            "cn": "后退"
          },
          {
            "tw": "前進",
            "keys": "Ctrl+Alt+Right",
            "path": "導覽",
            "en": "Forward",
            "cn": "前进"
          },
          {
            "tw": "選取於…",
            "keys": "Alt+F1",
            "path": "導覽",
            "en": "Select In…",
            "cn": "选择位置…"
          },
          {
            "tw": "上次編輯位置",
            "keys": "Ctrl+Shift+Backspace",
            "path": "導覽",
            "en": "Last Edit Location",
            "cn": "上一个编辑位置"
          },
          {
            "tw": "最近的位置…",
            "keys": "Ctrl+Shift+E",
            "path": "導覽",
            "en": "Recent Locations…",
            "cn": "最近的位置…"
          },
          {
            "tw": "檔案路徑…",
            "keys": "Ctrl+Alt+F12",
            "path": "導覽 › 前往",
            "en": "File Path…",
            "cn": "文件路径…"
          }
        ]
      },
      {
        "start": 160,
        "title": "找到真正的實作",
        "text": "從呼叫處去宣告，再看實作、型別或父類別方法。也可以直接尋找對應測試。",
        "entries": [
          {
            "tw": "前往宣告",
            "keys": "Ctrl+B",
            "path": "導覽 › 前往",
            "en": "Go to Declaration",
            "cn": "转到声明"
          },
          {
            "tw": "前往實作",
            "keys": "Ctrl+Alt+B",
            "path": "導覽 › 前往",
            "en": "Go to Implementation(s)",
            "cn": "转到实现"
          },
          {
            "tw": "前往型別宣告",
            "keys": "Ctrl+Shift+B",
            "path": "導覽 › 前往",
            "en": "Go to Type Declaration",
            "cn": "转到类型声明"
          },
          {
            "tw": "前往父類別方法",
            "keys": "Ctrl+U",
            "path": "導覽 › 前往",
            "en": "Go to Super Method",
            "cn": "转到超方法"
          },
          {
            "tw": "相關符號…",
            "keys": "Ctrl+Alt+Home",
            "path": "導覽 › 前往",
            "en": "Related Symbol...",
            "cn": "相关符号…"
          },
          {
            "tw": "前往測試",
            "keys": "Ctrl+Shift+T",
            "path": "導覽 › 前往",
            "en": "Go to Test",
            "cn": "转到测试"
          },
          {
            "tw": "切換標頭與原始檔",
            "keys": "F10",
            "path": "導覽 › 前往",
            "en": "Switch Header/Source",
            "cn": "切换头文件与源文件"
          }
        ]
      },
      {
        "start": 168,
        "title": "改動會影響誰？",
        "text": "先看使用處，再決定是否展開整個搜尋結果。只改目前檔案時，可直接標示檔內的引用。",
        "entries": [
          {
            "tw": "尋找使用處",
            "keys": "Alt+F7",
            "path": "導覽 › 使用處",
            "en": "Find Usages",
            "cn": "查找用法"
          },
          {
            "tw": "尋找使用處設定…",
            "keys": "Ctrl+Alt+Shift+F7",
            "path": "導覽 › 使用處",
            "en": "Find Usages Settings…",
            "cn": "查找用法设置…"
          },
          {
            "tw": "顯示使用處…",
            "keys": "Ctrl+Alt+F7",
            "path": "導覽 › 使用處",
            "en": "Show Usages…",
            "cn": "显示用法…"
          },
          {
            "tw": "在檔案中尋找使用處",
            "keys": "Ctrl+F7",
            "path": "導覽 › 使用處",
            "en": "Find Usages in File",
            "cn": "在文件中查找用法"
          },
          {
            "tw": "醒目提示檔案中的使用處",
            "keys": "Ctrl+Shift+F7",
            "path": "導覽 › 使用處",
            "en": "Highlight Usages in File",
            "cn": "在文件中突出显示用法"
          },
          {
            "tw": "使用處",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Usages",
            "cn": "用法"
          }
        ]
      },
      {
        "start": 176,
        "title": "只看寫入的地方",
        "text": "在使用處面板切換匯入、讀取和寫入結果。暫時排除的項目可以重新加入。",
        "entries": [
          {
            "tw": "匯入",
            "keys": "Ctrl+I",
            "path": "使用處視窗",
            "en": "Imports",
            "cn": "导入"
          },
          {
            "tw": "讀取",
            "keys": "Ctrl+R",
            "path": "使用處視窗",
            "en": "Read access",
            "cn": "读取"
          },
          {
            "tw": "寫入",
            "keys": "Ctrl+W",
            "path": "使用處視窗",
            "en": "Write access",
            "cn": "写入"
          },
          {
            "tw": "排除選取的使用處",
            "keys": "Del",
            "path": "使用處視窗",
            "en": "Exclude selected usages",
            "cn": "排除选中的用法"
          },
          {
            "tw": "包含選取的使用處",
            "keys": "Ins",
            "path": "使用處視窗",
            "en": "Include selected usages",
            "cn": "包含选中的用法"
          }
        ]
      },
      {
        "start": 184,
        "title": "理清一長串結果",
        "text": "依目錄、檔案、模組或使用類型整理結果。想少看一層樹狀清單，就把模組攤平。",
        "entries": [
          {
            "tw": "目錄結構",
            "keys": "Ctrl+Alt+D",
            "path": "使用處視窗",
            "en": "Directory structure",
            "cn": "目录结构"
          },
          {
            "tw": "檔案結構",
            "keys": "Ctrl+Alt+F",
            "path": "使用處視窗",
            "en": "File structure",
            "cn": "文件结构"
          },
          {
            "tw": "模組",
            "keys": "Ctrl+Alt+M",
            "path": "使用處視窗",
            "en": "Module",
            "cn": "模块"
          },
          {
            "tw": "平鋪模組",
            "keys": "Ctrl+Alt+O",
            "path": "使用處視窗",
            "en": "Flatten modules",
            "cn": "平铺模块"
          },
          {
            "tw": "使用類型",
            "keys": "Ctrl+Alt+T",
            "path": "使用處視窗",
            "en": "Usage type",
            "cn": "用法类型"
          }
        ]
      },
      {
        "start": 192,
        "title": "畫出呼叫關係",
        "text": "呼叫階層能找出上下游。類別圖和型別階層則適合查看繼承關係。",
        "entries": [
          {
            "tw": "呼叫階層",
            "keys": "Ctrl+Alt+H",
            "path": "導覽 › 階層",
            "en": "Call Hierarchy",
            "cn": "调用层次结构"
          },
          {
            "tw": "型別階層",
            "keys": "Ctrl+H",
            "path": "導覽 › 階層",
            "en": "Type Hierarchy",
            "cn": "类型层次结构"
          },
          {
            "tw": "方法階層",
            "keys": "Ctrl+Shift+H",
            "path": "導覽 › 階層",
            "en": "Method Hierarchy",
            "cn": "方法层次结构"
          },
          {
            "tw": "階層",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Hierarchy",
            "cn": "层次结构"
          },
          {
            "tw": "結構",
            "keys": "Alt+7",
            "path": "檢視 › 工具視窗",
            "en": "Structure",
            "cn": "结构"
          },
          {
            "tw": "顯示類別圖",
            "keys": "Ctrl+Alt+Shift+U",
            "path": "工具",
            "en": "Show Diagram",
            "cn": "显示类图"
          }
        ]
      },
      {
        "start": 200,
        "title": "下一個錯誤在哪？",
        "text": "依序查看方法、標出的錯誤或搜尋結果。選中要查的項目後，直接回到原始碼。",
        "entries": [
          {
            "tw": "下一個方法",
            "keys": "Alt+Down",
            "path": "導覽 › 在此檔案中",
            "en": "Next Method",
            "cn": "下一个方法"
          },
          {
            "tw": "上一個方法",
            "keys": "Alt+Up",
            "path": "導覽 › 在此檔案中",
            "en": "Previous Method",
            "cn": "上一个方法"
          },
          {
            "tw": "下一個醒目提示的錯誤",
            "keys": "F2",
            "path": "導覽 › 在此檔案中",
            "en": "Next Highlighted Error",
            "cn": "下一个突出显示的错误"
          },
          {
            "tw": "上一個醒目提示的錯誤",
            "keys": "Shift+F2",
            "path": "導覽 › 在此檔案中",
            "en": "Previous Highlighted Error",
            "cn": "上一个突出显示的错误"
          },
          {
            "tw": "結果中的下一個出現處",
            "keys": "Ctrl+Alt+Down",
            "path": "導覽 › 使用處",
            "en": "Next Occurrence in Results",
            "cn": "结果中的下一个匹配项"
          },
          {
            "tw": "結果中的上一個出現處",
            "keys": "Ctrl+Alt+Up",
            "path": "導覽 › 使用處",
            "en": "Previous Occurrence in Results",
            "cn": "结果中的上一个匹配项"
          },
          {
            "tw": "跳至原始碼",
            "keys": "F4",
            "path": "檢視",
            "en": "Jump to Source",
            "cn": "跳转到源"
          }
        ]
      },
      {
        "start": 208,
        "title": "留下回程記號",
        "text": "要離開一段重要的程式碼，先把該行加進書籤。常用位置還能指定助憶鍵。",
        "entries": [
          {
            "tw": "切換書籤",
            "keys": "F11",
            "path": "導覽 › 書籤",
            "en": "Toggle Bookmark",
            "cn": "切换书签"
          },
          {
            "tw": "顯示書籤…",
            "keys": "Shift+F11",
            "path": "導覽 › 書籤",
            "en": "Show Bookmarks…",
            "cn": "显示书签…"
          },
          {
            "tw": "下一個書籤",
            "keys": "—",
            "path": "導覽 › 書籤",
            "en": "Next Bookmark",
            "cn": "下一个书签"
          },
          {
            "tw": "上一個書籤",
            "keys": "—",
            "path": "導覽 › 書籤",
            "en": "Previous Bookmark",
            "cn": "上一个书签"
          },
          {
            "tw": "切換助憶鍵書籤…",
            "keys": "Ctrl+F11",
            "path": "導覽 › 書籤",
            "en": "Toggle Bookmark with Mnemonic…",
            "cn": "使用助记符切换书签…"
          },
          {
            "tw": "前往助憶鍵…",
            "keys": "Ctrl+Shift+F11",
            "path": "導覽 › 書籤",
            "en": "Go to Mnemonic…",
            "cn": "转到助记符…"
          },
          {
            "tw": "書籤",
            "keys": "Alt+2",
            "path": "檢視 › 工具視窗",
            "en": "Bookmarks",
            "cn": "书签"
          }
        ]
      },
      {
        "start": 216,
        "title": "用數字回到原位",
        "text": "按 Ctrl+Shift+1 設定或取消 1 號書籤，按 Ctrl+1 跳回去。數字 0 到 9 都能使用。",
        "entries": [
          {
            "tw": "切換書籤 0",
            "keys": "Ctrl+Shift+0",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 0",
            "cn": "书签 0"
          },
          {
            "tw": "切換書籤 1",
            "keys": "Ctrl+Shift+1",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 1",
            "cn": "书签 1"
          },
          {
            "tw": "切換書籤 2",
            "keys": "Ctrl+Shift+2",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 2",
            "cn": "书签 2"
          },
          {
            "tw": "切換書籤 3",
            "keys": "Ctrl+Shift+3",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 3",
            "cn": "书签 3"
          },
          {
            "tw": "切換書籤 4",
            "keys": "Ctrl+Shift+4",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 4",
            "cn": "书签 4"
          },
          {
            "tw": "切換書籤 5",
            "keys": "Ctrl+Shift+5",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 5",
            "cn": "书签 5"
          },
          {
            "tw": "切換書籤 6",
            "keys": "Ctrl+Shift+6",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 6",
            "cn": "书签 6"
          },
          {
            "tw": "切換書籤 7",
            "keys": "Ctrl+Shift+7",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 7",
            "cn": "书签 7"
          },
          {
            "tw": "切換書籤 8",
            "keys": "Ctrl+Shift+8",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 8",
            "cn": "书签 8"
          },
          {
            "tw": "切換書籤 9",
            "keys": "Ctrl+Shift+9",
            "path": "導覽 › 書籤 › 切換編號書籤",
            "en": "Bookmark 9",
            "cn": "书签 9"
          },
          {
            "tw": "前往書籤 0",
            "keys": "Ctrl+0",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 0",
            "cn": "书签 0"
          },
          {
            "tw": "前往書籤 1",
            "keys": "Ctrl+1",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 1",
            "cn": "书签 1"
          },
          {
            "tw": "前往書籤 2",
            "keys": "Ctrl+2",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 2",
            "cn": "书签 2"
          },
          {
            "tw": "前往書籤 3",
            "keys": "Ctrl+3",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 3",
            "cn": "书签 3"
          },
          {
            "tw": "前往書籤 4",
            "keys": "Ctrl+4",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 4",
            "cn": "书签 4"
          },
          {
            "tw": "前往書籤 5",
            "keys": "Ctrl+5",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 5",
            "cn": "书签 5"
          },
          {
            "tw": "前往書籤 6",
            "keys": "Ctrl+6",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 6",
            "cn": "书签 6"
          },
          {
            "tw": "前往書籤 7",
            "keys": "Ctrl+7",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 7",
            "cn": "书签 7"
          },
          {
            "tw": "前往書籤 8",
            "keys": "Ctrl+8",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 8",
            "cn": "书签 8"
          },
          {
            "tw": "前往書籤 9",
            "keys": "Ctrl+9",
            "path": "導覽 › 書籤 › 前往編號書籤",
            "en": "Bookmark 9",
            "cn": "书签 9"
          }
        ]
      },
      {
        "start": 224,
        "title": "切到另一個分頁",
        "text": "按順序切換相鄰分頁，或叫出切換器，從最近檔案與工具視窗挑一個。",
        "entries": [
          {
            "tw": "下一個分頁",
            "keys": "Alt+Right",
            "path": "導覽 › 分頁",
            "en": "Next Tab",
            "cn": "下一个标签页"
          },
          {
            "tw": "上一個分頁",
            "keys": "Alt+Left",
            "path": "導覽 › 分頁",
            "en": "Previous Tab",
            "cn": "上一个标签页"
          },
          {
            "tw": "切換器",
            "keys": "Ctrl+Tab",
            "path": "導覽 › 分頁",
            "en": "Switcher",
            "cn": "切换器"
          },
          {
            "tw": "切換器 (反向)",
            "keys": "Ctrl+Shift+Backtab",
            "path": "導覽 › 分頁",
            "en": "Switcher Backward",
            "cn": "切换器（向后）"
          },
          {
            "tw": "顯示分頁清單…",
            "keys": "—",
            "path": "導覽 › 分頁",
            "en": "Show List of Tabs…",
            "cn": "显示标签页列表…"
          },
          {
            "tw": "下一個編輯器分頁",
            "keys": "Alt+Shift+Right",
            "path": "導覽 › 分頁",
            "en": "Next Editor Tab",
            "cn": "下一个编辑器标签页"
          },
          {
            "tw": "上一個編輯器分頁",
            "keys": "Alt+Shift+Left",
            "path": "導覽 › 分頁",
            "en": "Previous Editor Tab",
            "cn": "上一个编辑器标签页"
          }
        ]
      },
      {
        "start": 232,
        "title": "把測試檔留下來",
        "text": "先釘選常用的分頁，再關閉其餘分頁。誤關檔案時可以重新開啟。",
        "entries": [
          {
            "tw": "關閉使用中的分頁",
            "keys": "Ctrl+Shift+F4",
            "path": "檢視 › 使用中的編輯器",
            "en": "Close Active Tab",
            "cn": "关闭活动标签页"
          },
          {
            "tw": "釘選目前分頁",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Pin Active Tab",
            "cn": "固定当前标签页"
          },
          {
            "tw": "關閉其他分頁",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Close Other Tabs",
            "cn": "关闭其他标签页"
          },
          {
            "tw": "關閉釘選以外的分頁",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Close All but Pinned",
            "cn": "关闭固定以外的标签页"
          },
          {
            "tw": "重新開啟關閉的分頁",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Reopen Closed Tab",
            "cn": "重新打开关闭的标签页"
          }
        ]
      },
      {
        "start": 240,
        "title": "讓測試和程式並排",
        "text": "向右或向下分割。把目前分頁移到另一側，也能在獨立視窗開啟。",
        "entries": [
          {
            "tw": "向右分割",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Split Right",
            "cn": "向右拆分"
          },
          {
            "tw": "向下分割",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Split Down",
            "cn": "向下拆分"
          },
          {
            "tw": "取消分割",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Unsplit",
            "cn": "取消拆分"
          },
          {
            "tw": "全部取消分割",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Unsplit All",
            "cn": "全部取消拆分"
          },
          {
            "tw": "移至另一側群組",
            "keys": "—",
            "path": "檢視 › 編輯器分頁",
            "en": "Move to Opposite Group",
            "cn": "移到相反组"
          },
          {
            "tw": "在新視窗中開啟",
            "keys": "Shift+F4",
            "path": "檢視 › 編輯器分頁",
            "en": "Open in New Window",
            "cn": "在新窗口中打开"
          }
        ]
      },
      {
        "start": 248,
        "title": "讓程式碼占滿畫面",
        "text": "隱藏面板，或把要看的工具視窗放大。找不到原來的位置時，還原預設版面。",
        "entries": [
          {
            "tw": "隱藏工具面板",
            "keys": "Shift+Esc",
            "path": "檢視 › 視窗版面配置",
            "en": "Hide Tool Panel",
            "cn": "隐藏工具面板"
          },
          {
            "tw": "隱藏所有工具視窗",
            "keys": "Ctrl+Shift+F12",
            "path": "檢視 › 視窗版面配置",
            "en": "Hide All Tool Windows",
            "cn": "隐藏所有工具窗口"
          },
          {
            "tw": "在編輯器分頁中開啟",
            "keys": "Alt+Shift+Enter",
            "path": "檢視 › 視窗版面配置",
            "en": "Open as Editor Tab",
            "cn": "在编辑器选项卡中打开"
          },
          {
            "tw": "快速動作…",
            "keys": "Ctrl+Alt+Enter",
            "path": "檢視",
            "en": "Quick Actions…",
            "cn": "快速操作…"
          },
          {
            "tw": "跳至上一個工具視窗",
            "keys": "F12",
            "path": "檢視 › 視窗版面配置",
            "en": "Jump to Last Tool Window",
            "cn": "跳转到上一个工具窗口"
          },
          {
            "tw": "最大化工具視窗",
            "keys": "Ctrl+Shift+'",
            "path": "檢視 › 視窗版面配置",
            "en": "Maximize Tool Window",
            "cn": "最大化工具窗口"
          },
          {
            "tw": "還原預設版面配置",
            "keys": "Shift+F12",
            "path": "檢視 › 視窗版面配置",
            "en": "Restore Default Layout",
            "cn": "恢复默认布局"
          }
        ]
      },
      {
        "start": 256,
        "title": "從一行開始改",
        "text": "切換行註解、複製或刪除整行。游標還在行中間，也能在上方或下方直接開新行。",
        "entries": [
          {
            "tw": "以行註解加上註解",
            "keys": "Ctrl+/",
            "path": "程式碼 › 註解",
            "en": "Comment with Line Comment",
            "cn": "使用行注释进行注释"
          },
          {
            "tw": "以區塊註解加上註解",
            "keys": "Ctrl+Shift+/ / Ctrl+Shift+?",
            "path": "程式碼 › 註解",
            "en": "Comment with Block Comment",
            "cn": "使用块注释进行注释"
          },
          {
            "tw": "重複行或選取範圍",
            "keys": "Ctrl+D",
            "path": "編輯 › 行",
            "en": "Duplicate Line or Selection",
            "cn": "复制行或所选内容"
          },
          {
            "tw": "刪除行",
            "keys": "—",
            "path": "編輯 › 行",
            "en": "Delete Line",
            "cn": "删除行"
          },
          {
            "tw": "開始新行",
            "keys": "Shift+Enter",
            "path": "編輯 › 行",
            "en": "Start New Line",
            "cn": "开始新行"
          },
          {
            "tw": "在目前行之前開始新行",
            "keys": "Ctrl+Alt+Enter",
            "path": "編輯 › 行",
            "en": "Start New Line Before Current",
            "cn": "在当前行之前开始新行"
          }
        ]
      },
      {
        "start": 264,
        "title": "同時改好幾處",
        "text": "逐一加入相同文字，選多了就退回一個。也能在整塊欄位或多行末尾一起編輯。",
        "entries": [
          {
            "tw": "將下一個相符項目加入選取",
            "keys": "Alt+J",
            "path": "編輯 › 游標與選取範圍",
            "en": "Add Selection for Next Occurrence",
            "cn": "为下一个匹配项添加选择"
          },
          {
            "tw": "取消選取相符項目",
            "keys": "Alt+Shift+J",
            "path": "編輯 › 游標與選取範圍",
            "en": "Unselect Occurrence",
            "cn": "取消选择匹配项"
          },
          {
            "tw": "選取所有相符項目",
            "keys": "Ctrl+Alt+Shift+J",
            "path": "編輯 › 游標與選取範圍",
            "en": "Select All Occurrences",
            "cn": "选择所有匹配项"
          },
          {
            "tw": "擴大選取範圍",
            "keys": "Ctrl+W",
            "path": "編輯 › 游標與選取範圍",
            "en": "Extend Selection",
            "cn": "扩展选择"
          },
          {
            "tw": "縮小選取範圍",
            "keys": "Ctrl+Shift+W",
            "path": "編輯 › 游標與選取範圍",
            "en": "Shrink Selection",
            "cn": "缩小选择"
          },
          {
            "tw": "在選取行的結尾加入游標",
            "keys": "Alt+Shift+G",
            "path": "編輯 › 游標與選取範圍",
            "en": "Add Carets to Ends of Selected Lines",
            "cn": "在所选行的末尾添加插入符"
          },
          {
            "tw": "欄選取模式",
            "keys": "Alt+Shift+Ins",
            "path": "編輯 › 游標與選取範圍",
            "en": "Column Selection Mode",
            "cn": "列选择模式"
          }
        ]
      },
      {
        "start": 272,
        "title": "調換程式的順序",
        "text": "調整文字可以移動整行。要調換敘述或引數的位置，使用陳述式與元素的移動指令。",
        "entries": [
          {
            "tw": "上移行",
            "keys": "Alt+Shift+Up",
            "path": "編輯 › 行",
            "en": "Move Line Up",
            "cn": "上移行"
          },
          {
            "tw": "下移行",
            "keys": "Alt+Shift+Down",
            "path": "編輯 › 行",
            "en": "Move Line Down",
            "cn": "下移行"
          },
          {
            "tw": "上移陳述式",
            "keys": "Ctrl+Shift+Up",
            "path": "程式碼 › 移動",
            "en": "Move Statement Up",
            "cn": "上移语句"
          },
          {
            "tw": "下移陳述式",
            "keys": "Ctrl+Shift+Down",
            "path": "程式碼 › 移動",
            "en": "Move Statement Down",
            "cn": "下移语句"
          },
          {
            "tw": "將元素左移",
            "keys": "Ctrl+Alt+Shift+Left",
            "path": "程式碼 › 移動",
            "en": "Move Element Left",
            "cn": "左移元素"
          },
          {
            "tw": "將元素右移",
            "keys": "Ctrl+Alt+Shift+Right",
            "path": "程式碼 › 移動",
            "en": "Move Element Right",
            "cn": "右移元素"
          }
        ]
      },
      {
        "start": 280,
        "title": "一次選取整個區塊",
        "text": "利用成對括號和區塊邊界移動游標。需要一起帶走內容時，改用選取指令。",
        "entries": [
          {
            "tw": "將游標移至對應的括號",
            "keys": "Ctrl+Shift+M",
            "path": "編輯 › 游標與選取範圍",
            "en": "Move Caret to Matching Brace",
            "cn": "将插入符移到匹配的括号"
          },
          {
            "tw": "將游標移至程式碼區塊開頭",
            "keys": "Ctrl+[",
            "path": "編輯 › 游標與選取範圍",
            "en": "Move Caret to Code Block Start",
            "cn": "将插入符移到代码块开头"
          },
          {
            "tw": "將游標移至程式碼區塊結尾",
            "keys": "Ctrl+]",
            "path": "編輯 › 游標與選取範圍",
            "en": "Move Caret to Code Block End",
            "cn": "将插入符移到代码块结尾"
          },
          {
            "tw": "選取至程式碼區塊開頭",
            "keys": "Ctrl+Shift+[ / Ctrl+Shift+{",
            "path": "編輯 › 游標與選取範圍",
            "en": "Code Block Start with Selection",
            "cn": "选择到代码块开头"
          },
          {
            "tw": "選取至程式碼區塊結尾",
            "keys": "Ctrl+Shift+] / Ctrl+Shift+}",
            "path": "編輯 › 游標與選取範圍",
            "en": "Code Block End with Selection",
            "cn": "选择到代码块结尾"
          }
        ]
      },
      {
        "start": 288,
        "title": "調整換行與游標",
        "text": "從游標處拆開一行，也可合回去。只想調整閱讀位置時，讓目前行捲到畫面中央。",
        "entries": [
          {
            "tw": "捲動至中央",
            "keys": "Ctrl+M",
            "path": "編輯 › 游標與選取範圍",
            "en": "Scroll to Center",
            "cn": "滚动到中间"
          },
          {
            "tw": "向上 / 向下捲動",
            "keys": "Ctrl+Up / Ctrl+Down",
            "path": "編輯 › 游標與選取範圍",
            "en": "Scroll Up / Down",
            "cn": "向上/向下滚动"
          },
          {
            "tw": "切換插入/覆寫",
            "keys": "Insert",
            "path": "編輯 › 游標與選取範圍",
            "en": "Toggle Insert/Overwrite",
            "cn": "切换插入/改写"
          },
          {
            "tw": "分割行",
            "keys": "Ctrl+Enter",
            "path": "編輯 › 游標與選取範圍",
            "en": "Split Line",
            "cn": "拆分行"
          },
          {
            "tw": "跳出右括號/引號",
            "keys": "Tab",
            "path": "編輯 › 游標與選取範圍",
            "en": "Jump Outside Closing Bracket/Quote",
            "cn": "跳到右括号/引号之外"
          },
          {
            "tw": "合併行",
            "keys": "Ctrl+Shift+J",
            "path": "編輯 › 文字",
            "en": "Join Lines",
            "cn": "合并行"
          }
        ]
      },
      {
        "start": 296,
        "title": "把常用寫法存起來",
        "text": "用即時範本補出整段程式碼，或把選取的內容包進新結構。也能輪流試用附近的單字。",
        "entries": [
          {
            "tw": "插入即時範本…",
            "keys": "Ctrl+J",
            "path": "程式碼 › 程式碼補全",
            "en": "Insert Live Template…",
            "cn": "插入实时模板…"
          },
          {
            "tw": "用即時範本包圍…",
            "keys": "Ctrl+Alt+J",
            "path": "程式碼 › 程式碼補全",
            "en": "Surround with Live Template…",
            "cn": "使用实时模板环绕…"
          },
          {
            "tw": "循環展開單字",
            "keys": "Alt+/",
            "path": "編輯 › 文字",
            "en": "Cyclic Expand Word",
            "cn": "循环展开单词"
          },
          {
            "tw": "循環展開單字 (反向)",
            "keys": "Alt+Shift+/ / Alt+Shift+?",
            "path": "編輯 › 文字",
            "en": "Cyclic Expand Word (Backward)",
            "cn": "循环展开单词（向后）"
          },
          {
            "tw": "環繞…",
            "keys": "Ctrl+Alt+T",
            "path": "程式碼",
            "en": "Surround With…",
            "cn": "包围…"
          },
          {
            "tw": "解除包裝/移除…",
            "keys": "Ctrl+Shift+Del",
            "path": "程式碼",
            "en": "Unwrap/Remove…",
            "cn": "解包/移除…"
          }
        ]
      },
      {
        "start": 304,
        "title": "統一命名風格",
        "text": "選取名稱後切換命名風格。需要連使用處一起更新時，改用重構裡的重新命名。",
        "entries": [
          {
            "tw": "切換大小寫",
            "keys": "Ctrl+Shift+U",
            "path": "編輯 › 文字",
            "en": "Toggle Case",
            "cn": "切换大小写"
          },
          {
            "tw": "snake_case",
            "keys": "—",
            "path": "編輯 › 文字 › 命名風格",
            "en": "snake_case",
            "cn": "snake_case"
          },
          {
            "tw": "camelCase",
            "keys": "—",
            "path": "編輯 › 文字 › 命名風格",
            "en": "camelCase",
            "cn": "camelCase"
          },
          {
            "tw": "PascalCase",
            "keys": "—",
            "path": "編輯 › 文字 › 命名風格",
            "en": "PascalCase",
            "cn": "PascalCase"
          },
          {
            "tw": "kebab-case",
            "keys": "—",
            "path": "編輯 › 文字 › 命名風格",
            "en": "kebab-case",
            "cn": "kebab-case"
          },
          {
            "tw": "UPPER_SNAKE_CASE",
            "keys": "—",
            "path": "編輯 › 文字 › 命名風格",
            "en": "UPPER_SNAKE_CASE",
            "cn": "UPPER_SNAKE_CASE"
          }
        ]
      },
      {
        "start": 312,
        "title": "把重複操作錄下來",
        "text": "先錄下操作，在下一筆資料重播。大量整理文字時，可用統計資訊確認選取範圍。",
        "entries": [
          {
            "tw": "開始錄製巨集",
            "keys": "—",
            "path": "編輯 › 巨集",
            "en": "Start Macro Recording",
            "cn": "开始录制宏"
          },
          {
            "tw": "播放上一個巨集",
            "keys": "—",
            "path": "編輯 › 巨集",
            "en": "Play Back Last Macro",
            "cn": "回放上一个宏"
          },
          {
            "tw": "統計資訊…",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Statistics…",
            "cn": "统计…"
          }
        ]
      },
      {
        "start": 320,
        "title": "整理多行資料",
        "text": "自然排序會把編號 2 放在 10 前面。整理完再移除重複行、空白行或行尾空白。",
        "entries": [
          {
            "tw": "排序行",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Sort Lines",
            "cn": "排序行"
          },
          {
            "tw": "自然排序行",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Sort Lines Naturally",
            "cn": "自然排序行"
          },
          {
            "tw": "反轉行順序",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Reverse Lines",
            "cn": "反转行"
          },
          {
            "tw": "移除重複行",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Remove Duplicate Lines",
            "cn": "移除重复行"
          },
          {
            "tw": "移除空白行",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Remove Blank Lines",
            "cn": "移除空行"
          },
          {
            "tw": "移除行尾空白",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Trim Trailing Whitespace",
            "cn": "去除尾随空格"
          }
        ]
      },
      {
        "start": 328,
        "title": "統一縮排與欄位",
        "text": "依專案慣例轉換縮排。需要把文字排成欄位時，指定用來對齊的分隔符號。",
        "entries": [
          {
            "tw": "縮排轉為空格",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Indentation to Spaces",
            "cn": "缩进转为空格"
          },
          {
            "tw": "縮排轉為 Tab",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Indentation to Tabs",
            "cn": "缩进转为制表符"
          },
          {
            "tw": "依分隔符號對齊…",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Align by Delimiter…",
            "cn": "按分隔符对齐…"
          },
          {
            "tw": "將縮排轉換為空格",
            "keys": "—",
            "path": "縮排選單",
            "en": "Convert Indentation to Spaces",
            "cn": "将缩进转换为空格"
          },
          {
            "tw": "自動縮排行",
            "keys": "Ctrl+Alt+I",
            "path": "程式碼",
            "en": "Auto-Indent Lines",
            "cn": "自动缩进行"
          }
        ]
      },
      {
        "start": 336,
        "title": "轉換資料格式",
        "text": "網址參數可用 URL 編碼。遇到以 Base64 表示的內容，可以在編輯器裡解碼查看。",
        "entries": [
          {
            "tw": "Base64 編碼",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "Base64 Encode",
            "cn": "Base64 编码"
          },
          {
            "tw": "Base64 解碼",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "Base64 Decode",
            "cn": "Base64 解码"
          },
          {
            "tw": "URL 編碼",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "URL Encode",
            "cn": "URL 编码"
          },
          {
            "tw": "URL 解碼",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "URL Decode",
            "cn": "URL 解码"
          }
        ]
      },
      {
        "start": 344,
        "title": "在不同格式間搬字串",
        "text": "把文字放進 HTML 或 JSON 之前，先做相應的跳脫。需要閱讀原文時再反向轉換。",
        "entries": [
          {
            "tw": "HTML 跳脫",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "HTML Escape",
            "cn": "HTML 转义"
          },
          {
            "tw": "HTML 反跳脫",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "HTML Unescape",
            "cn": "HTML 反转义"
          },
          {
            "tw": "JSON 字串跳脫",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "JSON String Escape",
            "cn": "JSON 字符串转义"
          },
          {
            "tw": "JSON 字串反跳脫",
            "keys": "—",
            "path": "編輯 › 文字 › 編碼 / 解碼",
            "en": "JSON String Unescape",
            "cn": "JSON 字符串反转义"
          }
        ]
      },
      {
        "start": 352,
        "title": "換個進位看數字",
        "text": "選取數字後，切換十六進位、十進位或二進位。測試邊界時可以直接加一或減一。",
        "entries": [
          {
            "tw": "轉為十六進位",
            "keys": "—",
            "path": "編輯 › 文字 › 進位制",
            "en": "To Hexadecimal",
            "cn": "转为十六进制"
          },
          {
            "tw": "轉為十進位",
            "keys": "—",
            "path": "編輯 › 文字 › 進位制",
            "en": "To Decimal",
            "cn": "转为十进制"
          },
          {
            "tw": "轉為二進位",
            "keys": "—",
            "path": "編輯 › 文字 › 進位制",
            "en": "To Binary",
            "cn": "转为二进制"
          },
          {
            "tw": "數字加一",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Increment Number",
            "cn": "递增数字"
          },
          {
            "tw": "數字減一",
            "keys": "—",
            "path": "編輯 › 文字",
            "en": "Decrement Number",
            "cn": "递减数字"
          }
        ]
      },
      {
        "start": 360,
        "title": "找出適用的補全",
        "text": "開啟候選清單，看參數資訊或按型別挑選。想研究排序時，可以把候選權重寫進記錄。",
        "entries": [
          {
            "tw": "基本補全",
            "keys": "Ctrl+Space",
            "path": "程式碼 › 程式碼補全",
            "en": "Basic Completion",
            "cn": "基本补全"
          },
          {
            "tw": "第二次基本補全",
            "keys": "Ctrl+Alt+Space",
            "path": "程式碼 › 程式碼補全",
            "en": "Second Basic Completion",
            "cn": "第二次基本补全"
          },
          {
            "tw": "型別比對補全",
            "keys": "Ctrl+Shift+Space",
            "path": "程式碼 › 程式碼補全",
            "en": "Type-Matching Completion",
            "cn": "类型匹配补全"
          },
          {
            "tw": "將補全候選項目的權重寫入記錄",
            "keys": "Ctrl+Alt+Shift+W",
            "path": "檢視 › 開發者",
            "en": "Dump Lookup Element Weights to Log",
            "cn": "将补全候选项的权重写入日志"
          },
          {
            "tw": "完成目前陳述式",
            "keys": "Ctrl+Shift+Enter",
            "path": "程式碼",
            "en": "Complete Current Statement",
            "cn": "补全当前语句"
          },
          {
            "tw": "參數資訊",
            "keys": "Ctrl+P",
            "path": "程式碼",
            "en": "Parameter Info",
            "cn": "参数信息"
          }
        ]
      },
      {
        "start": 368,
        "title": "游標下的程式是什麼？",
        "text": "不離開目前檔案，查看型別、定義、文件和錯誤說明。需要時再開啟外部文件。",
        "entries": [
          {
            "tw": "快速文件",
            "keys": "Ctrl+Q",
            "path": "程式碼",
            "en": "Quick Documentation",
            "cn": "快速文档"
          },
          {
            "tw": "型別資訊",
            "keys": "Ctrl+Shift+P",
            "path": "程式碼 › 程式碼資訊",
            "en": "Type Info",
            "cn": "类型信息"
          },
          {
            "tw": "快速定義",
            "keys": "Ctrl+Shift+I",
            "path": "程式碼 › 程式碼資訊",
            "en": "Quick Definition",
            "cn": "快速定义"
          },
          {
            "tw": "內容資訊",
            "keys": "Alt+Q",
            "path": "程式碼 › 程式碼資訊",
            "en": "Context Info",
            "cn": "上下文信息"
          },
          {
            "tw": "錯誤描述",
            "keys": "Ctrl+F1",
            "path": "程式碼 › 分析程式碼",
            "en": "Error Description",
            "cn": "错误描述"
          },
          {
            "tw": "外部文件",
            "keys": "Shift+F1",
            "path": "檢視",
            "en": "External Documentation",
            "cn": "外部文档"
          }
        ]
      },
      {
        "start": 376,
        "title": "提交前整理程式",
        "text": "先檢查程式碼並逐項看修正建議。完成後整理匯入與格式，再核對實際差異。",
        "entries": [
          {
            "tw": "重新格式化程式碼",
            "keys": "Ctrl+Alt+L",
            "path": "程式碼",
            "en": "Reformat Code",
            "cn": "重新格式化代码"
          },
          {
            "tw": "顯示意圖動作",
            "keys": "Alt+Enter",
            "path": "程式碼",
            "en": "Show Intention Actions",
            "cn": "显示意图操作"
          },
          {
            "tw": "最佳化匯入",
            "keys": "Ctrl+Alt+O",
            "path": "程式碼",
            "en": "Optimize Imports",
            "cn": "优化导入"
          },
          {
            "tw": "重新格式化檔案…",
            "keys": "Ctrl+Alt+Shift+L",
            "path": "程式碼",
            "en": "Reformat File…",
            "cn": "重新格式化文件…"
          },
          {
            "tw": "檢查程式碼…",
            "keys": "Alt+Shift+I",
            "path": "程式碼 › 分析程式碼",
            "en": "Inspect Code…",
            "cn": "检查代码…"
          },
          {
            "tw": "執行指定檢查…",
            "keys": "Ctrl+Alt+Shift+I",
            "path": "程式碼 › 分析程式碼",
            "en": "Run Inspection…",
            "cn": "运行指定检查…"
          },
          {
            "tw": "設定目前檔案分析…",
            "keys": "Ctrl+Alt+Shift+H",
            "path": "程式碼 › 分析程式碼",
            "en": "Configure Current File Analysis…",
            "cn": "配置当前文件分析…"
          }
        ]
      },
      {
        "start": 384,
        "title": "先看檔案骨架",
        "text": "摺疊函式先看整體結構，找到要查的部分再展開。常一起閱讀的內容也能設成自訂區段。",
        "entries": [
          {
            "tw": "自訂摺疊區段…",
            "keys": "Ctrl+Alt+.",
            "path": "導覽 › 在此檔案中",
            "en": "Custom Folding Region…",
            "cn": "自定义折叠区域…"
          },
          {
            "tw": "展開",
            "keys": "Ctrl+= / Ctrl+Num++",
            "path": "程式碼 › 摺疊",
            "en": "Expand",
            "cn": "展开"
          },
          {
            "tw": "摺疊",
            "keys": "Ctrl+- / Ctrl+Num+-",
            "path": "程式碼 › 摺疊",
            "en": "Collapse",
            "cn": "折叠"
          },
          {
            "tw": "全部展開",
            "keys": "Ctrl+Shift++ / Ctrl+Shift+Num++",
            "path": "程式碼 › 摺疊",
            "en": "Expand All",
            "cn": "全部展开"
          },
          {
            "tw": "全部摺疊",
            "keys": "Ctrl+Shift+- / Ctrl+Shift+Num+-",
            "path": "程式碼 › 摺疊",
            "en": "Collapse All",
            "cn": "全部折叠"
          }
        ]
      },
      {
        "start": 392,
        "title": "只展開眼前的邏輯",
        "text": "摺疊選取範圍或游標所在區塊。想連裡面的結構一起處理，使用遞迴展開或摺疊。",
        "entries": [
          {
            "tw": "摺疊選取範圍",
            "keys": "Ctrl+.",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Fold Selection",
            "cn": "折叠所选内容"
          },
          {
            "tw": "摺疊程式碼區塊",
            "keys": "Ctrl+Shift+. / Ctrl+Shift+>",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Fold Code Block",
            "cn": "折叠代码块"
          },
          {
            "tw": "遞迴展開",
            "keys": "Ctrl+Alt+=",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand Recursively",
            "cn": "递归展开"
          },
          {
            "tw": "遞迴摺疊",
            "keys": "Ctrl+Alt+-",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Collapse Recursively",
            "cn": "递归折叠"
          }
        ]
      },
      {
        "start": 400,
        "title": "指定展開的深度",
        "text": "只想多看一層時，先按 Ctrl 和星號，再按數字。從第 1 層到第 5 層都能選。",
        "entries": [
          {
            "tw": "展開至第 1 層",
            "keys": "Ctrl+*, 1",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand to Level 1",
            "cn": "展开到第 1 级"
          },
          {
            "tw": "展開至第 2 層",
            "keys": "Ctrl+*, 2",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand to Level 2",
            "cn": "展开到第 2 级"
          },
          {
            "tw": "展開至第 3 層",
            "keys": "Ctrl+*, 3",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand to Level 3",
            "cn": "展开到第 3 级"
          },
          {
            "tw": "展開至第 4 層",
            "keys": "Ctrl+*, 4",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand to Level 4",
            "cn": "展开到第 4 级"
          },
          {
            "tw": "展開至第 5 層",
            "keys": "Ctrl+*, 5",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand to Level 5",
            "cn": "展开到第 5 级"
          }
        ]
      },
      {
        "start": 408,
        "title": "讓整份檔案同樣清楚",
        "text": "把相同深度套用到整份檔案。快捷鍵中的逗號表示先放開前一組按鍵，再按數字。",
        "entries": [
          {
            "tw": "全部展開至第 1 層",
            "keys": "Ctrl+Shift+*, 1",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand All to Level 1",
            "cn": "全部展开到第 1 级"
          },
          {
            "tw": "全部展開至第 2 層",
            "keys": "Ctrl+Shift+*, 2",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand All to Level 2",
            "cn": "全部展开到第 2 级"
          },
          {
            "tw": "全部展開至第 3 層",
            "keys": "Ctrl+Shift+*, 3",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand All to Level 3",
            "cn": "全部展开到第 3 级"
          },
          {
            "tw": "全部展開至第 4 層",
            "keys": "Ctrl+Shift+*, 4",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand All to Level 4",
            "cn": "全部展开到第 4 级"
          },
          {
            "tw": "全部展開至第 5 層",
            "keys": "Ctrl+Shift+*, 5",
            "path": "程式碼 › 摺疊 › 其他摺疊功能",
            "en": "Expand All to Level 5",
            "cn": "全部展开到第 5 级"
          }
        ]
      },
      {
        "start": 416,
        "title": "調整父子類別",
        "text": "先看哪些方法需要覆寫或實作。需要共用的成員可往上移，專用的則往下移。",
        "entries": [
          {
            "tw": "產生…",
            "keys": "Alt+Ins",
            "path": "程式碼 › 產生",
            "en": "Generate…",
            "cn": "生成…"
          },
          {
            "tw": "覆寫方法…",
            "keys": "Ctrl+O",
            "path": "程式碼 › 產生",
            "en": "Override Methods…",
            "cn": "重写方法…"
          },
          {
            "tw": "實作方法…",
            "keys": "Ctrl+I",
            "path": "程式碼 › 產生",
            "en": "Implement Methods…",
            "cn": "实现方法…"
          },
          {
            "tw": "將成員上移至父類別…",
            "keys": "—",
            "path": "重構",
            "en": "Pull Members Up…",
            "cn": "将成员上移至父类…"
          },
          {
            "tw": "將成員下移至子類別…",
            "keys": "—",
            "path": "重構",
            "en": "Push Members Down…",
            "cn": "将成员下移至子类…"
          }
        ]
      },
      {
        "start": 424,
        "title": "改名以前先看影響",
        "text": "重新命名或調整參數時，先確認使用處。需要更改型別時，另外查看型別遷移的預覽。",
        "entries": [
          {
            "tw": "重新命名…",
            "keys": "Shift+F6",
            "path": "重構",
            "en": "Rename…",
            "cn": "重命名…"
          },
          {
            "tw": "變更簽章…",
            "keys": "Ctrl+F6",
            "path": "重構",
            "en": "Change Signature…",
            "cn": "更改签名…"
          },
          {
            "tw": "型別遷移…",
            "keys": "Ctrl+Shift+F6",
            "path": "重構",
            "en": "Type Migration…",
            "cn": "类型迁移…"
          },
          {
            "tw": "就地重構選項…",
            "keys": "Alt+Shift+O",
            "path": "重構",
            "en": "In-place Refactoring Options…",
            "cn": "就地重构选项…"
          }
        ]
      },
      {
        "start": 432,
        "title": "從長函式拆出責任",
        "text": "把運費計算擷取成方法，再決定要放在哪裡。移除舊程式前，先檢查使用處。",
        "entries": [
          {
            "tw": "移動…",
            "keys": "F6",
            "path": "重構",
            "en": "Move…",
            "cn": "移动…"
          },
          {
            "tw": "將方法轉成函式…",
            "keys": "—",
            "path": "重構",
            "en": "Make Function from Method…",
            "cn": "将方法转换为函数…"
          },
          {
            "tw": "安全刪除…",
            "keys": "Alt+Del",
            "path": "重構",
            "en": "Safe Delete…",
            "cn": "安全删除…"
          },
          {
            "tw": "擷取方法…",
            "keys": "Ctrl+Alt+M",
            "path": "重構",
            "en": "Extract Method…",
            "cn": "提取方法…"
          }
        ]
      },
      {
        "start": 440,
        "title": "替數值取一個名字",
        "text": "把反覆出現的值引入為常數，也能擷取變數、欄位或參數。多餘的間接引用則可內嵌。",
        "entries": [
          {
            "tw": "引入變數…",
            "keys": "Ctrl+Alt+V",
            "path": "重構",
            "en": "Introduce Variable…",
            "cn": "引入变量…"
          },
          {
            "tw": "引入常數…",
            "keys": "Ctrl+Alt+C",
            "path": "重構",
            "en": "Introduce Constant…",
            "cn": "引入常量…"
          },
          {
            "tw": "引入欄位…",
            "keys": "Ctrl+Alt+F",
            "path": "重構",
            "en": "Introduce Field…",
            "cn": "引入字段…"
          },
          {
            "tw": "引入參數…",
            "keys": "Ctrl+Alt+P",
            "path": "重構",
            "en": "Introduce Parameter…",
            "cn": "引入形参…"
          },
          {
            "tw": "內嵌…",
            "keys": "Ctrl+Alt+N",
            "path": "重構",
            "en": "Inline…",
            "cn": "内联…"
          }
        ]
      },
      {
        "start": 448,
        "title": "選對執行目標",
        "text": "只想試這支檔案就執行目前檔案。需要固定參數或工作目錄，先編輯組態再執行。",
        "entries": [
          {
            "tw": "執行選取的組態",
            "keys": "Shift+F10",
            "path": "執行",
            "en": "Run Selected Configuration",
            "cn": "运行所选配置"
          },
          {
            "tw": "偵錯選取的組態",
            "keys": "Shift+F9",
            "path": "執行",
            "en": "Debug Selected Configuration",
            "cn": "调试所选配置"
          },
          {
            "tw": "執行目前檔案",
            "keys": "Ctrl+Shift+F10",
            "path": "執行",
            "en": "Run Current File",
            "cn": "运行当前文件"
          },
          {
            "tw": "偵錯目前檔案",
            "keys": "Ctrl+Shift+F9",
            "path": "執行",
            "en": "Debug Current File",
            "cn": "调试当前文件"
          },
          {
            "tw": "執行…",
            "keys": "Alt+Shift+F10",
            "path": "執行",
            "en": "Run…",
            "cn": "运行…"
          },
          {
            "tw": "編輯組態…",
            "keys": "—",
            "path": "執行",
            "en": "Edit Configurations…",
            "cn": "编辑配置…"
          },
          {
            "tw": "偵錯…",
            "keys": "Alt+Shift+F9",
            "path": "執行",
            "en": "Debug…",
            "cn": "调试…"
          }
        ]
      },
      {
        "start": 456,
        "title": "重跑前先確認目標",
        "text": "在工具列選好組態再啟動。處理多個背景工作時，先確認要停止的是哪一個。",
        "entries": [
          {
            "tw": "停止",
            "keys": "Ctrl+F2",
            "path": "執行",
            "en": "Stop",
            "cn": "停止"
          },
          {
            "tw": "重新執行",
            "keys": "Ctrl+F5",
            "path": "執行",
            "en": "Rerun",
            "cn": "重新运行"
          },
          {
            "tw": "停止背景處理程序…",
            "keys": "Ctrl+Shift+F2",
            "path": "執行",
            "en": "Stop Background Processes…",
            "cn": "停止后台进程…"
          },
          {
            "tw": "執行工具列",
            "keys": "—",
            "path": "工具列選單",
            "en": "Run toolbar",
            "cn": "运行工具栏"
          },
          {
            "tw": "執行",
            "keys": "—",
            "path": "主工具列",
            "en": "Run",
            "cn": "运行"
          },
          {
            "tw": "偵錯",
            "keys": "—",
            "path": "主工具列",
            "en": "Debug",
            "cn": "调试"
          },
          {
            "tw": "以涵蓋範圍執行",
            "keys": "—",
            "path": "主工具列",
            "en": "Run with Coverage",
            "cn": "使用覆盖率运行"
          },
          {
            "tw": "停止",
            "keys": "—",
            "path": "主工具列",
            "en": "Stop",
            "cn": "停止"
          },
          {
            "tw": "隨處搜尋",
            "keys": "—",
            "path": "主工具列",
            "en": "Search Everywhere",
            "cn": "随处搜索"
          },
          {
            "tw": "停止",
            "keys": "—",
            "path": "偵錯工具列",
            "en": "Stop",
            "cn": "停止"
          }
        ]
      },
      {
        "start": 464,
        "title": "只停在有用的地方",
        "text": "設定一般或暫時中斷點。要追查例外，可以選擇在引發時或未被攔截時停下來。",
        "entries": [
          {
            "tw": "切換行中斷點",
            "keys": "Ctrl+F8",
            "path": "執行 › 中斷點",
            "en": "Toggle Line Breakpoint",
            "cn": "切换行断点"
          },
          {
            "tw": "略過中斷點",
            "keys": "—",
            "path": "執行 › 中斷點",
            "en": "Mute Breakpoints",
            "cn": "将断点设为静音"
          },
          {
            "tw": "引發例外狀況時停止",
            "keys": "—",
            "path": "執行 › 中斷點 › 例外狀況中斷點",
            "en": "Stop on Raised Exceptions",
            "cn": "在引发异常时停止"
          },
          {
            "tw": "發生未攔截的例外狀況時停止",
            "keys": "—",
            "path": "執行 › 中斷點 › 例外狀況中斷點",
            "en": "Stop on Uncaught Exceptions",
            "cn": "在未捕获的异常时停止"
          },
          {
            "tw": "切換暫時行中斷點",
            "keys": "Ctrl+Alt+Shift+F8",
            "path": "執行 › 中斷點",
            "en": "Toggle Temporary Line Breakpoint",
            "cn": "切换临时行断点"
          },
          {
            "tw": "檢視中斷點…",
            "keys": "Ctrl+Shift+F8",
            "path": "執行 › 中斷點",
            "en": "View Breakpoints…",
            "cn": "查看断点…"
          }
        ]
      },
      {
        "start": 472,
        "title": "沿著呼叫逐步檢查",
        "text": "逐步進入函式，或略過已確認的計算。看完區域變數後，跳離函式回到呼叫端。",
        "entries": [
          {
            "tw": "繼續執行程式",
            "keys": "F9",
            "path": "執行 › 偵錯動作",
            "en": "Resume Program",
            "cn": "恢复程序"
          },
          {
            "tw": "暫停程式",
            "keys": "—",
            "path": "執行 › 偵錯動作",
            "en": "Pause Program",
            "cn": "暂停程序"
          },
          {
            "tw": "不進入函式",
            "keys": "F8",
            "path": "執行 › 偵錯動作",
            "en": "Step Over",
            "cn": "步过"
          },
          {
            "tw": "逐步執行",
            "keys": "F7",
            "path": "執行 › 偵錯動作",
            "en": "Step Into",
            "cn": "步入"
          },
          {
            "tw": "跳離函式",
            "keys": "Shift+F8",
            "path": "執行 › 偵錯動作",
            "en": "Step Out",
            "cn": "步出"
          },
          {
            "tw": "智慧逐步執行",
            "keys": "Shift+F7",
            "path": "執行 › 偵錯動作",
            "en": "Smart Step Into",
            "cn": "智能步入"
          }
        ]
      },
      {
        "start": 480,
        "title": "移動到指定位置",
        "text": "要依序執行到某一行，使用執行至游標處。直接跳到游標處可能略過中間的程式。",
        "entries": [
          {
            "tw": "強制逐步執行",
            "keys": "Alt+Shift+F7",
            "path": "執行 › 偵錯動作",
            "en": "Force Step Into",
            "cn": "强制步入"
          },
          {
            "tw": "強制不進入函式",
            "keys": "Alt+Shift+F8",
            "path": "執行 › 偵錯動作",
            "en": "Force Step Over",
            "cn": "强制步过"
          },
          {
            "tw": "執行至游標處",
            "keys": "Alt+F9",
            "path": "執行 › 偵錯動作",
            "en": "Run to Cursor",
            "cn": "运行到光标处"
          },
          {
            "tw": "跳到游標處",
            "keys": "—",
            "path": "執行 › 偵錯動作",
            "en": "Jump to Cursor",
            "cn": "跳到光标处"
          },
          {
            "tw": "顯示執行點",
            "keys": "Alt+F10",
            "path": "執行 › 偵錯動作",
            "en": "Show Execution Point",
            "cn": "显示执行点"
          },
          {
            "tw": "強制執行至游標處",
            "keys": "Ctrl+Alt+F9",
            "path": "執行 › 偵錯動作",
            "en": "Force Run to Cursor",
            "cn": "强制运行到光标处"
          }
        ]
      },
      {
        "start": 488,
        "title": "在停點核對條件",
        "text": "查看行內數值，評估條件是否成立。交給代理前先選擇要附上的停點資料。",
        "entries": [
          {
            "tw": "評估運算式…",
            "keys": "Alt+F8",
            "path": "執行 › 偵錯動作",
            "en": "Evaluate Expression…",
            "cn": "计算表达式…"
          },
          {
            "tw": "選擇要交辦的停點資料…",
            "keys": "—",
            "path": "執行",
            "en": "Choose Stop Details for Handoff…",
            "cn": "选择要交接的停止点信息…"
          },
          {
            "tw": "快速計算運算式",
            "keys": "Ctrl+Alt+F8",
            "path": "執行 › 偵錯動作",
            "en": "Quick Evaluate Expression",
            "cn": "快速计算表达式"
          },
          {
            "tw": "在程式碼中顯示值",
            "keys": "—",
            "path": "偵錯視窗",
            "en": "Show Values Inline",
            "cn": "在代码中显示值"
          },
          {
            "tw": "只偵錯自己的程式碼",
            "keys": "—",
            "path": "偵錯視窗",
            "en": "Just My Code",
            "cn": "仅我的代码"
          },
          {
            "tw": "偵錯子程序",
            "keys": "—",
            "path": "偵錯視窗",
            "en": "Debug Child Processes",
            "cn": "调试子进程"
          }
        ]
      },
      {
        "start": 496,
        "title": "接上另一個程序",
        "text": "依目標選擇 Python 程序、遠端主機、Node.js 或 Chrome。先確認對方已開啟偵錯。",
        "entries": [
          {
            "tw": "在遠端主機上偵錯…",
            "keys": "—",
            "path": "執行 › 附加",
            "en": "Debug on Remote Host…",
            "cn": "在远程主机上调试…"
          },
          {
            "tw": "附加至 debugpy…",
            "keys": "—",
            "path": "執行 › 附加",
            "en": "Attach to debugpy…",
            "cn": "附加到 debugpy…"
          },
          {
            "tw": "附加至處理程序…",
            "keys": "Ctrl+Alt+F5",
            "path": "執行 › 附加",
            "en": "Attach to Process…",
            "cn": "附加到进程…"
          },
          {
            "tw": "使用 Node.js 偵錯 JavaScript",
            "keys": "—",
            "path": "執行 › JavaScript",
            "en": "Debug JavaScript with Node.js",
            "cn": "使用 Node.js 调试 JavaScript"
          },
          {
            "tw": "連線到 Chrome…",
            "keys": "—",
            "path": "執行 › JavaScript",
            "en": "Connect to Chrome…",
            "cn": "连接到 Chrome…"
          },
          {
            "tw": "Node.js 直譯器…",
            "keys": "—",
            "path": "執行 › JavaScript",
            "en": "Node.js Interpreter…",
            "cn": "Node.js 解释器…"
          }
        ]
      },
      {
        "start": 504,
        "title": "先跑一個檔案，再跑全套",
        "text": "先重跑目前檔案裡的測試，再跑整個專案。用涵蓋率檢查新寫的條件有沒有執行到。",
        "entries": [
          {
            "tw": "執行目前檔案中的測試",
            "keys": "—",
            "path": "執行 › 測試",
            "en": "Run Tests in Current File",
            "cn": "运行当前文件中的测试"
          },
          {
            "tw": "執行專案中的所有測試",
            "keys": "—",
            "path": "執行 › 測試",
            "en": "Run All Tests in Project",
            "cn": "运行项目中的所有测试"
          },
          {
            "tw": "重新執行測試",
            "keys": "Alt+Shift+R",
            "path": "執行 › 測試",
            "en": "Rerun Tests",
            "cn": "重新运行测试"
          },
          {
            "tw": "測試",
            "keys": "Alt+Shift+8",
            "path": "檢視 › 工具視窗",
            "en": "Tests",
            "cn": "测试"
          },
          {
            "tw": "以涵蓋範圍執行",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析",
            "en": "Run with Coverage",
            "cn": "使用覆盖率运行"
          },
          {
            "tw": "顯示程式碼涵蓋範圍資料",
            "keys": "Ctrl+Alt+F6",
            "path": "執行 › 涵蓋範圍與效能分析",
            "en": "Show Code Coverage Data",
            "cn": "显示代码覆盖率数据"
          }
        ]
      },
      {
        "start": 512,
        "title": "取得專案的最新狀態",
        "text": "先擷取遠端資訊，再決定是否更新目前分支。重新整理狀態可以查看工作目錄的新變動。",
        "entries": [
          {
            "tw": "從版本控制取得…",
            "keys": "—",
            "path": "Git",
            "en": "Get from Version Control…",
            "cn": "从版本控制获取…"
          },
          {
            "tw": "擷取",
            "keys": "—",
            "path": "Git",
            "en": "Fetch",
            "cn": "获取"
          },
          {
            "tw": "更新專案…",
            "keys": "Ctrl+T",
            "path": "Git",
            "en": "Update Project…",
            "cn": "更新项目…"
          },
          {
            "tw": "重新整理狀態",
            "keys": "—",
            "path": "Git",
            "en": "Refresh Status",
            "cn": "刷新状态"
          },
          {
            "tw": "VCS 操作快顯視窗…",
            "keys": "Alt+`",
            "path": "Git",
            "en": "VCS Operations Popup…",
            "cn": "VCS 操作弹出窗口…"
          }
        ]
      },
      {
        "start": 520,
        "title": "讓修正各自進行",
        "text": "用分支整理修改，用工作樹同時開啟不同版本。另有子模組管理和 Rebase 操作。",
        "entries": [
          {
            "tw": "分支…",
            "keys": "Ctrl+Shift+` / Ctrl+~",
            "path": "Git",
            "en": "Branches…",
            "cn": "分支…"
          },
          {
            "tw": "新增分支…",
            "keys": "—",
            "path": "Git",
            "en": "New Branch…",
            "cn": "新建分支…"
          },
          {
            "tw": "Rebase…",
            "keys": "—",
            "path": "Git",
            "en": "Rebase…",
            "cn": "Rebase…"
          },
          {
            "tw": "工作樹…",
            "keys": "—",
            "path": "Git",
            "en": "Worktrees…",
            "cn": "工作树…"
          },
          {
            "tw": "Submodule…",
            "keys": "—",
            "path": "Git",
            "en": "Submodules…",
            "cn": "Submodule…"
          }
        ]
      },
      {
        "start": 528,
        "title": "這一行是誰改的？",
        "text": "用 Git Blame 查這一行的來源，再開啟檔案歷史。也能與分支或指定版本逐行比較。",
        "entries": [
          {
            "tw": "以 Git Blame 標註",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Annotate with Git Blame",
            "cn": "使用 Git Blame 注解"
          },
          {
            "tw": "顯示目前檔案的歷史記錄",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Show History for Current File",
            "cn": "显示当前文件的历史记录"
          },
          {
            "tw": "與分支比較…",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Compare with Branch…",
            "cn": "与分支比较…"
          },
          {
            "tw": "與修訂版本比較…",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Compare with Revision…",
            "cn": "与修订比较…"
          },
          {
            "tw": "Git 記錄",
            "keys": "Alt+9",
            "path": "Git",
            "en": "Git Log",
            "cn": "Git 日志"
          }
        ]
      },
      {
        "start": 536,
        "title": "只還原要撤掉的行",
        "text": "在修改之間前後移動。只要撤掉其中一處，先確認範圍，再選還原游標所在行。",
        "entries": [
          {
            "tw": "顯示差異",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Show Diff",
            "cn": "显示差异"
          },
          {
            "tw": "還原游標所在行",
            "keys": "Ctrl+Alt+Z",
            "path": "Git › 變更",
            "en": "Rollback Lines at Caret",
            "cn": "回滚插入符处的行"
          },
          {
            "tw": "下一個變更",
            "keys": "Ctrl+Alt+Shift+Down",
            "path": "Git › 變更",
            "en": "Next Change",
            "cn": "下一个更改"
          },
          {
            "tw": "上一個變更",
            "keys": "Ctrl+Alt+Shift+Up",
            "path": "Git › 變更",
            "en": "Previous Change",
            "cn": "上一个更改"
          },
          {
            "tw": "將檔案加入 VCS",
            "keys": "Ctrl+Alt+A",
            "path": "Git › 目前檔案",
            "en": "Add File to VCS",
            "cn": "将文件添加到 VCS"
          },
          {
            "tw": "還原檔案…",
            "keys": "—",
            "path": "Git › 目前檔案",
            "en": "Rollback File…",
            "cn": "回滚文件…"
          }
        ]
      },
      {
        "start": 544,
        "title": "臨時要切換任務",
        "text": "用 Git 暫存變更，或把修改放到編輯器的擱置清單。切回來時從同一處取回。",
        "entries": [
          {
            "tw": "暫存變更…",
            "keys": "—",
            "path": "Git › 未提交的變更",
            "en": "Stash Changes…",
            "cn": "储藏更改…"
          },
          {
            "tw": "取回暫存的變更…",
            "keys": "—",
            "path": "Git › 未提交的變更",
            "en": "Unstash Changes…",
            "cn": "取消储藏更改…"
          },
          {
            "tw": "擱置變更…",
            "keys": "—",
            "path": "Git › 未提交的變更",
            "en": "Shelve Changes…",
            "cn": "搁置更改…"
          },
          {
            "tw": "顯示擱置",
            "keys": "—",
            "path": "Git › 未提交的變更",
            "en": "Show Shelf",
            "cn": "显示搁置"
          },
          {
            "tw": "擱置變更…",
            "keys": "—",
            "path": "提交視窗",
            "en": "Shelve Changes…",
            "cn": "搁置更改…"
          }
        ]
      },
      {
        "start": 552,
        "title": "挑回擱置的修正",
        "text": "在擱置視窗檢查內容、重新命名或取回修改。確認套用成功後再清理已完成的項目。",
        "entries": [
          {
            "tw": "取回擱置",
            "keys": "—",
            "path": "擱置視窗",
            "en": "Unshelve",
            "cn": "取回搁置"
          },
          {
            "tw": "顯示差異",
            "keys": "—",
            "path": "擱置視窗",
            "en": "Show Diff",
            "cn": "显示差异"
          },
          {
            "tw": "重新命名…",
            "keys": "—",
            "path": "擱置視窗",
            "en": "Rename…",
            "cn": "重命名…"
          },
          {
            "tw": "刪除…",
            "keys": "—",
            "path": "擱置視窗",
            "en": "Delete…",
            "cn": "删除…"
          },
          {
            "tw": "從擱置中移除成功套用的檔案",
            "keys": "—",
            "path": "擱置視窗",
            "en": "Remove Successfully Applied Files from the Shelf",
            "cn": "从搁置中移除成功应用的文件"
          }
        ]
      },
      {
        "start": 560,
        "title": "把不同任務分開",
        "text": "替兩件事建立不同變更清單。即使寫在同一個檔案裡，也能只搬動選取的行。",
        "entries": [
          {
            "tw": "新增變更清單…",
            "keys": "—",
            "path": "提交視窗",
            "en": "New Changelist…",
            "cn": "新建变更列表…"
          },
          {
            "tw": "編輯變更清單…",
            "keys": "F2",
            "path": "提交視窗",
            "en": "Edit Changelist…",
            "cn": "编辑变更列表…"
          },
          {
            "tw": "刪除變更清單…",
            "keys": "—",
            "path": "提交視窗",
            "en": "Delete Changelist…",
            "cn": "删除变更列表…"
          },
          {
            "tw": "設為使用中的變更清單",
            "keys": "Ctrl+Space",
            "path": "提交視窗",
            "en": "Set Active Changelist",
            "cn": "设为活动变更列表"
          },
          {
            "tw": "移至其他變更清單…",
            "keys": "Alt+Shift+M",
            "path": "提交視窗",
            "en": "Move to Another Changelist…",
            "cn": "移至其他变更列表…"
          },
          {
            "tw": "將選取行移至其他變更清單…",
            "keys": "Alt+Shift+M",
            "path": "Git › 變更",
            "en": "Move Lines to Another Changelist…",
            "cn": "将所选行移至其他变更列表…"
          }
        ]
      },
      {
        "start": 568,
        "title": "確認這次要提交什麼",
        "text": "在提交工具視窗按目錄或模組分組。查看尚未納入版本控制的檔案，避免漏掉新測試。",
        "entries": [
          {
            "tw": "依目錄分組",
            "keys": "Ctrl+Alt+P",
            "path": "提交視窗",
            "en": "Group by Directory",
            "cn": "按目录分组"
          },
          {
            "tw": "依模組分組",
            "keys": "Ctrl+Alt+M",
            "path": "提交視窗",
            "en": "Group by Module",
            "cn": "按模块分组"
          },
          {
            "tw": "顯示未納入版本控制的檔案",
            "keys": "—",
            "path": "提交視窗",
            "en": "Show Unversioned Files",
            "cn": "显示未纳入版本控制的文件"
          },
          {
            "tw": "提交工具視窗",
            "keys": "Alt+0",
            "path": "Git",
            "en": "Commit Tool Window",
            "cn": "提交工具窗口"
          },
          {
            "tw": "提交…",
            "keys": "Ctrl+K",
            "path": "Git",
            "en": "Commit…",
            "cn": "提交…"
          }
        ]
      },
      {
        "start": 576,
        "title": "寫好提交訊息",
        "text": "從歷史訊息找回常用說明。選擇修改上次提交前，先確認是否真的要改寫那一筆。",
        "entries": [
          {
            "tw": "加入 Signed-off-by 簽署資訊",
            "keys": "—",
            "path": "提交視窗",
            "en": "Add Signed-off-by Trailer",
            "cn": "添加 Signed-off-by 签署信息"
          },
          {
            "tw": "切換修改上次提交",
            "keys": "Alt+M",
            "path": "提交視窗",
            "en": "Toggle Amend",
            "cn": "切换修改上次提交"
          },
          {
            "tw": "提交訊息歷史紀錄",
            "keys": "Ctrl+M",
            "path": "提交視窗",
            "en": "Commit Message History",
            "cn": "提交消息历史记录"
          },
          {
            "tw": "提交並推送…",
            "keys": "—",
            "path": "提交視窗",
            "en": "Commit and Push…",
            "cn": "提交并推送…"
          }
        ]
      },
      {
        "start": 584,
        "title": "送出合併請求",
        "text": "有衝突先解決，再把分支推送出去。可建立新請求，或打開清單檢查同事的修改。",
        "entries": [
          {
            "tw": "推送…",
            "keys": "Ctrl+Shift+K",
            "path": "Git",
            "en": "Push…",
            "cn": "推送…"
          },
          {
            "tw": "解決衝突…",
            "keys": "—",
            "path": "Git",
            "en": "Resolve Conflicts…",
            "cn": "解决冲突…"
          },
          {
            "tw": "檢視 Pull Request",
            "keys": "—",
            "path": "Git › GitHub 與 GitLab",
            "en": "View Pull Requests",
            "cn": "查看 Pull Request"
          },
          {
            "tw": "建立 Pull Request…",
            "keys": "—",
            "path": "Git › GitHub 與 GitLab",
            "en": "Create Pull Request…",
            "cn": "创建 Pull Request…"
          },
          {
            "tw": "Pull Request",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Pull Requests",
            "cn": "Pull Request"
          }
        ]
      },
      {
        "start": 592,
        "title": "回到剛才的進度",
        "text": "離開一件工作前先儲存情境。下次載入時就能接續原來的檔案，不必重新找一遍。",
        "entries": [
          {
            "tw": "儲存情境…",
            "keys": "Alt+Shift+S",
            "path": "工具 › 工作與情境",
            "en": "Save Context…",
            "cn": "保存上下文…"
          },
          {
            "tw": "載入情境…",
            "keys": "Alt+Shift+L",
            "path": "工具 › 工作與情境",
            "en": "Load Context…",
            "cn": "加载上下文…"
          },
          {
            "tw": "清除情境",
            "keys": "Alt+Shift+X",
            "path": "工具 › 工作與情境",
            "en": "Clear Context",
            "cn": "清除上下文"
          },
          {
            "tw": "刪除情境…",
            "keys": "—",
            "path": "工具 › 工作與情境",
            "en": "Delete Context…",
            "cn": "删除上下文…"
          }
        ]
      },
      {
        "start": 600,
        "title": "從議題開始交辦",
        "text": "先設定議題系統。開啟工作後，可以把議題交給代理，並在通知裡查看新消息。",
        "entries": [
          {
            "tw": "開啟工作…",
            "keys": "Alt+Shift+N",
            "path": "工具 › 工作與情境",
            "en": "Open Task…",
            "cn": "打开任务…"
          },
          {
            "tw": "讓代理處理議題…",
            "keys": "—",
            "path": "工具 › 工作與情境",
            "en": "Start Agent on Issue…",
            "cn": "让代理处理议题…"
          },
          {
            "tw": "設定議題系統…",
            "keys": "—",
            "path": "工具 › 工作與情境",
            "en": "Configure Issue Tracker…",
            "cn": "配置议题系统…"
          },
          {
            "tw": "通知",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Notifications",
            "cn": "通知"
          }
        ]
      },
      {
        "start": 608,
        "title": "試跑一小段程式",
        "text": "用終端機執行指令，或將選取的程式送到 Python 主控台。不同任務可分開終端機分頁。",
        "entries": [
          {
            "tw": "終端機",
            "keys": "Alt+F12",
            "path": "檢視 › 工具視窗",
            "en": "Terminal",
            "cn": "终端"
          },
          {
            "tw": "Python 主控台",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Python Console",
            "cn": "Python 控制台"
          },
          {
            "tw": "新增終端機分頁",
            "keys": "Ctrl+Shift+T",
            "path": "終端機",
            "en": "New Terminal Tab",
            "cn": "新建终端标签页"
          },
          {
            "tw": "在 Python 主控台中執行選取範圍",
            "keys": "Alt+Shift+E",
            "path": "工具 › Python",
            "en": "Execute Selection in Python Console",
            "cn": "在 Python 控制台中执行所选内容"
          }
        ]
      },
      {
        "start": 616,
        "title": "把回傳資料攤開看",
        "text": "在資料庫視窗核對訂單，將結果匯出為文字。看趨勢時也能開啟圖表或繪圖視窗。",
        "entries": [
          {
            "tw": "繪圖",
            "keys": "—",
            "path": "工具視窗",
            "en": "Plots",
            "cn": "绘图"
          },
          {
            "tw": "圖表",
            "keys": "—",
            "path": "工具",
            "en": "Charts",
            "cn": "图表"
          },
          {
            "tw": "資料庫",
            "keys": "—",
            "path": "工具",
            "en": "Database",
            "cn": "数据库"
          },
          {
            "tw": "匯出至文字檔…",
            "keys": "Alt+O",
            "path": "工具",
            "en": "Export to Text File…",
            "cn": "导出到文本文件…"
          }
        ]
      },
      {
        "start": 624,
        "title": "哪個函式最耗時？",
        "text": "先用內建工具分析。要分辨等待和運算時間，可選 yappi 的實際時間或 CPU 時間模式。",
        "entries": [
          {
            "tw": "分析效能",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析",
            "en": "Profile",
            "cn": "分析性能"
          },
          {
            "tw": "cProfile（內建）",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析 › 使用分析工具",
            "en": "cProfile (built in)",
            "cn": "cProfile（内置）"
          },
          {
            "tw": "yappi（實際時間）",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析 › 使用分析工具",
            "en": "yappi (wall clock)",
            "cn": "yappi（实际时间）"
          },
          {
            "tw": "yappi（CPU 時間）",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析 › 使用分析工具",
            "en": "yappi (CPU time)",
            "cn": "yappi（CPU 时间）"
          },
          {
            "tw": "pyinstrument（取樣）",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析 › 使用分析工具",
            "en": "pyinstrument (sampling)",
            "cn": "pyinstrument（采样）"
          }
        ]
      },
      {
        "start": 632,
        "title": "重複測量同一段操作",
        "text": "用基準測試比較程式耗時。要量編輯器本身的操作，從說明選單執行效能腳本。",
        "entries": [
          {
            "tw": "基準測試…",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析",
            "en": "Benchmark…",
            "cn": "基准测试…"
          },
          {
            "tw": "顯示效能分析器",
            "keys": "—",
            "path": "執行 › 涵蓋範圍與效能分析",
            "en": "Show Profiler",
            "cn": "显示性能分析器"
          },
          {
            "tw": "執行效能腳本…",
            "keys": "—",
            "path": "說明",
            "en": "Run Performance Script…",
            "cn": "运行性能脚本…"
          }
        ]
      },
      {
        "start": 640,
        "title": "核對網頁與 API",
        "text": "從網頁切到 HTTP 請求，查看先前的回應。用 JSONPath 找到要核對的運費欄位。",
        "entries": [
          {
            "tw": "在瀏覽器中開啟",
            "keys": "Alt+F2",
            "path": "檢視",
            "en": "Open in Browser",
            "cn": "在浏览器中打开"
          },
          {
            "tw": "網頁瀏覽器",
            "keys": "—",
            "path": "檢視",
            "en": "Web Browser",
            "cn": "网页浏览器"
          },
          {
            "tw": "在 HTTP Client 建立請求",
            "keys": "—",
            "path": "工具 › HTTP Client",
            "en": "Create Request in HTTP Client",
            "cn": "在 HTTP Client 创建请求"
          },
          {
            "tw": "顯示 HTTP 請求記錄",
            "keys": "—",
            "path": "工具 › HTTP Client",
            "en": "Show HTTP Requests History",
            "cn": "显示 HTTP 请求历史"
          },
          {
            "tw": "JSONPath",
            "keys": "—",
            "path": "工具",
            "en": "JSONPath",
            "cn": "JSONPath"
          }
        ]
      },
      {
        "start": 648,
        "title": "從網址回到程式",
        "text": "用端點清單尋找路由。Django 專案能執行管理任務，字串內的另一種語言可單獨編輯。",
        "entries": [
          {
            "tw": "端點",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Endpoints",
            "cn": "端点"
          },
          {
            "tw": "執行 manage.py 任務…",
            "keys": "Ctrl+Alt+R",
            "path": "工具 › Django",
            "en": "Run manage.py Task…",
            "cn": "运行 manage.py 任务…"
          },
          {
            "tw": "編輯內嵌程式碼…",
            "keys": "—",
            "path": "程式碼",
            "en": "Edit Injected Code…",
            "cn": "编辑嵌入的代码…"
          },
          {
            "tw": "語言注入",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Language Injection",
            "cn": "语言注入"
          }
        ]
      },
      {
        "start": 656,
        "title": "邊寫文件邊看結果",
        "text": "打開 Markdown 預覽，在原文、左右並排和單獨預覽之間切換。",
        "entries": [
          {
            "tw": "僅編輯器",
            "keys": "—",
            "path": "檢視 › Markdown 預覽",
            "en": "Editor Only",
            "cn": "仅编辑器"
          },
          {
            "tw": "編輯器與預覽",
            "keys": "—",
            "path": "檢視 › Markdown 預覽",
            "en": "Editor and Preview",
            "cn": "编辑器和预览"
          },
          {
            "tw": "僅預覽",
            "keys": "—",
            "path": "檢視 › Markdown 預覽",
            "en": "Preview Only",
            "cn": "仅预览"
          },
          {
            "tw": "切換 Markdown 預覽",
            "keys": "Ctrl+Alt+Q",
            "path": "檢視 › Markdown 預覽",
            "en": "Toggle Markdown Preview",
            "cn": "切换 Markdown 预览"
          }
        ]
      },
      {
        "start": 664,
        "title": "接上遠端專案",
        "text": "選擇遠端主機後開啟專案。從主機同步檔案，並在遠端終端機確認工作位置。",
        "entries": [
          {
            "tw": "遠端主機",
            "keys": "—",
            "path": "工具",
            "en": "Remote Hosts",
            "cn": "远程主机"
          },
          {
            "tw": "開啟遠端專案…",
            "keys": "—",
            "path": "工具 › 遠端開發",
            "en": "Open Remote Project…",
            "cn": "打开远程项目…"
          },
          {
            "tw": "從遠端同步",
            "keys": "—",
            "path": "工具 › 遠端開發",
            "en": "Synchronize from Remote",
            "cn": "从远程同步"
          },
          {
            "tw": "開啟遠端終端機",
            "keys": "—",
            "path": "工具 › 遠端開發",
            "en": "Open Remote Terminal",
            "cn": "打开远程终端"
          }
        ]
      },
      {
        "start": 672,
        "title": "把修改傳到指定主機",
        "text": "先確認部署目標。要傳單一檔案或整批變更，可以分開操作。也能設定存檔時上傳。",
        "entries": [
          {
            "tw": "上傳變更的檔案…",
            "keys": "—",
            "path": "工具 › 部署",
            "en": "Upload Changed Files…",
            "cn": "上传已更改的文件…"
          },
          {
            "tw": "上傳目前的檔案",
            "keys": "—",
            "path": "工具 › 部署",
            "en": "Upload Current File",
            "cn": "上传当前文件"
          },
          {
            "tw": "儲存時自動上傳",
            "keys": "—",
            "path": "工具 › 部署",
            "en": "Automatic Upload on Save",
            "cn": "保存时自动上传"
          },
          {
            "tw": "選擇部署主機…",
            "keys": "—",
            "path": "工具 › 部署",
            "en": "Choose Deployment Host…",
            "cn": "选择部署主机…"
          }
        ]
      },
      {
        "start": 680,
        "title": "在容器裡工作",
        "text": "用開發容器開啟專案，在容器裡執行指令。需要調整環境時可重建，再切回本機。",
        "entries": [
          {
            "tw": "服務",
            "keys": "Alt+8",
            "path": "執行",
            "en": "Services",
            "cn": "服务"
          },
          {
            "tw": "在 Dev Container 中開啟…",
            "keys": "—",
            "path": "工具 › Dev Container",
            "en": "Open in Dev Container…",
            "cn": "在 Dev Container 中打开…"
          },
          {
            "tw": "重建 Dev Container…",
            "keys": "—",
            "path": "工具 › Dev Container",
            "en": "Rebuild Dev Container…",
            "cn": "重建 Dev Container…"
          },
          {
            "tw": "Dev Container 終端機",
            "keys": "—",
            "path": "工具 › Dev Container",
            "en": "Dev Container Terminal",
            "cn": "Dev Container 终端"
          },
          {
            "tw": "回到這台電腦",
            "keys": "—",
            "path": "工具 › Dev Container",
            "en": "Return to This Computer",
            "cn": "回到这台电脑"
          }
        ]
      },
      {
        "start": 688,
        "title": "把程式帶到開發板",
        "text": "用 MicroPython 試跑目前的檔案。要把程式留在開發板上，再選擇上傳檔案或專案。",
        "entries": [
          {
            "tw": "MicroPython",
            "keys": "—",
            "path": "工具",
            "en": "MicroPython",
            "cn": "MicroPython"
          },
          {
            "tw": "執行／停止",
            "keys": "—",
            "path": "MicroPython 面板",
            "en": "Run / Stop",
            "cn": "运行／停止"
          },
          {
            "tw": "上傳檔案／上傳專案",
            "keys": "—",
            "path": "MicroPython 面板",
            "en": "Upload file / project",
            "cn": "上传文件／上传项目"
          },
          {
            "tw": "開啟 REPL",
            "keys": "—",
            "path": "MicroPython 面板",
            "en": "Open REPL",
            "cn": "打开 REPL"
          },
          {
            "tw": "重新整理／重設",
            "keys": "—",
            "path": "MicroPython 面板",
            "en": "Refresh / Reset",
            "cn": "刷新／重置"
          }
        ]
      },
      {
        "start": 696,
        "title": "出問題時去哪裡查？",
        "text": "從說明選單查看版本、檢查更新或尋找說明。要回報異常時，先查有沒有當機紀錄。",
        "entries": [
          {
            "tw": "檢查更新…",
            "keys": "—",
            "path": "說明",
            "en": "Check for Updates…",
            "cn": "检查更新…"
          },
          {
            "tw": "顯示當機報告",
            "keys": "—",
            "path": "說明",
            "en": "Show Crash Reports",
            "cn": "显示崩溃报告"
          },
          {
            "tw": "關於 JEditor Native",
            "keys": "—",
            "path": "說明",
            "en": "About JEditor Native",
            "cn": "关于 JEditor Native"
          },
          {
            "tw": "內容說明",
            "keys": "F1",
            "path": "說明",
            "en": "Context Help",
            "cn": "上下文帮助"
          }
        ]
      },
      {
        "start": 704,
        "title": "找回被收起的面板",
        "text": "顯示側邊工具或工具視窗，快速回到專案檔案樹。專案入口會顯示目前的專案名稱。",
        "entries": [
          {
            "tw": "工具視窗",
            "keys": "—",
            "path": "工具視窗",
            "en": "Tool Windows",
            "cn": "工具窗口"
          },
          {
            "tw": "工具視窗（右側）",
            "keys": "—",
            "path": "工具視窗",
            "en": "Tool Windows (Right)",
            "cn": "工具窗口（右侧）"
          },
          {
            "tw": "工具",
            "keys": "—",
            "path": "工具視窗",
            "en": "Tools",
            "cn": "工具"
          },
          {
            "tw": "側邊工具",
            "keys": "—",
            "path": "工具視窗",
            "en": "Side Tools",
            "cn": "侧边工具"
          },
          {
            "tw": "專案檔案樹",
            "keys": "Alt+1",
            "path": "檢視 › 工具視窗",
            "en": "Project",
            "cn": "项目文件树"
          }
        ]
      },
      {
        "start": 712,
        "title": "打開需要的結果視窗",
        "text": "從檢視選單叫出執行、偵錯和問題結果。待辦項目與記錄也各有自己的視窗。",
        "entries": [
          {
            "tw": "執行",
            "keys": "Alt+4",
            "path": "檢視 › 工具視窗",
            "en": "Run",
            "cn": "运行"
          },
          {
            "tw": "偵錯",
            "keys": "Alt+5",
            "path": "檢視 › 工具視窗",
            "en": "Debug",
            "cn": "调试"
          },
          {
            "tw": "問題",
            "keys": "Alt+6",
            "path": "檢視 › 工具視窗",
            "en": "Problems",
            "cn": "问题"
          },
          {
            "tw": "記錄",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "Log",
            "cn": "日志"
          },
          {
            "tw": "TODO",
            "keys": "—",
            "path": "檢視 › 工具視窗",
            "en": "TODO",
            "cn": "TODO"
          },
          {
            "tw": "裝訂邊執行標記",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Run Markers in Gutter",
            "cn": "边栏中的运行标记"
          }
        ]
      },
      {
        "start": 720,
        "title": "看清楚空白與分隔",
        "text": "打開行號、空白字元與縮排輔助線。校對文字時，啟用拼字檢查並逐一查看。",
        "entries": [
          {
            "tw": "顯示空白字元",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Show Whitespaces",
            "cn": "显示空白"
          },
          {
            "tw": "顯示行號",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Show Line Numbers",
            "cn": "显示行号"
          },
          {
            "tw": "顯示縮排輔助線",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Show Indent Guides",
            "cn": "显示缩进参考线"
          },
          {
            "tw": "顯示方法分隔線",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Show Method Separators",
            "cn": "显示方法分隔符"
          },
          {
            "tw": "檢查拼字",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Check Spelling",
            "cn": "检查拼写"
          },
          {
            "tw": "下一個拼字錯誤",
            "keys": "Ctrl+;",
            "path": "程式碼 › 分析程式碼",
            "en": "Next Typo",
            "cn": "下一个拼写错误"
          }
        ]
      },
      {
        "start": 728,
        "title": "長檔案也知道在哪裡",
        "text": "用階層連結列、固定行和縮圖辨認位置。嵌入提示與使用次數可以分開調整。",
        "entries": [
          {
            "tw": "階層連結列",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Breadcrumbs",
            "cn": "面包屑"
          },
          {
            "tw": "固定行",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Sticky Lines",
            "cn": "粘滞行"
          },
          {
            "tw": "縮圖",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Minimap",
            "cn": "缩略图"
          },
          {
            "tw": "嵌入提示",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Inlay Hints",
            "cn": "嵌入提示"
          },
          {
            "tw": "Code Vision：Python 使用次數",
            "keys": "—",
            "path": "檢視 › 編輯器外觀",
            "en": "Code Vision: Python Usages",
            "cn": "Code Vision：Python 使用次数"
          }
        ]
      },
      {
        "start": 736,
        "title": "少一點畫面干擾",
        "text": "依閱讀、分享或專注編輯的需要，選擇簡報、無干擾、禪模式或全螢幕。",
        "entries": [
          {
            "tw": "切換簡報模式",
            "keys": "—",
            "path": "檢視 › 外觀",
            "en": "Toggle Presentation Mode",
            "cn": "切换演示模式"
          },
          {
            "tw": "切換無干擾模式",
            "keys": "—",
            "path": "檢視 › 外觀",
            "en": "Toggle Distraction Free Mode",
            "cn": "切换无干扰模式"
          },
          {
            "tw": "切換禪模式",
            "keys": "—",
            "path": "檢視 › 外觀",
            "en": "Toggle Zen Mode",
            "cn": "切换禅模式"
          },
          {
            "tw": "切換全螢幕",
            "keys": "—",
            "path": "檢視 › 外觀",
            "en": "Toggle Full Screen",
            "cn": "切换全屏"
          }
        ]
      },
      {
        "start": 744,
        "title": "讓長行更容易讀",
        "text": "調整編輯器字體大小，或把長行折到下一個顯示行。自動換行保留原始檔內容。",
        "entries": [
          {
            "tw": "放大",
            "keys": "Alt+Shift+. / Alt+Shift+>",
            "path": "檢視 › 外觀",
            "en": "Zoom In",
            "cn": "放大"
          },
          {
            "tw": "縮小",
            "keys": "Alt+Shift+, / Alt+Shift+<",
            "path": "檢視 › 外觀",
            "en": "Zoom Out",
            "cn": "缩小"
          },
          {
            "tw": "重設縮放",
            "keys": "—",
            "path": "檢視 › 外觀",
            "en": "Reset Zoom",
            "cn": "重置缩放"
          },
          {
            "tw": "自動換行",
            "keys": "—",
            "path": "檢視 › 使用中的編輯器",
            "en": "Soft-Wrap",
            "cn": "软换行"
          }
        ]
      },
      {
        "start": 752,
        "title": "把選單放在順手處",
        "text": "調整主選單在視窗上的位置。要找目前檔案的上層目錄，可以開啟導覽列。",
        "entries": [
          {
            "tw": "主選單獨立一列",
            "keys": "—",
            "path": "檢視 › 外觀",
            "en": "Main Menu in a Separate Row",
            "cn": "主菜单单独一行"
          },
          {
            "tw": "顯示主選單",
            "keys": "Alt+\\",
            "path": "檢視 › 外觀",
            "en": "Show Main Menu",
            "cn": "显示主菜单"
          },
          {
            "tw": "主選單",
            "keys": "—",
            "path": "主工具列",
            "en": "Main Menu",
            "cn": "主菜单"
          },
          {
            "tw": "導覽列",
            "keys": "Alt+Home",
            "path": "導覽 › 前往",
            "en": "Navigation Bar",
            "cn": "导航栏"
          }
        ]
      },
      {
        "start": 760,
        "title": "調好比例，動手試試",
        "text": "調整整個介面的縮放比例。現在開啟專案，按 Ctrl+Shift+A，找出你想先試的指令。",
        "entries": [
          {
            "tw": "放大 IDE",
            "keys": "Alt+Shift+=",
            "path": "檢視 › 外觀 › 縮放 IDE",
            "en": "Zoom In IDE",
            "cn": "放大 IDE"
          },
          {
            "tw": "縮小 IDE",
            "keys": "Alt+Shift+-",
            "path": "檢視 › 外觀 › 縮放 IDE",
            "en": "Zoom Out IDE",
            "cn": "缩小 IDE"
          },
          {
            "tw": "重設 IDE 縮放",
            "keys": "Alt+Shift+0",
            "path": "檢視 › 外觀 › 縮放 IDE",
            "en": "Reset IDE Zoom",
            "cn": "重置 IDE 缩放"
          }
        ]
      }
    ]
  }
};
