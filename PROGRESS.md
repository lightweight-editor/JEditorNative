# PROGRESS：JEditor Native 待辦

只放還沒做的事，一律以繁體中文記錄。做完就在同一個 commit 裡刪掉這條，並在 `docs/updates/` 新增一筆 `#done` 紀錄。
編號 `#n` 不重用。標記：〔決定〕需擁有者拍板、〔阻塞〕在等別的事、〔未確認〕觀察到但還沒證實。

## 方向

2026-12-25 擁有者決定：定位從「輕量版 PyCharm」改成「**AI 寫程式時，人用來審查、偵錯和接手的輕量工作台**」。

- **暫停補 PyCharm 的對等功能。** 現有功能保留並修正錯誤，不再新增。新功能要能讓審查、偵錯或接手更快，否則不做。
  `docs/pycharm-feature-map.md` 只在現有行為改變時更新。
- **不擴充內建 AI 助理。** 寫程式交給使用者選的代理（Claude Code、Codex 等），這裡負責看、查錯與接手。
- **先做審查，再做 MCP 工具。** [PyCharm 的 MCP 伺服器](https://www.jetbrains.com/help/pycharm/mcp-server.html)已有檔案問題、重新命名與
  執行組態，說明裡也提到啟動偵錯的工具；用 debugpy 的開源 MCP 伺服器也有好幾個。所以這些工具是必備，不是優勢。優勢要來自
  「外部代理改完後，人能很快看完並交回意見」、「人和代理共用同一個偵錯工作階段」，以及同時開好幾個 worktree 仍然省記憶體。
- **接下來的重點是和代理協作**（2026-12-25 擁有者決定），參考 [Orca](https://github.com/stablyai/orca)（MIT，Electron 桌面程式，同時啟動與調度很多個代理）。
  - 採用：知道每個代理在工作、等人還是做完（[Agents & sessions](https://orca.dev/docs/model/agents-sessions)）、做完時通知、
    把意見一次送給選定的代理（[Annotate AI Diff](https://orca.dev/docs/review/annotate-ai-diff)）、新 worktree 的準備指令、
    代理自己寫一行進度（[Worktree checkpoints](https://orca.dev/docs/cli/worktree-checkpoints)）。
  - 2026-12-26 重新看過它的全部功能，適合的排成 #107–#119。挑選的標準：讓審查、偵錯或接手更快，不常駐新的程序，不必用到代理的登入資訊。
  - 不採用：排程機器人、手機 App、雲端主機、聊天介面、多代理調度、帳號切換、代理瀏覽器、操控桌面、手機模擬器、語音輸入，以及替你寫提交訊息。
    這些會讓編輯器變重，或是代理自己就有。
  - 不採用它的常駐背景程式（關掉視窗後代理繼續跑）：要多一個一直執行的程序。改用 #107，重新打開時接回原本的對話。
  - 不同的做法：Orca 啟動代理時預設加上略過權限確認的參數，這裡一律沿用代理自己的權限設定。Orca 的說明沒有提到和代理共用偵錯工作階段，
    這裡要把失敗的測試與停下來的偵錯狀態也能一鍵交給代理。
- **實體驗收的順序**：先做和新定位有關的 #2、#14、#15、#16、#64、#67，以及 #27 裡的 MCP。其餘保留，不擋發布。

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

- **#86** 第一階段的試用：用真的代理工作一週，每次審查記下用了哪個工具、為什麼。如果有一半以上改用 `git diff` 或其他編輯器，先改善
  審查，再發布第二階段。
- **#102** 用真的 Claude Code 與 Codex 帳號確認代理狀態：在編輯器的終端機與外面的終端機各跑一次，看狀態列、分頁與通知是否跟得上
  「工作中、在等你、做完」，包括等待核准與中途按 `Esc`。Codex 要先在 `/hooks` 信任複製的 hook。自動測試用的是照官方文件寫的事件內容。
  也從「Git › 工作樹…」各啟動一次，確認它收到要做的事、會照原本的設定詢問權限。
  在代理視窗確認：送出的文字與中斷真的有作用、執行中的 Codex 有狀態與花費、等核准時不能送出文字，以及 Linux 與 macOS 上掃得到代理。
  執行 `agy` 時看 Antigravity 的工作中、在等你、做完是否正確。Gemini CLI、Copilot CLI、OpenCode、Kilo CLI、Qwen Code、Pi、Kimi CLI、Droid、
  Goose 與 Crush 的紀錄是照公開的程式碼寫的，有在用的話，核對一次它們的花費。
  額度：按一次「顯示 Antigravity 的額度」，和 `agy` 裡的 `/usage` 核對；再和 Claude Code 的 `/usage`、Codex 的 `/status` 各核對一次。

## 待辦

依序進行；每項完成就刪掉並記到 `docs/updates/`。每一項都要有 Qt Test、四種語言的介面文字、英文與繁中的使用指南，並量測前後的記憶體與 CPU。

發布

- **#53** winget 上架。套件識別碼是 `JE-Chen.JEditorNative`，不付費申請 Windows 簽章與 macOS 公證（擁有者決定，2026-12-24）。
  v0.1.0.91 已送出（microsoft/winget-pkgs#516501，2026-12-25）。自動檢查全部通過，貢獻者授權條款（CLA）已同意。
  剩下：等套件庫的審核人員核准，並依意見修正，直到合併。

和代理協作：第一批，每天都用得到

- **#108** 跳到下一個在等你的代理（Jump palette、Agents feed）。一個快捷鍵依序走過所有視窗裡在等你或剛做完的代理；「尋找」視窗也找得到代理與工作樹。
  代理視窗顯示它最後一句回答的開頭，看過的不再算新的。
- **#109** 提交失敗與合併衝突交給代理（Fix with AI、Resolve with AI）。提交被 hook 擋下時，把輸出與要提交的檔案清單放進代理的輸入框；合併、rebase 或
  cherry-pick 有衝突時，放進衝突的檔案與兩邊的來源。和現有的「交給代理」一樣，由使用者按 `Enter`。
- **#110** 把檔案或圖片拖進終端機，貼上加好引號的路徑（Drag files to agents），從專案樹與檔案總管都可以。
- **#111** 新工作樹帶齊 Git 忽略的檔案（`.worktreeinclude`）。照專案根目錄的 `.worktreeinclude` 把 `.env` 之類的檔案複製過去，Claude Code 也用同一個檔案。
  只複製同時被 Git 忽略的，不跟著連結離開專案，也不執行任何東西；建立前列出會複製哪些。

第二批，審查更快

- **#112** 自己改的不用再審查（Attribution 的精簡版）。在編輯器裡打字並存檔的變更直接算看過，審查只剩別人改的；可以關掉。同一處後來又被代理改過就重新算未看。
  MCP 工具造成的修改算代理的。不標示是哪個代理寫的，因為分不準。
- **#113** 審查畫面補三樣：意見可以寫在好幾行上、忽略只有空白的變更、圖片前後並排比較。按 `T` 時沒有代理，就能直接啟動一個並帶上意見。
- **#114** CI 失敗與 PR 的逐行意見交給代理（Fix broken checks、PR comments）。目前失敗的檢查只能開網頁，逐行意見沒有顯示。改成在編輯器裡看失敗工作的
  紀錄結尾，逐行意見顯示在審查的那一行，選取後交給代理。用 `gh` 與 `glab`，不另外登入；別人寫的意見可能夾帶指令，所以要先讓使用者看過才放進去。

第三批，同時很多個代理

- **#115** 讓做完的代理休息（Agent hibernation，依賴 #107）。2026-12-26 量到四個 Claude Code 各占 420–1,450 MiB，編輯器只有 36 MiB。清單顯示每個代理的記憶體，
  「休息」結束已經做完的代理，點它時用 #107 接回。只限這個視窗的終端機；它啟動的程式還在跑（例如開發伺服器）就不能休息。先只做手動。
- **#116** 工作樹收尾（Workspace cleanup）。總覽加上 PR 是否已合併與 CI 結果；「整理…」列出已合併、沒有未提交修改的工作樹與占用空間，一次刪掉資料夾與分支。
  刪除前列出 Git 忽略但可能要留的檔案。不做自動刪除。
- **#117** 從議題開工（Tasks）。從現有的 GitHub、Jira、YouTrack 議題清單直接建立工作樹並啟動代理，帶入標題、內文與連結，送出前可以改。

第四批（2026-12-26 擁有者決定要做）

- **#118** 把網頁上的元素交給代理（Design Mode）。在網頁瀏覽器點一個元素，把選擇器、HTML 與意見交給代理。只有寫網頁時有用；要改
  `JEditorBrowser`，編輯器本身不變重。
- **#119** 找出 WSL 裡的代理。目前看不到。只有在 WSL 裡執行代理的人需要；要在每個發行版裡執行一次查詢，會叫醒 WSL。
