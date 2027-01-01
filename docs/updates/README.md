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
| U-20261223-01 | 2026-12-23 | 補全選了還沒匯入的名稱會加上 import | #done #lsp #completion #fix |
| U-20261223-02 | 2026-12-23 | 偵錯使用 `multiprocessing` 的程式不再卡住 | #done #debug #fix |
| U-20261223-03 | 2026-12-23 | 當機或停電後找回未存檔的內容，並留下當機報告 | #done #recovery #crash |
| U-20261223-04 | 2026-12-23 | 有新版本時通知 | #done #update |
| U-20261223-05 | 2026-12-23 | CI 檢查記憶體門檻，建置時間縮短 | #done #ci #perf #build |
| U-20261223-06 | 2026-12-23 | 語意上色與整個專案的問題清單 | #done #lsp #syntax #diagnostics |
| U-20261223-07 | 2026-12-23 | 偵錯子程序、函式中斷點與跳到游標處 | #done #debug |
| U-20261223-08 | 2026-12-23 | 灰字顯示的行內補全 | #done #completion #ai |
| U-20261223-09 | 2026-12-23 | 可以選 Claude 模型 | #done #ai |
| U-20261223-10 | 2026-12-23 | Git worktree、submodule 與 GitLab Merge Request | #done #git |
| U-20261223-11 | 2026-12-23 | 遠端專案的執行、測試與覆蓋率 | #done #remote #run #tests #debug |
| U-20261223-12 | 2026-12-23 | Dev Container | #done #docker #remote |
| U-20261223-13 | 2026-12-23 | Endpoints 跨檔案的完整網址 | #done #endpoints |
| U-20261223-14 | 2026-12-23 | 產生 winget 資訊清單 | #done #release |
| U-20261223-15 | 2026-12-23 | 後續擴充完成後的記憶體比較 | #done #perf |
| U-20261223-16 | 2026-12-23 | 在 Linux 上不偵錯子程序時程式不再卡住 | #done #debug #linux #remote |
| U-20261223-17 | 2026-12-23 | 修正 macOS 的編譯錯誤 | #done #macos #build |
| U-20261223-18 | 2026-12-23 | 主選單展開時不再抖動，也不再蓋住執行按鈕 | #done #ui #menu |
| U-20261223-19 | 2026-12-23 | Linux 與 macOS 的記憶體門檻改用實測值 | #done #perf #ci |
| U-20261223-20 | 2026-12-23 | 各平台的記憶體門檻統一為 512 MiB | #done #perf #ci |
| U-20261223-21 | 2026-12-23 | 選單測試在 macOS 上略過助記符 | #done #tests #macos |
| U-20261223-22 | 2026-12-23 | 正式版的版本號不再讓 Python 測試失敗 | #done #tests #release |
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
| U-20261226-17 | 2026-12-26 | 審查時摺疊未變更的行 | #done #review |
| U-20261226-18 | 2026-12-26 | 代理視窗的待我處理清單 | #done #agents |
| U-20261226-19 | 2026-12-26 | 比較兩個工作樹 | #done #git #review |
| U-20261226-20 | 2026-12-26 | 交辦與複查 | #done #agents #review #tests |
| U-20261226-21 | 2026-12-26 | 交還除錯控制權 | #done #mcp #debug |
| U-20261226-22 | 2026-12-26 | 追蹤多筆代理交辦 | #done #agents #review #tests |
| U-20261226-23 | 2026-12-26 | 協調多個代理的修改並驗收 | #done #agents #git #review #tests #debug |
| U-20261226-24 | 2026-12-26 | 分派代理工作並在目的端驗收 | #done #agents #git #review #tests #debug |
| U-20261227-01 | 2026-12-27 | 核對代理回覆並重驗受影響的分工 | #done #agents #git #review #tests #debug |
| U-20261227-02 | 2026-12-27 | 重現受執行順序影響的 pytest 失敗 | #done #agents #tests |
| U-20261227-03 | 2026-12-27 | 交換順序、比對回覆與接手偵錯 | #done #agents #tests #debug |
| U-20261227-04 | 2026-12-27 | 分工換手與順序驗收 | #done #agents #tests |
| U-20261227-05 | 2026-12-27 | 將工作樹的選定段落帶入編輯器 | #done #agents #git #review #tests |
| U-20261227-06 | 2026-12-27 | 加快大型測試報告的順序比較 | #done #agents #tests |
| U-20261227-07 | 2026-12-27 | 分批比對工作樹與重查存檔 | #done #agents #git #review |
| U-20261227-08 | 2026-12-27 | 保留換手前的編輯順序 | #done #agents #review |
| U-20261227-09 | 2026-12-27 | 等待背景工作釋放測試專案 | #done #agents #tests |
| U-20261227-10 | 2026-12-27 | 存檔後重新連結分工證據 | #done #agents #review #git |
| U-20261227-11 | 2026-12-27 | 跨視窗測試等待代理回報 | #done #agents #tests |
| U-20261227-12 | 2026-12-27 | 逐項核對換版連結 | #done #agents #review |
| U-20261227-13 | 2026-12-27 | 保留換版後的同序反例 | #done #agents #tests |
| U-20261227-14 | 2026-12-27 | 關閉仍連著編輯器的 MCP 用戶端 | #done #agents #mcp |
| U-20261227-15 | 2026-12-27 | 在函式入口說明偵錯跳行結果 | #done #debug #tests |
| U-20261227-16 | 2026-12-27 | 在三棵工作樹演練代理協作 | #done #agents #tests |
| U-20261227-17 | 2026-12-27 | 保留各代理的對話與記憶體歸屬 | #done #agents #tests |
| U-20261227-18 | 2026-12-27 | 避免總覽與清理同時占用工作樹 | #done #git #agents |
| U-20261227-19 | 2026-12-27 | 整理前重查代理和只有這裡才有的檔案 | #done #agents #git |
| U-20261227-20 | 2026-12-27 | 讓 Git 解析測試只依賴核心 | #done #git #tests |
| U-20261227-21 | 2026-12-27 | 整理工作樹時辨認其他視窗 | #done #agents #git |
| U-20261227-22 | 2026-12-27 | 為兩位接手者分別準備可開啟的練習檔 | #done #agents #tests |
| U-20261227-23 | 2026-12-27 | 子模組還原完成後才核對提交 | #done #git #tests |
| U-20261227-24 | 2026-12-27 | 一次開啟順序與原交接檔 | #done #agents #tests |
| U-20261227-25 | 2026-12-27 | 避免搜尋直譯器卡住或漏掉安裝後的更新 | #done #python #tests |
| U-20261227-26 | 2026-12-27 | 等待子模組更新完成再結束測試 | #done #git #tests |
| U-20261227-27 | 2026-12-27 | 代理重建環境後重新核對套件 | #done #python #agents #tests |
| U-20261227-28 | 2026-12-27 | 套件更新清楚標記未確認的版本 | #done #python #tests |
| U-20261227-29 | 2026-12-27 | 套件查詢逾時後可重試 | #done #python #tests |
| U-20261227-30 | 2026-12-27 | 工作區測試載入圖示並等候 Git 結束 | #done #tests |
| U-20261227-31 | 2026-12-27 | 兩位代理交辦前可檢查三棵工作樹 | #done #agents #tests |
| U-20261227-32 | 2026-12-27 | 行號欄的點擊不再把放開事件傳給外層視窗 | #done #editor #tests |
| U-20261227-33 | 2026-12-27 | 從專案首頁進入協作練習 | #done #docs #agents |
| U-20261227-34 | 2026-12-27 | 正常離開時保留待寫入的本機紀錄 | #done #review #tests |
| U-20261227-35 | 2026-12-27 | 切換專案時保留審查進度與代理回覆 | #done #review #agents |
| U-20261227-36 | 2026-12-27 | 連續看檔案時沿用已讀到的差異 | #done #review #performance |
| U-20261227-37 | 2026-12-27 | 完成審查時保留後到的回覆 | #done #agents #review |
| U-20261227-38 | 2026-12-27 | 依專案保留寫到一半的審查意見 | #done #agents #review |
| U-20261227-39 | 2026-12-27 | 重開專案後不再重用已刪除的意見編號 | #done #agents #mcp |
| U-20261227-40 | 2026-12-27 | 保護審查意見並取回未存好的回覆 | #done #agents #mcp |
| U-20261227-41 | 2026-12-27 | 窄視窗保留審查工具與差異空間 | #done #review |
| U-20261227-42 | 2026-12-27 | 代理取得審查意見時保留無法核對的原行號 | #done #agents #mcp |
| U-20261227-43 | 2026-12-27 | 切換專案與關窗前等候審查回覆存檔 | #done #agents #review |
| U-20261227-44 | 2026-12-27 | 兩位代理回覆同一則意見時保留第一份說明 | #done #agents #mcp |
| U-20261227-45 | 2026-12-27 | Windows 啟動時保留中文與表情符號路徑 | #done #agents #mcp |
| U-20261227-46 | 2026-12-27 | 關閉專案時離開舊的工作目錄 | #done #project |
| U-20261227-47 | 2026-12-27 | 中止 Git 時一併停止操作暫存索引的子程序 | #done #agents #git |
| U-20261227-48 | 2026-12-27 | 跨視窗開檔與代理交接要等接收視窗確認 | #done #agents #mcp |
| U-20261227-49 | 2026-12-27 | 從編輯器啟動一路驗證兩個 MCP 用戶端 | #done #agents #tests |
| U-20261227-50 | 2026-12-27 | 第九輪代理協作驗證與效能紀錄 | #done #agents #review |
| U-20261228-01 | 2026-12-28 | 一個指令在本機建置新版 | #done #nuitka #tests |
| U-20261228-02 | 2026-12-28 | 審查 Python 修改時提示停用診斷的指令 | #done #review #python |
| U-20261228-03 | 2026-12-28 | 一次重新整理代理用量與剩餘額度 | #done #agents |
| U-20261228-04 | 2026-12-28 | 自動更新代理用量的 API 價格 | #done #agents |
| U-20261228-05 | 2026-12-28 | 在 Windows 檔案總管按右鍵開啟檔案 | #done #windows |
| U-20261228-06 | 2026-12-28 | Windows 11 第一層右鍵選單測試套件 | #done #windows |
| U-20261228-07 | 2026-12-28 | Windows 建置隨附右鍵選單擴充套件 | #done #windows #nuitka |
| U-20261228-08 | 2026-12-28 | 啟用右鍵選單時自動安裝 Windows 11 擴充套件 | #done #windows |
| U-20261231-01 | 2026-12-31 | 八章功能導覽與 Facebook 短片 | #done #docs |
| U-20261231-02 | 2026-12-31 | 審查時找出可能少跑的 Python 測試 | #done #review #python #i18n #perf |
| U-20261231-03 | 2026-12-31 | 修正組合鍵誤開隨處搜尋或 Run Anything | #done #navigation #ui #perf |
| U-20261231-04 | 2026-12-31 | 審查提示可用 Shift+H 反向跨檔 | #done #review #navigation #i18n #perf |
| U-20261231-05 | 2026-12-31 | 跟著影片審查免運條件、還原測試並重現錯誤 | #done #review #python #docs |
| U-20261231-06 | 2026-12-31 | 三語導覽與兩支 Facebook 短片附可編輯字幕 | #done #docs #python |
| U-20261231-07 | 2026-12-31 | 審查分辨測試定義與說明字串裡的範例 | #done #review #tests #perf |
| U-20261231-08 | 2026-12-31 | 離線搜尋導覽、預覽 Facebook 影片與複製貼文 | #done #docs #video |
| U-20261231-09 | 2026-12-31 | 切換檔案後從該檔的第一則或最後一則提示看起 | #done #review #navigation #perf |
| U-20261231-10 | 2026-12-31 | 十二章指令速查影片、三語對照表與同步字幕 | #done #docs #video |
| U-20261231-11 | 2026-12-31 | 離線按名稱、快捷鍵或入口查指令並跳播 | #done #docs #video |
| U-20261231-12 | 2026-12-31 | 辨認中文測試被移除，保留同名搬移判斷 | #done #review #python #perf |
| U-20261231-13 | 2026-12-31 | 15 秒看懂兩次全過為何還要查測試 | #done #docs #video |
| U-20261231-14 | 2026-12-31 | 從限時動態練習還原被刪掉的測試 | #done #review #python #docs |
| U-20261231-15 | 2026-12-31 | 辨認縮排進其他函式而沒跑到的測試 | #done #review #python #perf |
| U-20261231-16 | 2026-12-31 | 在原本的測試位置提示檢查縮排 | #done #review #python #perf |
| U-20261231-17 | 2026-12-31 | 從影片總表開到指定語言、版位與段落 | #done #docs #video |
| U-20261231-18 | 2026-12-31 | 暫停影片，逐段對照操作與搜尋結果 | #done #docs #video |
| U-20261231-19 | 2026-12-31 | 讓導覽停在段落開頭時就顯示正確畫面 | #done #video #docs |
| U-20261231-20 | 2026-12-31 | 減少審查 Python 測試檔時比對關鍵字的 CPU 時間 | #done #review #python #perf |
| U-20261231-21 | 2026-12-31 | 同名測試少了一項，提示會列出完整的巢狀類別名稱 | #done #review #python #fix |
| U-20261231-22 | 2026-12-31 | 標明指令速查示範 Windows 開發版 | #done #docs #video |
| U-20261231-23 | 2026-12-31 | 影片移出倉庫，只留在本機 | #done #docs #video |
| U-20261231-24 | 2026-12-31 | 在「開啟檔案」與「預設應用程式」列出 JEditor Native | #done #windows |
| U-20261231-25 | 2026-12-31 | 正確讀到 Codex 的用量與額度，一鍵接上 Claude Code 的額度 | #done #agents #fix #i18n |
| U-20261231-26 | 2026-12-31 | 修正一週審查找到的 14 個問題 | #done #review #git #lsp #mcp #fix #i18n |
| U-20261231-27 | 2026-12-31 | 預設就列在 Windows 的「開啟檔案」裡 | #done #windows #i18n |
| U-20261231-28 | 2026-12-31 | 編輯器搬走後，可以重新接上 Claude Code 的額度 | #done #agents #fix #i18n |
| U-20270101-01 | 2027-01-01 | 不開啟編輯器也能使用 MCP 的 25 個工具 | #done #mcp #lsp #debug #review |
