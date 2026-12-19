---
title: 編輯
parent: 繁體中文
nav_order: 4
---

# 編輯

快捷鍵沿用 PyCharm 的 Windows 預設按鍵對應。`Ctrl+Y` 是重做，與「Windows Proper Redo」相同；每個快捷鍵都可以在
**設定 › 按鍵對應** 中變更。

## 常用按鍵

| 動作 | 按鍵 |
| --- | --- |
| 註解／取消註解行 | `Ctrl+/`（區塊註解 `Ctrl+Shift+/`） |
| 重複行或選取範圍 | `Ctrl+D` |
| 上移／下移行 | `Alt+Shift+Up` / `Alt+Shift+Down` |
| 上移／下移陳述式 | `Ctrl+Shift+Up` / `Ctrl+Shift+Down` |
| 在下方／上方開始新行 | `Shift+Enter` / `Ctrl+Alt+Enter` |
| 完成目前陳述式 | `Ctrl+Shift+Enter` |
| 擴大／縮小選取範圍 | `Ctrl+W` / `Ctrl+Shift+W` |
| 重新格式化程式碼 | `Ctrl+Alt+L` |
| 自動縮排行 | `Ctrl+Alt+I` |
| 切換大小寫／合併行 | `Ctrl+Shift+U` / `Ctrl+Shift+J` |
| 對應的括號 | `Ctrl+Shift+M` |
| 循環展開單字 | `Alt+/` |
| 從歷史記錄貼上／以純文字貼上 | `Ctrl+Shift+V` / `Ctrl+Alt+Shift+V` |
| 復原／重做 | `Ctrl+Z` / `Ctrl+Shift+Z` 或 `Ctrl+Y` |

## 多重游標與欄選取

- `Alt+J` 將選取內容的下一個相符項目加入選取，`Alt+Shift+J` 取消最後一個，`Ctrl+Alt+Shift+J` 選取所有相符項目。
- `Alt+Shift`+點選可以新增游標；`Alt`+拖曳可以做欄選取。
- `Alt+Shift+Insert` 切換欄選取模式，`Alt+Shift+G` 在每個選取行的結尾放一個游標。

## 範本與程式碼片段

- **即時範本**：輸入縮寫後按 `Tab`，或按 `Ctrl+J` 挑選範本。用 `Tab` 在預留位置之間移動。
  **程式碼 › 環繞…**（`Ctrl+Alt+T`）會把選取範圍包起來，**解除包裝/移除…**（`Ctrl+Shift+Delete`）則可還原。
- Python 的**後置範本**：先輸入運算式，再輸入 `.if`、`.ifn`（is None）、`.ifnn`（is not None）、`.not`、
  `.par`、`.for`、`.while`、`.return`、`.print`、`.len`、`.isinstance` 或 `.main`，然後按 `Tab`。
- HTML 與 CSS 中的 **Emmet**：在單獨一行輸入 `ul>li.item*2` 並按 `Tab`。
- 在 **設定 › 程式碼樣式與範本** 中編輯範本。

## 摺疊

摺疊區段來自語法樹、語言伺服器、縮排，以及 `# region` / `# endregion` 註解。

| 動作 | 按鍵 |
| --- | --- |
| 摺疊／展開 | `Ctrl+-` / `Ctrl+=` |
| 全部摺疊／全部展開 | `Ctrl+Shift+-` / `Ctrl+Shift+=` |
| 摺疊選取範圍 | `Ctrl+.` |
| 以自訂區段包圍 | `Ctrl+Alt+.` |
| 展開至第 1–5 層 | `Ctrl+*` 再按數字 |

## 文字工具

**編輯 › 文字** 可以處理選取範圍或整個檔案：排序、反轉、移除重複行或空白行、移除行尾空白、轉換縮排、依分隔符號對齊、
變更命名風格（snake_case、camelCase、PascalCase、kebab-case、UPPER_SNAKE_CASE）、Base64、URL、HTML 與 JSON 跳脫、
數字進位轉換以及統計資訊。

## 檔案與編碼

- 檔案會保留原本的編碼、位元組順序標記（BOM）與行分隔符號，可以從狀態列變更；支援 Big5、GBK、GB18030、Shift_JIS
  與 UTF-16。儲存採用不可分割（atomic）的寫入方式。
- 視窗失去焦點時會自動儲存編輯內容。其他程式修改過的檔案會重新載入；若你有未儲存的變更，會先詢問你。
- 128 KiB 以上的檔案會以純文字模式開啟並在背景載入；非常大或行非常長的檔案會以分頁方式唯讀開啟。上限為 50 MiB。
- 支援 `.editorconfig` 中關於縮排、行分隔符號、字元集、空白與結尾換行的設定。

## 安全網

- **本機歷程記錄**（**Git › 目前檔案 › 顯示本機歷程記錄…** 或專案樹的右鍵選單）會保留每個已儲存檔案的舊版本，與 Git 無關，
  可以比較差異或還原。
- **草稿檔案**（`Ctrl+Alt+Shift+Insert`）是任何語言的臨時檔案，存放在專案之外。**工具 › 草稿檔案…** 會列出它們。
- **巨集**：**編輯 › 開始錄製巨集**，然後 **播放上一個巨集**。

## 圖片、音訊與影片

- **圖片**（PNG、JPEG、GIF、BMP、ICO、WebP、TIFF、TGA、ICNS、SVG 等）會在檢視分頁中開啟。可以用工具列或 `Ctrl`＋滑鼠滾輪縮放，
  **符合視窗** 或以 **1:1** 顯示。動畫 GIF 會播放。超大的圖片在載入時就縮成每邊最多 4096 像素，記憶體用量才低；資訊列會註明。
  SVG 檔案有 **當成文字編輯** 按鈕可以開啟程式碼。
- **音訊與影片**（MP3、WAV、FLAC、OGG、M4A、AAC、MP4、MOV、MKV、WebM、AVI…）會在小的播放視窗中開啟，有播放／暫停、進度列、
  時間、音量與靜音。播放器是獨立的程式，開第一個影音檔時才啟動，編輯器本身不會載入影音函式庫。

## 書籤

| 動作 | 按鍵 |
| --- | --- |
| 切換書籤 | `F11` |
| 以數字或字母標記書籤 | `Ctrl+F11` |
| 跳至編號書籤 | `Ctrl+0` … `Ctrl+9` |
| 顯示書籤 | `Shift+F11` |
| 書籤工具視窗 | `Alt+2` |

## 外觀與版面

- **檢視 › 向右分割／向下分割** 可以同時顯示一個檔案兩次；在「前往檔案」中按 `Shift+Enter` 會在右側開啟檔案。
- 階層連結列、固定行（所在的類別與函式會固定在頂端）、嵌入提示、縮排輔助線、空白字元、方法分隔線與自動換行，
  都在 **檢視** 選單中。
- 用 `Alt+Shift+.` / `Alt+Shift+,` 縮放編輯器，用 `Alt+Shift+=` / `Alt+Shift+-` 縮放整個 IDE
  （`Alt+Shift+0` 重設）。
- **檢視 › 檢查拼字** 會標出常見的英文拼字錯誤，`Ctrl+;` 跳到下一個。
- Markdown 檔案會顯示即時預覽；`Ctrl+Alt+Q` 在編輯器、分割與預覽之間切換。
