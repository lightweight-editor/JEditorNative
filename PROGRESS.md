# PROGRESS：JEditor Native 待辦

只放還沒做的事，一律以繁體中文記錄。做完就在同一個 commit 裡刪掉這條，並在 `docs/updates/` 新增一筆 `#done` 紀錄。
編號 `#n` 不重用。標記：〔決定〕需擁有者拍板、〔阻塞〕在等別的事、〔未確認〕觀察到但還沒證實。

## 實體驗收

自動化測試涵蓋了邏輯、編輯行為，以及對真正 basedpyright、debugpy、pytest、git 的整合；截圖確認了版面、主題與
Markdown 預覽。以下要有人在真的螢幕上用滑鼠鍵盤確認：

- **#1** 基本編輯與 LSP：打字時的補全清單、滑鼠停留說明、`Ctrl`＋點擊、`Shift+F6` 跨檔重新命名、`Ctrl+Alt+L`、
  `Ctrl+F`／`Ctrl+Shift+F` 結果雙擊、`Ctrl+Shift+N`／`Ctrl+E`／`Ctrl+F12`／`Ctrl+Shift+A`、關閉時的未存檔提示、
  專案工作階段還原（含游標、捲動、摺疊）、`Alt+Enter` 快速修正、`Ctrl+P` 參數資訊、摺疊標記點擊、`Alt+J` 與
  `Alt+Shift`＋點擊的多游標、`Ctrl+W` 擴大選取、`Tab` 展開即時範本、`F11` 書籤、巨集錄製（含中文輸入法）。
- **#2** Nuitka 執行檔（`dist\launcher.dist\JEditorNative.exe`）要在沒有 Python、Visual Studio 與 Qt 的 Windows 上
  確認能啟動。
- **#3** 125%、150% 縮放與高解析度螢幕上的文字與中文字（已在 `QT_SCALE_FACTOR=1.5` 比對 GDI 與 DirectWrite 截圖，
  看不出差別；真正的高 DPI 螢幕還沒看過）；放大後的預設字型（介面 11 點、編輯器 13 點）與圖示大小是否合適；
  Windows 11 樣式的選單與彈出視窗。
- **#14** 終端機：實際打字、中文輸入法、滑鼠選取複製貼上、捲動、`Alt+F12`、分頁關閉與 `exit`、Python Console、
  vim／less 等全螢幕程式。
- **#15** 執行與除錯：工具列執行設定選單、從 PyCharm 匯入的設定實際執行、輸入框送出 stdin、Plots 視窗顯示
  matplotlib 圖、行號區點擊與右鍵設中斷點（條件、次數、記錄訊息）、安裝 debugpy 的提示、Attach to debugpy、
  Tests 視窗的雙擊跳轉。
- **#16** Git：對真的遠端提交、推送、拉取（含使用者的認證管理員）、切換遠端分支、衝突時的 Continue／Abort、
  stash pop 衝突、Blame 欄的可讀性、複製私有倉庫；非美式鍵盤上的 ``Ctrl+Shift+` ``。
- **#17** 外觀與語言：從選單即時切換主題與配色、「與作業系統同步」、匯入真的 `.icls`、介面縮放重啟後的效果、
  切換介面語言（繁中、簡中、日文）後重啟的畫面；翻譯用詞是否順手。
- **#24** PyCharm 第二輪功能（`docs/pycharm-feature-map.md`）：重構對話框與預覽（Extract、Introduce、Inline、
  Change Signature、Move、Safe Delete、安裝 rope 的提示）、Alt+Enter 合併選單裡的意圖動作與 ruff 修正、Surround With
  與 Unwrap、後置範本、Search Everywhere 的雙擊 Shift、Switcher 放開 Ctrl、Alt＋拖曳的欄選取、呼叫階層、Replace in
  Files、Git Log 的右鍵動作（含 reset）、Smart Step Into、Attach、Alt+Shift+E 送進 Python Console、IDE 縮放、
  Local History 的差異與還原、草稿檔、分割編輯器與 Shift+Enter、麵包屑與固定行的點擊、長檔案捲動時的嵌入提示、
  行號區的執行標記、歡迎畫面、新專案（uv 與 venv、git init）、Run with Coverage 與行號區顏色、`# region` 摺疊。
- **#25** 外掛與 Python 下載：外掛市集連到私有倉庫（經由 git 認證管理員）的安裝、全部更新與移除；外掛指令的
  `${input:}` 對話框、外掛設定、Formatter 欄、New 範本、編輯器與專案樹右鍵的外掛指令；真的 `.editorconfig`；
  韓文介面外掛安裝後重啟；在沒有 Python 的電腦上用 uv、winget、python.org 安裝程式各下載安裝一次，含失敗時改用
  下一種方式的提示、取消，以及之後建立 `.venv`。
- **#18** 檔案：從檔案總管拖放、切到別的程式時自動存檔、Big5／GBK 檔案的重新載入與轉換、狀態列的編碼與換行選單、
  外掛設定頁安裝外掛、實際載入 Tree-sitter 文法 DLL 的外掛。
- **#27** 第三輪功能：結構面板在大型檔案的捲動與跟隨游標、工作列與標題列的程式圖示（含 `python -m` 啟動）、
  Endpoints 雙擊跳轉、類別圖與模組匯入圖的版面與縮放及另存 PNG、匯出後在另一台電腦匯入設定、Services 的 Docker 分頁的版面與操作手感（真的 Docker 已用
  `JEDITOR_TEST_DOCKER=1` 自動驗證 Compose Up／停止／Down）、Tasks & Contexts 的快捷鍵與 Open Task（真的 Jira／YouTrack 伺服器、gh 已登入且有指派議題的倉庫）、Deployment 對真的 SSH 主機上傳與儲存時自動上傳（Docker 容器已自動驗證）、Notebook 的 DataFrame 表格與 `input()`／`getpass()` 對話框、Learn IDE Features 的課程進度、MCP 伺服器接上真的 AI 用戶端（例如 Claude Code）、AI Assistant 以真的帳號（ant auth login 或 API 金鑰）對話、資料庫的實體關聯圖、Settings Repository 對真的遠端推送與拉取（含認證管理員）、Code With Me 在兩台電腦之間共同編輯（Windows 防火牆的允許提示、對方的中文輸入法、大段貼上）、AI 助理代理模式以真的帳號完成一項多步驟修改、Notebook 互動元件的版面與拖動手感、開啟互動檢視裡的 bqplot 與 ipyleaflet（選取、縮放、回呼）、兩台電腦用自動同步設定透過真的遠端倉庫（含認證管理員）同步、以本機模型補完這一行接上真的 Ollama 或 llama.cpp server、影片播放視窗的畫面與操作手感（H.264 MP4 已自動驗證能解碼播放）、圖片檢視的縮放與動畫、Remote Development 對真的 SSH 主機開啟專案、同步、儲存上傳、遠端終端機與遠端語言伺服器（只用假的 ssh 與本機 Python 轉接測試過）。
- **#28** 2026-12-19 全專案審查後：AI 助理以真的 `claude -p`、`codex exec`、`gemini -p`、`agy -p` 各問一次（含 npm 的
  `.cmd` 版本與「指令…」修改）與以 AI 補完這一行；black／autopep8／yapf 排版；套件管理器選 pip、uv；終端機的
  中文輸入法組字顯示與表情符號輸入；放大介面後各對話框、圖表、行號區標記與類別圖的大小；雙擊 Shift 不再被單擊觸發。

## 待辦

- **#4** 〔決定〕之後與 JEditor／PyBreeze 的關係：並存、取代，或讓 PyBreeze 改用這個。遠端倉庫已建立在
  `lightweight-editor/JEditorNative`（私有）。
- **#12** Linux 與 macOS 的建置（程式碼大致可攜，但 CMakePresets、windeployqt、Nuitka 腳本與 ConPTY 終端機只寫了 Windows）。
- **#19** 擁有者已同意使用 QtNetwork 與 QtWebEngine（2026-12-18），WebEngine 已用 aqtinstall 裝進 D:\Qt\6.10.3。
  自帶 JavaScript 的 Jupyter 元件已由獨立的 JEditorWidgets 完成；IPython 主控台與變數檢視器、系統匣仍待實作。
  CI（#5）的工作流程已加上 qtwebengine、qtwebchannel、qtpositioning 模組。
- **#26** 每種語言只能掛一個第二語言伺服器：同時用 ESLint 與 Tailwind 的專案，HTML／CSS 只會有 Tailwind。
- **#23** 終端機的滑鼠回報與調整大小時的重新排行。
- **#29** 〔決定〕匯入或同步的設定可以指定編輯器之後會執行的程式（`lsp/`、`linter/`、`vcs/gitExecutable`、`terminal/shell`），
  被竄改的設定倉庫因此能執行任意程式。選項：匯入時列出這些鍵請使用者確認，或從允許清單拿掉。
- **#30** 還可以補的選項：Docker 與 Podman（`podman ps` 的 JSON 欄位不同）、MySQL／MariaDB、新專案的環境工具
  （venv／uv／virtualenv／conda）、Profiler（cProfile／pyinstrument／yappi）、終端機殼層的下拉選單、推送時選遠端、
  JavaScript 除錯用的 Node 路徑、片段編輯器的語言清單、TODO 樣式自訂。
- **#31** 審查時看到但還沒改：JavaScript 除錯的轉接腳本整段放在 `node --eval` 命令列，接近 Windows 32767 字元上限；
  `offerPythonSetup` 在 UI 執行緒跑巢狀事件迴圈最多 8 秒；Find 列每次按鍵都在 UI 執行緒重掃整份文件、Git Log 選取時
  沒有延遲合併；歡迎頁在 UI 執行緒檢查最近專案資料夾是否存在；摺疊欄寬 `FoldingController::kMarkerWidth` 仍是固定像素；
  類別圖另存 PNG 在 UI 執行緒繪製；`closeProject` 後 Git、終端機與目前目錄仍指向舊專案。
