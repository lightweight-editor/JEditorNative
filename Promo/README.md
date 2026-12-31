# JEditor Native 影片與貼文

影片檔（MP4）只放在本機，不在倉庫裡。先把影片放進 `Tour`、`Commands` 和 `Facebook` 資料夾，檔名與旁邊的封面相同，下面的影片連結和播放頁才能使用。文字版、封面和字幕不受影響。

**[開啟離線播放頁](index.html)**。備妥影片後，用瀏覽器開啟 `Promo` 資料夾裡的 `index.html`，不需要架網站。用本機的 Markdown 閱讀器開啟這份說明時，可點下表的語言、版位或時間，直接開到想看的影片和段落。影片會先暫停，按下播放即可觀看。

- 想看怎麼交接錯誤，輸入「交接」或 `05:54`。也能搜尋 `Ctrl+Alt+Shift+K` 等快捷鍵。點段落開始播放，點章節旁的箭頭只會展開目錄。
- 想停下來對照操作，先暫停影片。按「上一段」或「下一段」會停在該段開頭。搜尋時，這兩個按鈕只在符合的段落間移動。按「重播」會從目前這一段的開頭繼續播放。
- 選「指令速查」，試著輸入 `Ctrl+Shift+9` 或 `Type Migration`。點搜尋結果就會跳到操作範例，影片下方會標出符合的指令。速查影片是繁體中文，切換語言可對照英文或簡中名稱。
- 導覽和速查會分別記住播放位置與搜尋內容，重新整理後回到連結指定的起點。切換導覽語言也會保留進度。
- 切到 Reels、動態消息或限時動態，就能預覽該版短片並複製貼文。瀏覽器若限制剪貼簿，頁面會選取全文，按 `Ctrl+C` 或 `⌘C` 即可。
- 影片下方可開啟對應的影片、封面、字幕與文字檔。需要另存時，在連結上按右鍵選擇「另存連結」。

## Facebook

選好版位後，上傳該列的影片。封面、貼文與字幕都在同一列。Reels 和動態消息各 36 秒，限時動態 15 秒。三支短片都有繁中畫面解說。

| 版位 | 開場 | 影片 | 封面 | 貼文 | 字幕 |
| --- | --- | --- | --- | --- | --- |
| [Reels · 9:16](index.html?film=Reels) | 滿 50 元免運，怎麼還收 5 元？ | [1080 × 1920](Facebook/JEditor-Native-Reels.mp4) | [JPG](Facebook/JEditor-Native-Reels.jpg) | [貼文全文](Facebook/JEditor-Native-Reels.txt) | [SRT](Facebook/JEditor-Native-Reels.zh_TW.srt) |
| [動態消息 · 4:5](index.html?film=Feed) | 兩項通過，還有一項呢？ | [1080 × 1350](Facebook/JEditor-Native-Feed.mp4) | [JPG](Facebook/JEditor-Native-Feed.jpg) | [貼文全文](Facebook/JEditor-Native-Feed.txt) | [SRT](Facebook/JEditor-Native-Feed.zh_TW.srt) |
| [限時動態 · 9:16](index.html?film=Stories) | 兩次都全過，測的也一樣嗎？ | [1080 × 1920](Facebook/JEditor-Native-Stories.mp4) | [JPG](Facebook/JEditor-Native-Stories.jpg) | [貼文全文](Facebook/JEditor-Native-Stories.txt) | [SRT](Facebook/JEditor-Native-Stories.zh_TW.srt) |

## 完整功能導覽

從一筆多收 5 元的訂單開始，找出被跳過的測試，接著看如何在三棵 Git 工作樹之間整合退款修正。每支影片長 6 分 24 秒，含八個章節。文字版可搜尋操作名稱、時間和快捷鍵。

| 語言 | 影片 · 1920 × 1080 | 封面 | 文字版 | 字幕 |
| --- | --- | --- | --- | --- |
| [繁體中文](index.html?lang=zh-TW) | [完整功能導覽](Tour/JEditor-Native-zh-TW.mp4) | [JPG](Tour/JEditor-Native-zh-TW.jpg) | [時間與操作](Tour/JEditor-Native-zh-TW.md) | [SRT](Tour/JEditor-Native-zh-TW.srt) |
| [简体中文](index.html?lang=zh-CN) | [完整功能介绍](Tour/JEditor-Native-zh-CN.mp4) | [JPG](Tour/JEditor-Native-zh-CN.jpg) | [时间与操作](Tour/JEditor-Native-zh-CN.md) | [SRT](Tour/JEditor-Native-zh-CN.srt) |
| [English](index.html?lang=en) | [Feature tour](Tour/JEditor-Native-en.mp4) | [JPG](Tour/JEditor-Native-en.jpg) | [Timestamps and shortcuts](Tour/JEditor-Native-en.md) | [SRT](Tour/JEditor-Native-en.srt) |

| 起點 | 章節 | 影片內容 |
| --- | --- | --- |
| [00:00](index.html?t=00:00) | 審查與偵錯 | 比較修改、找出略過的測試、逐行留言、偵錯與重跑 |
| [00:48](index.html?t=00:48) | 與代理協作 | 工作狀態、用量、工作樹、交辦、MCP 權限、AI 助理與共同編輯 |
| [01:36](index.html?t=01:36) | 編輯與導覽 | Python 環境、檔案與符號搜尋、呼叫階層、補全、多重游標與範本 |
| [02:24](index.html?t=02:24) | 重構與測試 | 分割視窗、本機歷程、Ruff、重構、執行組態、測試順序、涵蓋範圍與效能 |
| [03:12](index.html?t=03:12) | 版本控制與資料 | Git、合併衝突、議題、PR、終端機、Python 主控台、Jupyter 與 SQL |
| [04:00](index.html?t=04:00) | 工具與遠端開發 | HTTP、網頁標記、Markdown、SSH、容器、開發板、外掛與設定同步 |
| [04:48](index.html?t=04:48) | 進階開發工具 | 互動課程、比較檔案、產生方法、語言伺服器、路由、中斷點與效能腳本 |
| [05:36](index.html?t=05:36) | 工作樹整合實例 | 重現退款錯誤、交接測試順序、核對分工、逐段帶入修改與驗收 |

## 指令速查

[開啟速查](index.html?film=Commands) · [播放繁中影片](Commands/JEditor-Native-Commands-zh-TW.mp4) · [三語指令表](Commands/JEditor-Native-Commands-zh-TW.md) · [封面](Commands/JEditor-Native-Commands-zh-TW.jpg) · [字幕](Commands/JEditor-Native-Commands-zh-TW.srt)

影片示範 Windows 開發版。從 [00:08](index.html?film=Commands&t=00:08) 看如何用 `Shift+H` 跳回上一則審查提示。如果你安裝的版本還沒有這個快捷鍵，選取標有 ⚠ 的檔案，再點差異上方的提示即可。想用數字快速跳到書籤？從 [03:36](index.html?film=Commands&t=03:36) 看設定與跳轉。

影片長 12 分 48 秒，分成 96 段。每段用一個例子說明相關的指令、入口與 Windows 預設按鍵。暫停就能對照操作。指令表收錄 506 筆主視窗動作和 16 組審查、開發板操作。同一功能可能有多個入口。按 `Ctrl+F` 可用繁中、英文、簡中名稱或快捷鍵查找。

| 起點 | 章節 | 起點 | 章節 |
| --- | --- | --- | --- |
| [00:00](index.html?film=Commands&t=00:00) | 指令、審查與代理 | [06:24](index.html?film=Commands&t=06:24) | 摺疊、產生與重構 |
| [01:04](index.html?film=Commands&t=01:04) | 專案、檔案與偏好 | [07:28](index.html?film=Commands&t=07:28) | 執行、偵錯與測試 |
| [02:08](index.html?film=Commands&t=02:08) | 搜尋與追蹤使用處 | [08:32](index.html?film=Commands&t=08:32) | Git 歷程與本機變更 |
| [03:12](index.html?film=Commands&t=03:12) | 結構、書籤與分頁 | [09:36](index.html?film=Commands&t=09:36) | 送審、議題與資料分析 |
| [04:16](index.html?film=Commands&t=04:16) | 選取與編輯 | [10:40](index.html?film=Commands&t=10:40) | 網頁、部署與遠端開發 |
| [05:20](index.html?film=Commands&t=05:20) | 文字轉換與程式碼提示 | [11:44](index.html?film=Commands&t=11:44) | 工作視窗與版面 |

七支影片都使用 MP4、H.264、30 fps 和 AAC 立體聲。音軌只有配樂，靜音也能看懂操作。SRT 字幕收錄畫面上的解說，方便翻譯或重新剪輯。導覽每 6 秒一段，速查每 8 秒一段，Reels 與動態消息每 4 秒一段，限時動態每 3 秒一段。

## 跟著影片動手做

在原始碼根目錄執行[練習腳本](../exe/agent_rehearsal.py)。請準備 Git、Python 和 pytest，為每個練習指定一個還不存在的資料夾。腳本只建立本機倉庫，執行測試和開啟編輯器的時機由你決定。

| 從哪裡開始 | 建立練習 | 跟著操作 |
| --- | --- | --- |
| 00:00 · 滿 50 元免運 | `python exe/agent_rehearsal.py ../shipping-practice --shipping` | [找回被略過的測試](Tour/JEditor-Native-zh-TW.md#動手試試免運案例) |
| 限時動態 · 兩次都全過 | `python exe/agent_rehearsal.py ../lost-test-practice --lost-test` | [找回被刪掉的測試](../docs/zh-TW/review-ai-changes.md#找回被刪掉的測試) |
| 05:36 · 退款幣別 | `python exe/agent_rehearsal.py ../refund-practice` | [比較三棵工作樹](Tour/JEditor-Native-zh-TW.md#動手試試退款案例) |

[下載 JEditor Native](https://github.com/lightweight-editor/JEditorNative/releases/latest) · [繁體中文使用指南](https://lightweight-editor.github.io/JEditorNative/zh-TW/)

## 更新文字

修改導覽表格、指令表或貼文後，在原始碼根目錄執行 `python exe/promo_catalog.py` 重建離線索引、三份導覽字幕與一份速查字幕。用 `python exe/promo_catalog.py --check` 檢查是否同步。三份短片字幕直接對應各自的畫面，剪輯後請按實際時間調整。
