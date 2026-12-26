---
title: 工具
parent: 繁體中文
nav_order: 11
---

# 工具

- [終端機](#終端機)
- [Python 主控台](#python-主控台)
- [Python 套件](#python-套件)
- [Jupyter 筆記本](#jupyter-筆記本)
- [資料庫](#資料庫)
- [HTTP 請求](#http-請求)
- [Docker 與 Podman](#docker-與-podman)
- [類別圖與圖表](#類別圖與圖表)
- [工作與情境](#工作與情境)
- [網頁瀏覽器](#網頁瀏覽器)
- [效能腳本](#效能腳本)

## 終端機

`Alt+F12` 在專案資料夾開啟終端機，並啟用專案的虛擬環境。

- 按 `Ctrl+Shift+T` 或 **+** 開新分頁。**+** 旁邊的箭頭可以改用別的 Shell，例如命令提示字元、Git Bash 或 WSL。
- 預設的 Shell 在 **設定 › 執行與終端機** 選擇。
- 輸出裡的檔案路徑是連結。在 `vim` 或 `htop` 這類使用滑鼠的程式裡，按住 `Shift` 可以選取文字。
- 從專案樹或檔案總管把檔案或圖片拖進終端機，就會貼上路徑，例如要拿圖片給代理看時。檔案會留在原處。

## Python 主控台

**檢視 › 工具視窗 › Python 主控台** 啟動專案的互動式直譯器。

- 在編輯器裡選取程式碼，按 `Alt+Shift+E` 送到主控台執行。
- **顯示變數** 在主控台旁邊列出變數。在變數上按右鍵選 **設定值…**，可以改成 `42` 或 `['a', 'b']` 這樣的 Python 字面值。
- 勾選 **有 IPython 時使用 IPython**，直譯器裡有 IPython 時就會使用它。

**表格。** 在這裡或偵錯器裡，於 DataFrame、Series、NumPy 陣列或巢狀串列上按右鍵，選 **以 DataFrame 檢視** 或 **以陣列檢視**。捲動時才載入資料列。
可以設定 `%.3f` 這樣的數字格式，**上色** 會把表格變成熱度圖。

## Python 套件

**檢視 › 工具視窗 › Python 套件** 列出專案直譯器的套件。輸入完整的名稱可以在 PyPI 找到套件，選擇版本後安裝；**檢查更新** 查看有沒有新版本。

## Jupyter 筆記本

開啟 `.ipynb` 檔案，或用 **檔案 › 新增 › 新增 Jupyter 筆記本…** 建立。沒有核心也能編輯；要執行，專案的直譯器裡需要 `ipykernel` 和
`jupyter_client`。開啟筆記本絕不會執行裡面的程式碼。

- `Ctrl+Enter` 執行儲存格，`Shift+Enter` 執行後移到下一格。
- 文字、圖片和表格顯示在儲存格下方。輸出裡的腳本不會執行。
- `ipywidgets` 的 **互動元件**（滑桿、按鈕、下拉選單等）用法和 JupyterLab 一樣。
- 自帶 JavaScript 的元件（例如 bqplot 圖表和地圖）會有 **開啟互動檢視** 按鈕，在另一個連著核心的視窗裡開啟。第一次使用時會從網路下載元件的程式碼。
  [有些系統沒有這個視窗](install.md#各系統的差別)；**在瀏覽器中開啟** 則到處都能用。

## 資料庫

**工具 › 資料庫** 開啟 SQLite、PostgreSQL、MySQL 或 MariaDB 的主控台。在 **設定 › 資料庫** 或用 **資料來源…** 加入連線。

- 左側瀏覽資料表，`Ctrl+Enter` 執行查詢。每個查詢分頁各自獨立。
- 查詢都是 **唯讀**，除非你選擇 **寫入…** 並確認。
- 結果最多顯示 1,000 列、100 欄，**匯出 CSV…** 可以存檔。
- **實體關聯圖** 畫出資料表、鍵和它們的關聯。

密碼在連線時詢問，絕不儲存。PostgreSQL 需要專案直譯器裡有 `psycopg` 3，MySQL 需要 `PyMySQL`。另一台電腦上的 MySQL 伺服器需要受信任的 TLS 憑證。

## HTTP 請求

把請求寫在 `.http` 或 `.rest` 檔案裡，格式和 PyCharm 相同，然後按 `Ctrl+Enter`，或點請求旁邊的綠色箭頭。
**工具 › HTTP Client › 在 HTTP Client 建立請求** 會開一個新檔案。

```http
### 列出訂單
GET https://api.example.com/orders?limit=10
Accept: application/json

### 建立訂單
POST https://api.example.com/orders
Content-Type: application/json

{"item": "tea", "count": 2}
```

- 雙大括號裡的變數來自檔案本身、`http-client.env.json`，機密則放在 `http-client.private.env.json`。在編輯器上方選擇環境。
- **HTTP Client** 視窗顯示狀態、時間、標頭和本文，並保留專案最近 50 筆回應。含有認證的標頭會遮蔽。

<!-- {% raw %} -->

### 使用回應裡的值

回應處理可以把值留給後面的請求用，例如登入後拿到的 token：

```http
### 登入
POST https://api.example.com/login
Content-Type: application/json

{"user": "me", "password": "{{password}}"}

> {%
    client.global.set("token", response.body.token);
%}

### 列出訂單
GET https://api.example.com/orders
Authorization: Bearer {{token}}
```

- 值可以來自 `response.body`、`response.status` 和 `response.headers.valueOf("名稱")`。
- 值只留在記憶體，關閉專案就清除，不會寫進檔案。
- 其他腳本不會執行。只要有一行不是這些寫法，那段處理就完全不執行，並在回應裡說明。

<!-- {% endraw %} -->

## Docker 與 Podman

開啟 **服務**（`Alt+8`），選擇 **Docker** 頁面。工具列可以選擇引擎。

- 容器依 Compose 專案分組。可以啟動、停止、重新啟動，或看最後 500 行記錄。
- **Compose 啟動** 和 **Compose 停止並移除** 使用專案的 `compose.yaml` 或 `docker-compose.yml`。
- **映像檔**、**磁碟區** 和 **網路** 列出其他資源，確認後可以移除。

在 Podman 上使用 Compose 需要 Podman 4.7 以上。

## 類別圖與圖表

- **工具 › 顯示類別圖**（`Ctrl+Alt+Shift+U`）畫出檔案或資料夾裡的類別，或模組之間的匯入關係。按兩下方塊可以開啟它，工具列可以縮放和存成 PNG。
- **工具 › 圖表** 把 CSV 或 TSV 檔案畫成圖表。
- **工具 › JSONPath** 查詢開啟中的 JSON 檔案，並標出符合的內容。
- **工具 › Python › 顯示 Python 位元組碼** 顯示目前檔案的位元組碼。

## 工作與情境

**情境** 是一組具名的已開啟檔案。每件工作存一份，就能在它們之間切換。

| 動作 | 按鍵 |
| --- | --- |
| 把開啟中的檔案存成情境 | `Alt+Shift+S` |
| 載入情境 | `Alt+Shift+L` |
| 關閉所有沒有未儲存變更的檔案 | `Alt+Shift+X` |
| 開始處理一個議題 | `Alt+Shift+N` |

**工具 › 工作與情境 › 開啟工作…** 列出指派給你的議題。GitHub 和 GitLab 使用 `gh` 和 `glab` 程式。Jira 和 YouTrack 則在
**工具 › 工作與情境 › 設定議題系統…** 填入伺服器，權杖取自 `JIRA_API_TOKEN` 或 `YOUTRACK_TOKEN`，或每次啟動編輯器後詢問一次。
每件工作有自己的情境，編輯器會累計你花的時間。

## 網頁瀏覽器

**檢視 › 網頁瀏覽器** 開啟有分頁、頁內尋找和下載功能的瀏覽器視窗。在網址列輸入網址會直接開啟，輸入其他文字則會搜尋。它是獨立的程式，關閉視窗就結束。
背景分頁過幾分鐘會凍結，切回來時重新載入。沒有內附瀏覽器，或它無法啟動時，會改開你自己的瀏覽器。

### 把網頁元素交給代理

想請代理修改網頁上看到的東西時（例如開發伺服器顯示的頁面）：

1. 在瀏覽器按 **對元素寫意見** 或 `Ctrl+Shift+C`，再點那個元素。按 `Esc` 取消。
2. 寫下要怎麼改，按 **交給代理**。

文字會放進這個視窗終端機裡的[代理](collaboration-ai.md#看每個代理在做什麼)的輸入框，有好幾個代理時讓你選。看過之後按 `Enter` 才會送出。內容有你的意見、
網頁位址、CSS 選擇器，以及元素的大小、文字、主要樣式與 HTML，太長的會截短。

- 不會帶出密碼與隱藏欄位的值。網頁不在這台電腦或區域網路時，位址 `?` 之後的部分也不會帶出。
- 點到內嵌框架時，選到的是整個框架。
- 網頁看不到你寫的意見。

## 效能腳本

**說明 › 執行效能腳本…** 測量編輯器做某件事要花多久。腳本是文字檔，一行一個步驟：

```text
# 開一個大檔案並在裡面打字
%openFile src/app.py 120
%goto 120 1
%type value = compute()\n
%action 重新格式化程式碼
%waitForBackground 10000
%wait 500
```

| 步驟 | 作用 |
| --- | --- |
| `%openFile <檔案> [行]` | 開啟專案裡的檔案 |
| `%goto <行> <欄>` | 移動游標 |
| `%type <文字>` | 模擬按鍵；`\n` 是 `Enter` |
| `%action <名稱>` | 用選單文字執行指令 |
| `%wait <毫秒>` | 等待 |
| `%waitForBackground [毫秒]` | 等到背景工作完成 |
| `%waitForReview [毫秒]` | 等到[審查](review.md)視窗顯示第一個差異 |

結果會列出每一步的時間，以及之後的編輯器記憶體。
