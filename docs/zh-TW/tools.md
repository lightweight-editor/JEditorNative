---
title: 工具
parent: 繁體中文
nav_order: 9
---

# 工具

## 終端機與 Python 主控台

- **終端機**（`Alt+F12`）會在專案資料夾中開啟 PowerShell，並已啟用專案的 venv。用 `Ctrl+Shift+T` 開啟更多分頁。
  支援中文、日文與韓文輸入，輸出中的檔案路徑都是連結。使用滑鼠的程式（vim、htop、mc）會收到點擊與滾輪，按住 `Shift` 可自行選取文字；
  調整大小時長行（包括回捲內容）會重新排行。**設定 › 執行與終端機** 可從這台電腦找到的 Shell（PowerShell 7、Windows PowerShell、命令提示字元、Git Bash、WSL）
  或任何命令列選擇預設 Shell；**+** 旁的 **▾** 可用其他 Shell 開一個分頁。
- **檢視 › 工具視窗 › Python 主控台** 會啟動專案的互動式直譯器。在編輯器中選取程式碼後按 `Alt+Shift+E`，就會把它送到主控台執行。工具列的 **顯示變數** 會在主控台旁列出它的變數；字典、串列與物件可以展開查看內容（安全地顯示值，不會執行屬性）。
  在變數或串列、字典的一項上按右鍵選 **設定值…**，可以輸入 `42`、`'text'`、`[1, {'a': 2}]` 這類 Python 字面值；主控台以
  `ast.literal_eval` 讀取，不會執行任何程式碼。
  開啟 **有 IPython 時使用 IPython** 時，專案直譯器裝有 IPython 就會使用它。
- 在主控台變數或偵錯器的變數上對 DataFrame、Series、NumPy 陣列或巢狀串列按右鍵，選 **以 DataFrame 檢視**／**以陣列檢視**
  （主控台也可雙擊）。資料檢視會隨捲動載入資料列，顯示 dtype 與形狀，超過二維的陣列可選切片，並可設定 `%.3f` 之類的浮點數格式與
  **上色** 熱度圖。
- **檢視 › 工具視窗 › Python 套件** 列出專案直譯器的套件，可依確切名稱在 PyPI 找套件、查看版本與連結、檢查已安裝套件的更新，
  並依你選的 pip／uv 安裝、升級或刪除。**工具 › 顯示 Python 位元組碼** 顯示目前 Python 編輯器內容的 `dis` 輸出。

## Jupyter 筆記本

**檔案 › 新增 › 新增 Jupyter 筆記本…** 會建立筆記本；開啟 `.ipynb` 檔案會顯示它的儲存格。離線也能編輯。

- 用 `Ctrl+Enter` 執行儲存格，或用 `Shift+Enter` 執行後移到下一格。儲存格在專案直譯器的常駐核心中執行，需要
  `jupyter_client` 與 `ipykernel`。
- 輸出可以顯示文字、PNG 圖片，以及 HTML（例如 pandas DataFrame）的靜態表格（絕不會載入腳本與外部資源）。
  `input()` 與 `getpass()` 會開啟輸入框。
- ipywidgets 的 **互動元件** 會以原生控制項顯示在輸出上方：滑桿、進度條、文字與數字欄位、核取方塊、切換按鈕、下拉選單與
  選項按鈕、按鈕、標籤、HTML（以文字顯示）、HBox／VBox 與 Output。拖動滑桿或按下按鈕會執行核心裡的 observe 與
  回呼，和 JupyterLab 一樣。
- 需要自己 JavaScript 的元件（例如 bqplot 圖表或 ipyleaflet 地圖）會顯示 **開啟互動檢視**：另一個視窗用內建的瀏覽器引擎畫出元件，
  並持續連著核心，所以選取、縮放與回呼都和 JupyterLab 一樣。元件的 JavaScript 第一次使用時會從網路下載。
  **在瀏覽器中開啟** 則是存一份快照給你的網頁瀏覽器；在那裡的操作不會傳回核心。
- 開啟筆記本時絕不會執行其中的程式碼。

## 資料庫

**工具 › 資料庫** 可開啟 SQLite、PostgreSQL 與 MySQL／MariaDB 主控台（PostgreSQL 需要 `psycopg` 3，MySQL／MariaDB 需要專案
直譯器裡的 `PyMySQL`；用 **設定 › 資料庫 › 新增** 加入連線）。密碼在連線時詢問、不會儲存；遠端 MySQL 主機需要受信任的 TLS 憑證。

- 瀏覽結構描述與表格、預覽資料列，並在各自獨立的查詢分頁中用 `Ctrl+Enter` 執行查詢。
- 查詢分頁預設為唯讀，寫入需要明確確認。結果最多 1,000 列、100 欄，可以匯出為 CSV。
- **實體關聯圖** 會把表格、欄位、主鍵與外鍵畫成實體關聯圖。

## 服務與 Docker

**服務**（`Alt+8`）會列出正在執行的組態；當 `docker` 或 `podman` CLI 可用時，還有一個 **Docker** 頁面。工具列可選容器引擎：
自動（有 docker 用 docker，否則用 podman）、Docker 或 Podman；Podman 的 Compose 需要 Podman 4.7 以上與 compose provider。頁面內容：

- 依 Compose 專案分組的容器：啟動、停止、重新啟動，或顯示單一容器或整個專案最後 500 行記錄；
- 針對專案的 `compose.yaml` 或 `docker-compose.yml` 執行 **Compose 啟動**／**Compose 停止並移除**（停止前會先詢問）；
- **映像檔**、**磁碟區** 與 **網路** 分頁，確認後可移除資源。

## 類別圖與圖表

- **工具 › 顯示類別圖**（`Ctrl+Alt+Shift+U`）：檔案或資料夾的 UML 類別圖，以及模組匯入關係圖。按兩下方塊即可開啟；
  工具列上有「另存為 PNG」。
- **工具 › 圖表** 可以把 CSV 或 TSV 檔案繪製成圖表。
- **工具 › JSONPath** 會查詢目前的 JSON 內容並醒目提示符合的項目。

## 工作與情境

情境是一組具名的已開啟檔案。**工具 › 工作與情境**：

| 動作 | 按鍵 |
| --- | --- |
| 將已開啟的檔案儲存為情境 | `Alt+Shift+S` |
| 載入情境 | `Alt+Shift+L` |
| 清除情境（關閉沒有未儲存變更的分頁） | `Alt+Shift+X` |
| 從議題系統開啟工作 | `Alt+Shift+N` |

**開啟工作…** 會列出指派給你的未結議題，來源可以是 Jira 或 YouTrack（**設定議題系統…**，權杖取自 `JIRA_API_TOKEN` /
`YOUTRACK_TOKEN`，或每個工作階段詢問一次），也可以透過 `gh` 取得 GitHub 議題、透過 `glab` 取得 GitLab 議題。每個工作
都保有自己的情境，編輯器位於前景的時間也會依工作分別累計。

## 效能腳本

**說明 › 執行效能腳本…** 會量測 IDE 操作花多久時間，像 JetBrains 的 Performance Testing 外掛。腳本是一個文字檔，一行一個步驟：

```text
# 開一個大檔案並在裡面打字
%openFile src/app.py 120
%goto 120 1
%type value = compute()\n
%action Reformat Code
%waitForBackground 10000
%wait 500
```

`%openFile`（相對於專案，可加行號）、`%goto <行> <欄>`、`%type`（真的按鍵，`\n` 是 Enter）、`%action`（選單指令的文字）、
`%wait <毫秒>` 與 `%waitForBackground [毫秒]` 都在真正的視窗裡執行。結果會列出每一步的時間與之後的編輯器記憶體，並有 **複製** 按鈕。

## HTTP Client

開啟 `.http` 或 `.rest` 檔（或用 **工具 › HTTP Client › 在 HTTP Client 建立請求**），按 `Ctrl+Enter` 或點請求旁的綠色箭頭，
即以 curl 送出；**執行檔案中所有請求** 會依序送出。請求使用 PyCharm 的格式：請求之間用 `###`、`# @name`、標頭、本文或
`< ./file`，以及來自檔案、`http-client.env.json` 與 `http-client.private.env.json` 的 {% raw %}`{{變數}}`{% endraw %}（在橫幅選擇環境）。
**HTTP Client** 工具視窗顯示狀態、時間、標頭與本文，並保存每個專案最近 50 筆回應，含認證的標頭會遮蔽。不會執行回應處理腳本
（{% raw %}`> {% %}`{% endraw %}）。

## 其他工具

- **繪圖** 工具視窗會顯示執行時產生的 matplotlib 圖。
- **檢視 › 網頁瀏覽器** 會在獨立的視窗開啟有分頁的網頁瀏覽器：上一頁、下一頁、重新載入，網址列打網址就開、打其他文字就搜尋，
  **+** 或 `Ctrl+T` 開新分頁，`Ctrl+F` 在頁面中尋找，下載時會詢問存放位置。瀏覽器是獨立的程式，打開時才啟動、關掉視窗就結束，
  其他時候不佔記憶體。網頁要開新視窗時改開新分頁；在背景放了幾分鐘的分頁會先凍結再卸載，切回來時才重新載入。
  沒有附帶瀏覽器的版本（macOS 版）會改開系統的瀏覽器。
- **程式碼 › 建置專案**（`Ctrl+F9`）會檢查每個 Python 檔案是否有語法錯誤。
- **工具 › 遠端主機**、**部署** 與 **遠端開發**：請參考[遠端工作](remote.md)。
- **Code With Me**、**AI 助理** 與 **MCP 伺服器**：請參考[協作與 AI](collaboration-ai.md)。
