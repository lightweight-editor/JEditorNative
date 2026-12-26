# docs/updates：已完成工作的紀錄

每月一個檔案（`YYYY-MM.md`），每件工作一筆，標題格式：

```
## U-YYYYMMDD-NN · 日期 · 標題 · #標籤
```

`PROGRESS.md` 的項目做完時，刪掉那一條，並在同一個 commit 裡新增一筆 `#done` 紀錄與下表的索引列。

## 查詢 / Queries

```powershell
Select-String -Path docs\updates\*.md -Pattern '^## U-'            # 所有紀錄 / every entry
Select-String -Path docs\updates\*.md -Pattern '^## U-.*#lsp'      # 依標籤 / by tag
```

## 索引 / Index

| ID | 日期 | 標題 | 標籤 |
| --- | --- | --- | --- |
| U-20261217-01 | 2026-12-17 | 第一版：C++ 編輯器核心、Python 啟動層與 Nuitka 執行檔 | #done #core #lsp #syntax #nuitka #perf |
| U-20261217-02 | 2026-12-17 | 依本機 PyCharm 使用習慣補齊功能，並加入原版 JEditor 的功能 | #done #pycharm #terminal #run #debug #git #plugins #theme #i18n #perf |
| U-20261217-03 | 2026-12-17 | 依 PyCharm 開源原始碼逐項補齊功能 | #done #pycharm #refactor #navigation #intentions #debug #git #coverage #i18n |
| U-20261218-01 | 2026-12-18 | PyCharm 外掛的對應外掛、外掛市集、EditorConfig 與下載 Python | #done #plugins #pycharm #python |
| U-20261218-02 | 2026-12-18 | 程式語言外掛與外掛倉庫 v1.1.0 | #done #plugins #languages |
| U-20261218-03 | 2026-12-18 | 背景搜尋、差異比對、Notebook 與資料庫 | #done #pycharm #perf #database #notebooks |
| U-20261218-04 | 2026-12-18 | 多工執行、背景讀寫、覆蓋率與 Python 檢查 | #done #pycharm #perf #terminal #coverage #lsp #python |
| U-20261218-05 | 2026-12-18 | 多根目錄、方法階層、變更清單和背景重構 | #done #pycharm #git #lsp #perf #python |
| U-20261218-06 | 2026-12-18 | 背景分析、程式碼提示、外掛與工具分頁 | #done #pycharm #perf #plugins #python |
| U-20261218-07 | 2026-12-18 | 結構面板、端點、類別圖、設定匯出、Docker 與情境 | #done #pycharm #perf #notebooks #docker |
| U-20261219-01 | 2026-12-19 | 全專案審查：修正錯誤、介面隨字型縮放、可切換功能的多個選項 | #done #review #ai #ui #perf #python |
| U-20261219-02 | 2026-12-19 | 匯入設定的程式確認、更多工具選項與審查遺留問題 | #done #security #docker #database #profiler #python #terminal #git #perf |
| U-20261219-03 | 2026-12-19 | 嵌入式開發板：Raspberry Pi、MicroPython 與 Linux ARM64 建置 | #done #embedded #remote #linux #ci |
| U-20261219-04 | 2026-12-19 | 選單分層、PyCharm 功能補齊與 macOS 測試 | #done #ui #pycharm #git #run #macos |
| U-20261219-05 | 2026-12-19 | Python 主控台變數、Python Packages、擱置與最近的變更 | #done #pycharm #python #git |
| U-20261219-06 | 2026-12-19 | Pull Request、Data View、右鍵選單與設定分組 | #done #pycharm #git #python #ui |
| U-20261220-01 | 2026-12-20 | Run Anything、結構化搜尋、套件需求、終端機滑鼠與多個附加語言伺服器 | #done #pycharm #terminal #lsp |
| U-20261220-02 | 2026-12-20 | 系統匣、行內除錯值、HTTP Client、互動式 rebase 與 pytest fixture | #done #pycharm #git #debug #ui |
| U-20261220-03 | 2026-12-20 | 通知、網頁框架執行設定、主工具列小工具與停止整個程序樹 | #done #pycharm #run #git #ui |
| U-20261220-04 | 2026-12-20 | 執行的程式不再繼承編輯器自己的 Qt 環境變數 | #done #run #fix |
| U-20261220-05 | 2026-12-20 | 執行檔帶齊 VC++ 執行階段並在建置時檢查 DLL | #done #nuitka #fix |
| U-20261221-01 | 2026-12-21 | 補上 JEditor 的自然排序、存檔時格式化與快捷鍵衝突提示 | #done #jeditor #editing #ui |
| U-20261221-02 | 2026-12-21 | Python 主控台變數窗格可以設定值 | #done #jeditor #console |
| U-20261221-03 | 2026-12-21 | JEditor 的縮圖（Minimap） | #done #jeditor #ui #perf |
| U-20261221-04 | 2026-12-21 | AI 助理的 OpenAI 相容 API | #done #jeditor #ai |
| U-20261222-01 | 2026-12-22 | 獨立的網頁瀏覽器 JEditorBrowser | #done #ui #perf |
| U-20261222-02 | 2026-12-22 | 介面重作：圖示列、標題列、平面外觀與新的主題色調 | #done #ui #ux #theme #i18n #perf |
| U-20261222-03 | 2026-12-22 | 重寫 README 與使用指南 | #done #docs #i18n |
| U-20261222-04 | 2026-12-22 | Linux 封裝版的瀏覽器與播放器、輔助程式的後備做法 | #done #linux #nuitka #ui #docs |
| U-20261222-05 | 2026-12-22 | 狀態列訊息與分支名稱重疊、Linux 封裝版在 CI 上啟動 | #done #git #ui #linux |
| U-20261222-06 | 2026-12-22 | 介紹影片、README 動態預覽與新的截圖 | #done #docs #i18n |
| U-20261222-07 | 2026-12-22 | 語言伺服器使用專案選的直譯器 | #done #lsp #python #fix |
| U-20261222-08 | 2026-12-22 | 決定與 JEditor、PyBreeze 並存；上傳社群預覽圖 | #done #decision #docs |
| U-20261222-09 | 2026-12-22 | 合併到 main 並發布 v0.1.0.73；指南網站與影片上線 | #done #release #docs |
| U-20261224-01 | 2026-12-24 | 關閉分頁時編輯器不再當機 | #done #fix #lsp #tests |
| U-20261224-02 | 2026-12-24 | 輸入中文後游標不再消失 | #done #fix #ui #tests |
| U-20261224-03 | 2026-12-24 | 發布 v0.1.0.85；排定後續擴充 | #done #release |
| U-20261224-04 | 2026-12-24 | 當機報告抓得到堆積損毀 | #done #fix #tests |
| U-20261224-05 | 2026-12-24 | 測試語言伺服器還在送診斷時關閉編輯器 | #done #tests #lsp |
| U-20261224-06 | 2026-12-24 | 繁中指南補齊最後四頁 | #docs #i18n |
| U-20261224-07 | 2026-12-24 | 所有輸入框在輸入中文後都保留游標 | #editor #i18n |
| U-20261224-08 | 2026-12-24 | 1 MiB 以內的檔案都有語言功能 | #editor #performance #large-files |
| U-20261224-09 | 2026-12-24 | HTTP Client 的回應處理可以把值留給後面的請求 | #tools #http |
| U-20261224-10 | 2026-12-24 | 部署到沒有 Python 的主機：SFTP、FTP 與 FTPS | #remote #deployment |
| U-20261225-01 | 2026-12-25 | CI 用 AddressSanitizer 跑全部 C++ 測試 | #ci #tests #stability |
| U-20261225-02 | 2026-12-25 | 發布 v0.1.0.91 | #done #release |
| U-20261225-03 | 2026-12-25 | 送出 winget 上架申請 | #release #winget |
| U-20261225-04 | 2026-12-25 | JavaScript 除錯不再把 Node 的連線位址印到輸出面板 | #debugger #javascript #fix |
| U-20261225-05 | 2026-12-25 | 定位改為 AI 寫程式時的審查、偵錯與接手工作台 | #done #direction #docs |
| U-20261225-06 | 2026-12-25 | 外部程式改檔後，語言伺服器與檔案清單會跟上 | #done #lsp #fix #review |
| U-20261225-07 | 2026-12-25 | 檢查點：整個專案在某一刻的內容 | #done #review #git |
| U-20261225-08 | 2026-12-25 | 審查視窗 | #done #review #ui |
| U-20261225-09 | 2026-12-25 | 從命令列直接審查，並重用已開著的視窗 | #done #review #startup |
| U-20261225-10 | 2026-12-25 | MCP 只要設定一次，每個 worktree 連到自己的視窗 | #done #mcp #ai |
| U-20261225-11 | 2026-12-25 | MCP 三級權限：讀取、執行、修改 | #done #mcp #security |
| U-20261225-12 | 2026-12-25 | 審查意見：寫在行上，交回給代理 | #done #review #mcp #ai |
| U-20261225-13 | 2026-12-25 | MCP 程式碼查詢：問題、使用處、定義、結構與重新命名 | #done #mcp #lsp #ai |
| U-20261225-14 | 2026-12-25 | MCP 測試工具：開始、等待、讀取結果 | #done #mcp #tests #ai |
| U-20261225-15 | 2026-12-25 | 共用偵錯：代理偵錯、人接手、交還 | #done #mcp #debug #ai |
| U-20261225-16 | 2026-12-25 | 從失敗接手：在測試視窗偵錯失敗的測試 | #done #debug #tests |
| U-20261225-17 | 2026-12-25 | 審查提示：標出值得多看一眼的修改，每則寫出原因 | #done #review #tests |
| U-20261225-18 | 2026-12-25 | worktree 總覽：每個工作樹還有幾處沒看、最後變動時間與測試結果 | #done #review #git #perf |
| U-20261225-19 | 2026-12-25 | 代理狀態：工作中、在等你、做完了 | #done #ai #terminal #git #ui |
| U-20261225-20 | 2026-12-25 | 從 worktree 總覽啟動代理 | #done #ai #git #terminal #security |
| U-20261225-21 | 2026-12-25 | 把測試、問題與偵錯狀態交給代理 | #done #ai #tests #debug #review |
| U-20261225-22 | 2026-12-25 | 代理的進度說明 | #done #ai #mcp #git |
| U-20261225-23 | 2026-12-25 | 和 PyCharm、VS Code 比較 | #done #docs #performance |
| U-20261225-24 | 2026-12-25 | 對外說明改成審查工作台：指南頁、導覽影片、截圖與簡介 | #done #docs #i18n |
| U-20261225-25 | 2026-12-25 | 修正 Linux 與 macOS 的當機、漏記的修改與不會結束的輔助程式 | #done #bug #review #mcp #terminal |
| U-20261225-26 | 2026-12-25 | 代理工具視窗：操控代理、token、花費與額度 | #done #ai #terminal #performance |
| U-20261225-27 | 2026-12-25 | 代理視窗預設打開，直接找出執行中的代理與花費 | #done #ai #performance |
| U-20261225-28 | 2026-12-25 | 發行 v0.1.0.100：審查與代理協作，並更新倉庫描述 | #done #release #ci |
| U-20261225-29 | 2026-12-25 | 代理視窗看得到 22 種代理，13 種有花費 | #done #ai #performance |
| U-20261225-30 | 2026-12-25 | 只看變動的檔案，並且可以排除資料夾 | #done #performance #ai |
| U-20261226-01 | 2026-12-26 | 一次看到多個代理的方案還剩多少 | #done #ai #ui |
| U-20261226-02 | 2026-12-26 | 接回以前和代理的對話 | #done #ai |
| U-20261226-03 | 2026-12-26 | 跳到下一個在等你的代理 | #done #ai |
| U-20261226-04 | 2026-12-26 | 提交失敗與合併衝突交給代理 | #done #ai #git |
| U-20261226-05 | 2026-12-26 | 把檔案拖進終端機就貼上路徑 | #done #ai #terminal |
| U-20261226-06 | 2026-12-26 | 新工作樹帶齊被忽略的檔案 | #done #ai #git |
| U-20261226-07 | 2026-12-26 | 發行 v0.1.0.107：代理視窗 | #done #release #ci |
| U-20261226-08 | 2026-12-26 | 自己改的不用再審查 | #done #review #ai |
| U-20261226-09 | 2026-12-26 | 審查可以對好幾行寫意見、略過空白變更、並排看圖片 | #done #review #ai |
| U-20261226-10 | 2026-12-26 | 失敗檢查的紀錄與 PR 的逐行意見可以交給代理 | #done #git #review #ai |
| U-20261226-11 | 2026-12-26 | 做完的代理可以休息，釋放記憶體 | #done #ai #memory |
| U-20261226-12 | 2026-12-26 | 工作樹收尾 | #done #git #ai |
| U-20261226-13 | 2026-12-26 | 從議題開工 | #done #git #ai |
| U-20261226-14 | 2026-12-26 | 把網頁元素交給代理 | #done #ai #browser |
| U-20261226-15 | 2026-12-26 | 找出 WSL 裡的代理 | #done #ai |
| U-20261226-16 | 2026-12-26 | 發行 v0.1.0.117：和代理協作的第二輪 | #done #release #ci |
