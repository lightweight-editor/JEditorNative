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
    "Feed": "看到「2 passed, 1 skipped」，你會先看哪一項？\n\n這次被略過的，剛好是「滿 50 元免運」裡的 50 元。49 元和 60 元的訂單都算對了，剛好買 50 元的人卻多付了 5 元。\n\n影片裡，我們用 JEditor Native 審查 AI 改過的 Python 程式。按 H 找到被略過的測試，按 C 在那一行留下意見，再還原測試，跑一次 pytest。\n\n這次測試失敗了。停在中斷點一看，程式檢查的是「大於 50」。少了一個等號，剛好達標的訂單就被排除在外。\n\n補回等號，再跑一次。3 passed，這回一項都沒跳過。\n\nJEditor Native 是免費開源的 Python IDE，支援 Windows、Linux 和 macOS。\n\n下載最新版本\nhttps://github.com/lightweight-editor/JEditorNative/releases/latest\n\n繁體中文使用指南\nhttps://lightweight-editor.github.io/JEditorNative/zh-TW/\n\n#Python #程式碼審查 #pytest #JEditorNative"
  }
};
