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
  確認能啟動。建置時已自動檢查每個 exe／dll／pyd 的匯入都在套件裡或是 Windows 內建（含 VC++ 執行階段），
  剩下在真的乾淨 Windows 上開編輯器、媒體播放器與 Jupyter 互動檢視各一次。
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
- **#32** 2026-12-19 工具選項：匯入與同步設定時的「確認程式」對話框（含自動同步在背景時延後詢問）；Podman 的容器、
  映像與 Compose；對真的 MySQL／MariaDB 連線（含遠端 TLS 與唯讀查詢）；yappi 與 pyinstrument 的分析結果；新專案用
  virtualenv 與 conda 建環境後終端機與語言伺服器是否找到它；終端機 ▾ 選單的各 Shell；有多個遠端時的推送詢問；
  TODO 樣式；Node.js 直譯器對話框；關閉專案時的停止詢問與終端機關閉；大檔案尋找與 Git Log 快速切換時的手感。
- **#34** 2026-12-19 嵌入式開發板：對真的 Raspberry Pi 做「新增 Raspberry Pi」與測試連線、在遠端主機上偵錯（中斷點、逐步、
  停止後 Pi 上不留程序）、Bookworm 上 pip 與「受系統管理」的提示、GPIO 範本實際接線；真的 Pico／ESP32 的 MicroPython
  工具視窗（列出序列埠、執行、停止、上傳檔案與專案、板上檔案、REPL）；在 Raspberry Pi OS 64 位元上從原始碼建置並執行
  編輯器（終端機、語言伺服器、Code With Me 與 Windows 互通）。
- **#36** 2026-12-20 第四批：連按兩下 Ctrl 的 Run Anything（含輸入法與其他程式切換時不誤觸）、結構化搜尋與取代對真的專案、
  `requirements.txt`／`pyproject.toml` 的橫幅與安裝、同步需求檔；終端機在 vim／htop／mc 的滑鼠、調整大小時
  ConPTY 是否在回捲裡重複行；ESLint 與 Tailwind 同時啟用；遠端主機用 Podman。
- **#37** 2026-12-20 第五批：系統匣圖示、最小化到系統匣與系統通知（圖示關閉時也能通知、點通知開啟工具視窗）；除錯時行尾的
  變數值與變動顏色；`.http` 檔以 curl 對真的服務送出請求（含環境檔與 HTTPS）；互動式 rebase 對真的倉庫（衝突、edit、
  Skip、autostash）；pytest fixture 的跳轉、補全、尋找使用處與弱警告；macOS／Linux 封裝版實際安裝與啟動。
- **#38** 2026-12-20 第六批：通知泡泡的位置、堆疊與在多螢幕的效果、鈴鐺未讀數；主工具列的專案與分支小工具（分支彈出選單的
  搜尋、合併、rebase、刪除遠端分支）；Django／Flask／FastAPI 的偵測、執行與偵錯，停止時 reloader 子程序是否一起結束、
  連接埠是否釋放；`createsuperuser` 這類需要終端機的任務在執行視窗中的表現。
- **#39** 2026-12-21 JEditor 功能補齊第一批：自然排序行、存檔時重新格式化（語言伺服器、ruff、black、yapf 與 JSON，
  格式化很慢或失敗時照樣存檔）、按鍵對應頁的衝突詢問（移除、保留、取消）。
- **#40** 2026-12-21 Python 主控台變數窗格的「設定值…」：在一般 Python 與 IPython 各設一次頂層變數、串列與字典的一項，
  以及輸入不是字面值時的警告。
- **#41** 2026-12-21 縮圖：在真的螢幕與高 DPI 上的寬度與條紋是否清楚、拖曳捲動的手感、淺色與深色主題、分割編輯器兩邊各一個縮圖。
- **#42** 2026-12-21 AI 助理的 OpenAI 相容 API：對真的 OpenAI（OPENAI_API_KEY）、本機 Ollama 與 LM Studio 各問兩次（含對話記憶）、
  錯誤的金鑰與關掉的伺服器時的訊息、端點對話框。
- **#43** 2026-12-22 網頁瀏覽器（檢視 › 網頁瀏覽器）：在 Windows 與 Linux 上開啟、分頁的新增與關閉（最後一個分頁關掉後
  JEditorBrowser 程序是否真的結束）、網址列的網址與搜尋、上一頁／下一頁／重新載入、`Ctrl+F` 頁內搜尋的筆數、
  `target="_blank"` 連結開新分頁、下載詢問位置與狀態列進度；開幾個分頁時的記憶體，以及背景分頁幾分鐘後凍結與卸載、
  切回來時重新載入；macOS 版改開系統瀏覽器。
- **#44** 2026-12-22 介面重作：圖示列的點擊、右鍵換邊與拿掉、小圓點；`Alt` 與 ☰ 展開主選單及收回的時機；工具視窗的拖曳調整大小、
  浮動、放到最大與重啟後還原；尋找列在分割編輯器中的位置；Feather、Feather Light 與其他主題在真的螢幕及 125%／150% 縮放下的
  對比與圖示清晰度；Windows 11 樣式下的外觀。
- **#64** 2026-12-23 當機復原與更新檢查：編輯中強制結束編輯器後重新啟動，還原、捨棄與稍後決定的對話框；當機報告的通知；正式版開啟 15 秒後的新版本
  通知與下載連結。
- **#66** 2026-12-23 語意上色在各配色下是否順眼（參數、類別、常數），打字與捲動時顏色會不會閃；問題視窗的「檢查整個專案」用在真的大專案。
- **#67** 2026-12-23 偵錯真的多程序程式（執行緒清單切換、繼續、停止），以及 Attach to Process 附加到執行中的伺服器。
- **#68** 2026-12-23 灰字建議搭配真的輸入法（注音、拼音）打字，以及三種補完各試一次。
- **#73** 2026-12-24 用真的注音與拼音輸入法打中文：組字中、選字時、送出後，以及之後移動與點擊時，游標是否一直看得到。
- **#69** 2026-12-23 用真正的 Claude 帳號各問一次五個模型，並在同一個對話裡切換模型與代理模式。
- **#72** 2026-12-23 用真的專案開啟 Dev Container：`mcr.microsoft.com/devcontainers/python` 映像、補全與錯誤是否符合容器裡的套件、終端機、
  從瀏覽器連 Django 或 Flask；在 Linux 上確認檔案的擁有者正確；用 Podman 各試一次。
- **#71** 2026-12-23 用真的 SSH 主機開啟遠端專案：執行、停止、輸入、測試、覆蓋率、偵錯各一次；啟動 Django 或 Flask，從本機的瀏覽器連同一個連接埠；
  中途拔掉網路，確認主機上沒有留下程式。
- **#70** 2026-12-23 用真正的 `glab` 與 GitLab 專案（gitlab.com 與自架各一）試 Merge Request 的清單、差異、簽出與建立。
- **#46** 2026-12-22 Linux 封裝版的瀏覽器、互動檢視與播放器：CI 已在 Linux x64 與 ARM64 上打包並啟動每個輔助程式，但沒有開網頁或播放檔案。
  在 Debian 13 或 Raspberry Pi 上各開一次；在 Ubuntu 24.04 上確認沙箱被擋時會改開系統的瀏覽器並顯示訊息。
- **#35** 2026-12-19 介面與 PyCharm 功能：重整後的選單（子選單是否好找、各語言名稱）、釘選分頁與重新開啟關閉的分頁、與剪貼簿比較、
  無干擾／簡報／禪／全螢幕模式在真的螢幕與多螢幕上的效果、對真的合併衝突使用三欄合併視窗、執行前工作串接另一個組態與外部指令；
  macOS 上補全彈窗的按鍵（offscreen 測不到）與清單按 Return 開啟；Python 主控台變數窗格與 IPython、Python Packages
  工具視窗連到真的 PyPI、擱置與取回、最近的變更；Pull Request 視窗對真的 GitHub 倉庫、Data View 對真的 pandas／NumPy
  資料與 debugpy、編輯器右鍵選單與分組後的設定對話框。

## 待辦

依序進行；每項完成就刪掉並記到 `docs/updates/`。

第一階段：穩定性

- **#74** CI 加一個 AddressSanitizer 工作（Linux x64，`JEDITOR_SANITIZE` 選項，`offscreen` 跑全部 C++ 測試）。完成條件：把 `ea8345c`
  的修正暫時拿掉時這個工作要失敗，放回去要通過；不拖慢原本三個平台的工作。
- **#75** 補「語言伺服器開著時」的測試：關分頁、關分割檢視、關專案、結束程式，各在診斷還在送的時候做一次。
- **#76** 〔未確認〕當機報告抓不到堆積損毀（`0xc0000374`）：2026-12-24 的當機沒有留下報告，推測這種例外不經過
  `SetUnhandledExceptionFilter`。先用子行程故意弄壞堆積來重現，再試 `AddVectoredExceptionHandler`。完成條件：子行程留下報告，正常例外
  不會多寫一份。
- **#77** 游標消失的修正（U-20261224-02）擴及其他可輸入的文字框：提交訊息、AI 助理、合併結果、結構搜尋、重訂基底的訊息等。抽成共用的
  做法，不要每個元件各寫一份。先等 #73 用真的輸入法確認修正有效。

第二階段：功能擴充

- **#78** 128 KiB 以上的檔案也能有語言功能。現在 `kBackgroundFileBytes` 同時決定「背景載入」與「關掉語言伺服器、補全、摺疊、大綱、
  Git 標記」；本專案 `.venv` 的 2134 個 Python 檔有 23 個超過。做法：把兩個門檻分開，沒有分頁顯示的檔案先開到 1 MiB，再依量測調整。
  完成條件：1 MiB 的檔案打字不卡，並記錄開檔與打字前後的記憶體與 CPU；分頁顯示的檔案維持唯讀。
- **#79** HTTP Client 的回應處理：從回應取值存成變數，給後面的請求用（例如登入後的 token）。先支援 `client.global.set` 搭配
  `response.body`／`response.headers` 的取值寫法，不執行任意 JavaScript，也就不必載入 Qt Qml（`Qt6Qml.dll` 5.1 MB）。看不懂的腳本照舊
  略過並說明。取到的值只放在記憶體，不寫進檔案。
- **#80** 部署到沒有 Python 的主機：SFTP 用系統的 `sftp`，FTP／FTPS 用 `curl`，都以參數清單啟動。密碼每次詢問，不儲存。現在的上傳
  靠遠端的 Python，那條路徑保留。
- **#81** 繁中指南補上只有英文的四頁：`plugins.md`、`color-schemes.md`、`pycharm-feature-map.md`、`pycharm-inspections.md`。

第三階段：發布品質

- **#53** 〔決定〕Windows 簽章與 macOS 公證要付費申請。winget 資訊清單已由發布流程產生（`exe/winget_manifest.py`），還要決定
  套件識別碼（目前用 `JE-Chen.JEditorNative`，送出後不能改）、實際安裝一次，再由擁有者送到 microsoft/winget-pkgs。
