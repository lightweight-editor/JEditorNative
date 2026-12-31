# JEditor Native · 指令速查

[播放繁中影片](JEditor-Native-Commands-zh-TW.mp4) · [字幕](JEditor-Native-Commands-zh-TW.srt) · [封面](JEditor-Native-Commands-zh-TW.jpg) · [離線查指令](../index.html?film=Commands) · [影片與貼文](../README.md)

想知道某個指令在哪裡，在這一頁按 Ctrl+F，輸入繁體中文、簡體中文、英文名稱或按鍵。把整個 Promo 資料夾存到電腦後，可用上方的「離線查指令」開啟速查影片，搜尋後直接跳到對應片段。

以 03:36 的數字書籤為例，先暫停影片，捲動影片下方的清單，比對設定和跳轉的按鍵。按「下一段」會停在下一個範例。若搜尋框還有文字，按「下個結果」就能跳到下一個符合的段落。

本片長 12 分 48 秒，共 12 章，每段 8 秒。用 Windows 開發版的預設按鍵示範，依工作情境整理 506 筆主視窗動作，另補上 16 組審查與開發板操作。同一功能在不同位置可能各有入口。書籤在影片中合併講解，表格逐一列出。

如果你安裝的版本還沒有 00:08 示範的 `Shift+H`，可以選取標有 ⚠ 的檔案，再點差異上方的提示，直接跳到那一行。

- 「›」表示選單層級。面板指令請先開啟對應視窗。專案名稱以「專案檔案樹」表示。
- 「—」表示該入口沒有列出按鍵。另行自訂的按鍵和外掛指令以自己的設定為準。
- 加號表示同時按下，逗號表示放開第一組鍵再按下一鍵。「／」或「 / 」列出不同按法，或依名稱順序對應兩個操作。
- 有些指令要先選取文字、啟動偵錯、開啟 Git 專案或連接服務才能使用。

## 00:00 · 指令、審查與代理

### 00:00 · 忘了快捷鍵？

按指令名稱找功能。連按兩下 Shift 也能找檔案、符號和代理，連按兩下 Ctrl 則能執行指令。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 尋找動作… | Ctrl+Shift+A | 導覽 | Find Action… | 查找操作… |
| 隨處搜尋 | 連按兩下 Shift | 導覽 | Search Everywhere | 随处搜索 |
| Run Anything… | 連按兩下 Ctrl | 執行 | Run Anything… | Run Anything… |
| 學習 IDE 功能 | — | 說明 | Learn IDE Features | 学习 IDE 功能 |

### 00:08 · 從提示開始審查

按 H 看下一則提示，Shift+H 看上一則。按 J 或 K 換檔，從該檔的提示開始。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 審查修改 | Ctrl+Alt+Shift+K | Git | Review Changes | 审查修改 |
| 下一則／上一則提示 | H / Shift+H | 審查修改 | Next / Previous hint | 下一条／上一条提示 |
| 下一檔／上一檔 | J / K | 審查修改 | Next / Previous file | 下一个／上一个文件 |
| 下一處／上一處修改 | N / P | 審查修改 | Next / Previous change | 下一处／上一处修改 |
| 摺疊未變更的行 | F | 審查修改 | Fold unchanged lines | 折叠未更改的行 |
| 只改空白的算看過 | W | 審查修改 | Count whitespace changes as seen | 只改空白的算已看过 |
| 重新整理審查 | G | 審查修改 | Refresh review | 刷新审查 |

### 00:16 · 把問題交回代理

按 C 在該行留下意見，按 T 貼進代理終端機。要自己接手，按 Enter 回到那一行。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 留言／複製待處理意見 | C / Shift+C | 審查修改 | Comment / Copy open comments | 留言／复制待处理意见 |
| 意見貼到代理終端機 | T | 審查修改 | Paste in agent terminal | 把意见粘贴到代理终端 |
| 標記這一處／整個檔案看過 | M / Shift+M | 審查修改 | Mark change / file as seen | 标记这处修改／整个文件已看过 |
| 還原這一處／撤銷還原 | R / U | 審查修改 | Revert change / Undo revert | 还原这处修改／撤销还原 |
| 在編輯器開啟 | Enter | 審查修改 | Open in editor | 在编辑器中打开 |
| 全部標記看完 | Shift+F | 審查修改 | Everything reviewed | 全部标记看完 |

### 00:24 · 哪個代理在等我？

先找出需要回覆的代理，對照分工計畫和交接檔，決定下一步由誰接手。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 代理 | — | 工具 › 代理與助理 | Agents | 代理 |
| 下一個在等你的代理 | Ctrl+Alt+Shift+A | 工具 › 代理與助理 | Next Agent That Needs You | 下一个在等你的代理 |
| 分工計畫… | — | 代理視窗 | Work plan… | 分工计划… |
| 交接檔案… | — | 代理視窗 | Transfer handoffs… | 交接文件… |
| 從這個清單移除 | Del | 代理視窗 | Remove from This List | 从此列表移除 |
| 交給代理 | — | 偵錯工具列 | Send to Agent | 发送给代理 |

### 00:32 · 指定專案權限

在 MCP 選單替目前專案設定權限。讓用戶端先閱讀，確認需要後再開放執行或修改。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 不可存取 | — | 工具 › MCP 伺服器 | No Access | 不可访问 |
| 讀取專案 | — | 工具 › MCP 伺服器 | Read the Project | 读取项目 |
| 讀取、執行測試與偵錯 | — | 工具 › MCP 伺服器 | Read, Run Tests and Debug | 读取、运行测试与调试 |
| 讀取、執行與修改檔案 | — | 工具 › MCP 伺服器 | Read, Run and Change Files | 读取、运行与修改文件 |

### 00:40 · 接上外部工具

複製 MCP 用戶端設定。要讓代理回報狀態，從對應的工具名稱取得 Hook 設定。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 複製用戶端設定 | — | 工具 › MCP 伺服器 | Copy Client Configuration | 复制客户端配置 |
| Claude Code | — | 工具 › MCP 伺服器 › 複製狀態 Hook | Claude Code | Claude Code |
| Codex | — | 工具 › MCP 伺服器 › 複製狀態 Hook | Codex | Codex |
| 透過 HTTP 提供服務 | — | 工具 › MCP 伺服器 | Serve over HTTP | 通过 HTTP 提供服务 |
| 複製 HTTP 用戶端設定 | — | 工具 › MCP 伺服器 | Copy HTTP Client Configuration | 复制 HTTP 客户端配置 |

### 00:48 · 一起看同一份檔案

用 Code With Me 邀請同一網路的夥伴。可以查看參與者，完成後結束工作階段。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 分享目前的檔案… | — | 工具 › Code With Me | Share Current File… | 共享当前文件… |
| 加入工作階段… | — | 工具 › Code With Me | Join Session… | 加入会话… |
| 複製邀請碼 | — | 工具 › Code With Me | Copy Invitation | 复制邀请码 |
| 參與者 | — | 工具 › Code With Me | Participants | 参与者 |
| 結束工作階段 | — | 工具 › Code With Me | End Session | 结束会话 |

### 00:56 · 選擇補完方式

選擇本機補完、自己設定的模型或 AI 助理。使用前確認程式碼會送到哪裡。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| AI 助理 | — | 工具 › 代理與助理 | AI Assistant | AI 助手 |
| 在本機補完這一行 | Ctrl+Alt+\ | 工具 › AI 補完 | Complete Line Locally | 在本地补全当前行 |
| 以本機模型補完這一行 | Ctrl+Alt+Shift+\ | 工具 › AI 補完 | Complete Line with Local Model | 用本地模型补全当前行 |
| 設定本機模型… | — | 工具 › AI 補完 | Configure Local Model… | 设置本地模型… |
| 以 AI 補完這一行 | Alt+Shift+\ | 工具 › AI 補完 | Complete Line with AI | 用 AI 补全这一行 |

## 01:04 · 專案、檔案與偏好

### 01:04 · 建立第一份檔案

先建專案，再新增程式或筆記本。想試一小段寫法，可以先放進草稿。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 新增檔案… | — | 檔案 › 新增 | New File… | 新建文件… |
| 新增 Jupyter 筆記本… | — | 檔案 › 新增 | New Jupyter Notebook… | 新建 Jupyter 笔记本… |
| 新增專案… | — | 檔案 › 新增 | New Project… | 新建项目… |
| 在此目錄中新增… | Ctrl+Alt+Ins | 檢視 | New in This Directory… | 在此目录中新建… |
| 新增草稿檔案… | Ctrl+Alt+Shift+Ins | 檔案 › 新增 | New Scratch File… | 新建草稿文件… |
| 草稿檔案… | — | 工具 | Scratch Files… | 草稿文件… |

### 01:12 · 開啟與切換專案

從資料夾開啟專案，或接續最近的工作。開了多個視窗時可直接切換。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 開啟檔案… | — | 檔案 | Open File… | 打开文件… |
| 開啟資料夾… | — | 檔案 | Open Folder… | 打开文件夹… |
| 最近的專案… | — | 檔案 | Recent Projects… | 最近的项目… |
| 關閉專案 | — | 檔案 | Close Project | 关闭项目 |
| 下一個專案視窗 | Ctrl+Alt+] | 檢視 › 視窗版面配置 | Next Project Window | 下一个项目窗口 |
| 上一個專案視窗 | Ctrl+Alt+[ | 檢視 › 視窗版面配置 | Previous Project Window | 上一个项目窗口 |

### 01:20 · 存檔與重新載入

先存好編輯中的內容。外部檔案有更新時，再選擇重新整理或從磁碟載入。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 儲存 | Ctrl+S | 檔案 | Save | 保存 |
| 全部儲存 | Ctrl+Shift+S | 檔案 | Save All | 全部保存 |
| 關閉分頁 | Ctrl+F4 | 檔案 | Close Tab | 关闭标签页 |
| 強制重新整理 | Ctrl+Shift+F5 | 檔案 › 重新載入 | Force Refresh | 强制刷新 |
| 全部從磁碟重新載入 | Ctrl+Alt+Y | 檔案 › 重新載入 | Reload All from Disk | 从磁盘全部重新加载 |
| 結束 | — | 檔案 | Exit | 退出 |

### 01:28 · 找出兩版的差異

對照檔案、資料夾或剪貼簿。想回到早一點的版本，打開本機歷程。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 比較檔案… | — | 檔案 › 比較 | Compare Files… | 比较文件… |
| 比較資料夾… | — | 檔案 › 比較 | Compare Folders… | 比较文件夹… |
| 與剪貼簿比較 | — | 檢視 › 使用中的編輯器 | Compare with Clipboard | 与剪贴板比较 |
| 顯示本機歷程記錄… | — | Git › 目前檔案 | Show Local History… | 显示本地历史记录… |
| 最近的變更 | Alt+Shift+C | 檢視 | Recent Changes | 最近的更改 |

### 01:36 · 帶走路徑和文字

可複製檔案路徑或參考。要拿回上一次複製的內容，從歷史記錄挑選再貼上。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 複製路徑/參考… | Ctrl+Alt+Shift+C | 編輯 › 複製路徑 | Copy Path/Reference… | 复制路径/引用… |
| 複製絕對路徑 | Ctrl+Shift+C | 編輯 › 複製路徑 | Copy Absolute Path | 复制绝对路径 |
| 從歷史記錄貼上… | Ctrl+Shift+V | 編輯 › 選擇性貼上 | Paste from History… | 从历史记录粘贴… |
| 以純文字貼上 | Ctrl+Alt+Shift+V | 編輯 › 選擇性貼上 | Paste as Plain Text | 粘贴为纯文本 |
| 復原 | Ctrl+Z | 編輯 | Undo | 撤消 |
| 重做 | Ctrl+Shift+Z / Ctrl+Y | 編輯 | Redo | 重做 |

### 01:44 · 確認 Python 環境

先查看專案結構與套件，再同步 Python 需求。語言服務卡住時可以單獨重啟。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 專案結構… | Ctrl+Alt+Shift+S | 檢視 | Project Structure… | 项目结构… |
| Python 套件 | — | 檢視 › 工具視窗 | Python Packages | Python 包 |
| 同步 Python 需求… | — | 工具 › Python | Sync Python Requirements… | 同步 Python 需求… |
| 顯示 Python 位元組碼 | — | 工具 › Python | Show Python Bytecode | 显示 Python 字节码 |
| 重新啟動語言伺服器 | — | 執行 | Restart Language Servers | 重启语言服务器 |
| 建置專案 | Ctrl+F9 | 程式碼 | Build Project | 构建项目 |

### 01:52 · 換一套編輯設定

在設定裡調整快捷鍵或外觀。換電腦時可將偏好匯出，再從檔案匯入。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 設定… | Ctrl+Alt+S | 檔案 | Settings… | 设置… |
| 匯出設定… | — | 檔案 › 管理 IDE 設定 | Export Settings… | 导出设置… |
| 匯入設定… | — | 檔案 › 管理 IDE 設定 | Import Settings… | 导入设置… |
| 快速切換配置… | Ctrl+&#96; | 檢視 › 外觀 | Quick Switch Scheme… | 快速切换方案… |

### 02:00 · 讓兩台電腦同步

先設定同步用的倉庫，分清推送與拉取的方向。需要時再開啟自動同步。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 設定倉庫… | — | 檔案 › 管理 IDE 設定 | Settings Repository… | 设置仓库… |
| 推送設定到倉庫 | — | 檔案 › 管理 IDE 設定 | Push Settings to Repository | 推送设置到仓库 |
| 從倉庫拉取設定 | — | 檔案 › 管理 IDE 設定 | Pull Settings from Repository | 从仓库拉取设置 |
| 自動同步設定 | — | 檔案 › 管理 IDE 設定 | Sync Settings Automatically | 自动同步设置 |

## 02:08 · 搜尋與追蹤使用處

### 02:08 · 從目前這一行找起

在檔案內尋找和取代。游標已停在目標單字上時，也能直接跳到下一個相符位置。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 尋找… | Ctrl+F | 編輯 › 尋找 | Find… | 查找… |
| 取代… | Ctrl+R | 編輯 › 尋找 | Replace… | 替换… |
| 尋找下一個 | F3 | 編輯 › 尋找 | Find Next | 查找下一个 |
| 尋找上一個 | Shift+F3 | 編輯 › 尋找 | Find Previous | 查找上一个 |
| 游標處單字的下一個相符項目 | Ctrl+F3 | 編輯 › 尋找 | Next Occurrence of the Word at Caret | 插入符处单词的下一个匹配项 |
| 游標處單字的上一個相符項目 | Ctrl+Shift+F3 | 編輯 › 尋找 | Previous Occurrence of the Word at Caret | 插入符处单词的上一个匹配项 |

### 02:16 · 一次找遍整個專案

用文字找名稱，用結構化搜尋找相同的程式寫法。批次取代前先核對範圍。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 在檔案中尋找… | Ctrl+Shift+F | 編輯 › 尋找 | Find in Files… | 在文件中查找… |
| 在檔案中取代… | Ctrl+Shift+R | 編輯 › 尋找 | Replace in Files… | 在文件中替换… |
| 結構化搜尋… | — | 編輯 › 尋找 | Search Structurally… | 结构化搜索… |
| 結構化取代… | — | 編輯 › 尋找 | Replace Structurally… | 结构化替换… |
| 在專案中搜尋文字… | Ctrl+Alt+Shift+E | 檢視 | Search Text in Project… | 在项目中搜索文本… |
| 尋找 | Alt+3 | 檢視 › 工具視窗 | Find | 查找 |

### 02:24 · 只記得部分名稱

知道檔名就前往檔案，記得類別或符號也可以直接查。知道行號時按 Ctrl+G。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 前往檔案… | Ctrl+Shift+N | 導覽 | Go to File… | 转到文件… |
| 前往行… | Ctrl+G | 導覽 | Go to Line… | 转到行… |
| 檔案結構… | Ctrl+F12 | 導覽 | File Structure… | 文件结构… |
| 最近的檔案… | Ctrl+E | 導覽 | Recent Files… | 最近的文件… |
| 前往類別… | Ctrl+N | 導覽 | Go to Class… | 转到类… |
| 前往符號… | Ctrl+Alt+Shift+N | 導覽 | Go to Symbol… | 转到符号… |

### 02:32 · 沿原路回去

返回與前進會沿著導覽路徑移動。要回到真正改過的地方，選上次編輯位置。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 返回 | Ctrl+Alt+Left | 導覽 | Back | 后退 |
| 前進 | Ctrl+Alt+Right | 導覽 | Forward | 前进 |
| 選取於… | Alt+F1 | 導覽 | Select In… | 选择位置… |
| 上次編輯位置 | Ctrl+Shift+Backspace | 導覽 | Last Edit Location | 上一个编辑位置 |
| 最近的位置… | Ctrl+Shift+E | 導覽 | Recent Locations… | 最近的位置… |
| 檔案路徑… | Ctrl+Alt+F12 | 導覽 › 前往 | File Path… | 文件路径… |

### 02:40 · 找到真正的實作

從呼叫處去宣告，再看實作、型別或父類別方法。也可以直接尋找對應測試。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 前往宣告 | Ctrl+B | 導覽 › 前往 | Go to Declaration | 转到声明 |
| 前往實作 | Ctrl+Alt+B | 導覽 › 前往 | Go to Implementation(s) | 转到实现 |
| 前往型別宣告 | Ctrl+Shift+B | 導覽 › 前往 | Go to Type Declaration | 转到类型声明 |
| 前往父類別方法 | Ctrl+U | 導覽 › 前往 | Go to Super Method | 转到超方法 |
| 相關符號… | Ctrl+Alt+Home | 導覽 › 前往 | Related Symbol... | 相关符号… |
| 前往測試 | Ctrl+Shift+T | 導覽 › 前往 | Go to Test | 转到测试 |
| 切換標頭與原始檔 | F10 | 導覽 › 前往 | Switch Header/Source | 切换头文件与源文件 |

### 02:48 · 改動會影響誰？

先看使用處，再決定是否展開整個搜尋結果。只改目前檔案時，可直接標示檔內的引用。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 尋找使用處 | Alt+F7 | 導覽 › 使用處 | Find Usages | 查找用法 |
| 尋找使用處設定… | Ctrl+Alt+Shift+F7 | 導覽 › 使用處 | Find Usages Settings… | 查找用法设置… |
| 顯示使用處… | Ctrl+Alt+F7 | 導覽 › 使用處 | Show Usages… | 显示用法… |
| 在檔案中尋找使用處 | Ctrl+F7 | 導覽 › 使用處 | Find Usages in File | 在文件中查找用法 |
| 醒目提示檔案中的使用處 | Ctrl+Shift+F7 | 導覽 › 使用處 | Highlight Usages in File | 在文件中突出显示用法 |
| 使用處 | — | 檢視 › 工具視窗 | Usages | 用法 |

### 02:56 · 只看寫入的地方

在使用處面板切換匯入、讀取和寫入結果。暫時排除的項目可以重新加入。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 匯入 | Ctrl+I | 使用處視窗 | Imports | 导入 |
| 讀取 | Ctrl+R | 使用處視窗 | Read access | 读取 |
| 寫入 | Ctrl+W | 使用處視窗 | Write access | 写入 |
| 排除選取的使用處 | Del | 使用處視窗 | Exclude selected usages | 排除选中的用法 |
| 包含選取的使用處 | Ins | 使用處視窗 | Include selected usages | 包含选中的用法 |

### 03:04 · 理清一長串結果

依目錄、檔案、模組或使用類型整理結果。想少看一層樹狀清單，就把模組攤平。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 目錄結構 | Ctrl+Alt+D | 使用處視窗 | Directory structure | 目录结构 |
| 檔案結構 | Ctrl+Alt+F | 使用處視窗 | File structure | 文件结构 |
| 模組 | Ctrl+Alt+M | 使用處視窗 | Module | 模块 |
| 平鋪模組 | Ctrl+Alt+O | 使用處視窗 | Flatten modules | 平铺模块 |
| 使用類型 | Ctrl+Alt+T | 使用處視窗 | Usage type | 用法类型 |

## 03:12 · 結構、書籤與分頁

### 03:12 · 畫出呼叫關係

呼叫階層能找出上下游。類別圖和型別階層則適合查看繼承關係。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 呼叫階層 | Ctrl+Alt+H | 導覽 › 階層 | Call Hierarchy | 调用层次结构 |
| 型別階層 | Ctrl+H | 導覽 › 階層 | Type Hierarchy | 类型层次结构 |
| 方法階層 | Ctrl+Shift+H | 導覽 › 階層 | Method Hierarchy | 方法层次结构 |
| 階層 | — | 檢視 › 工具視窗 | Hierarchy | 层次结构 |
| 結構 | Alt+7 | 檢視 › 工具視窗 | Structure | 结构 |
| 顯示類別圖 | Ctrl+Alt+Shift+U | 工具 | Show Diagram | 显示类图 |

### 03:20 · 下一個錯誤在哪？

依序查看方法、標出的錯誤或搜尋結果。選中要查的項目後，直接回到原始碼。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 下一個方法 | Alt+Down | 導覽 › 在此檔案中 | Next Method | 下一个方法 |
| 上一個方法 | Alt+Up | 導覽 › 在此檔案中 | Previous Method | 上一个方法 |
| 下一個醒目提示的錯誤 | F2 | 導覽 › 在此檔案中 | Next Highlighted Error | 下一个突出显示的错误 |
| 上一個醒目提示的錯誤 | Shift+F2 | 導覽 › 在此檔案中 | Previous Highlighted Error | 上一个突出显示的错误 |
| 結果中的下一個出現處 | Ctrl+Alt+Down | 導覽 › 使用處 | Next Occurrence in Results | 结果中的下一个匹配项 |
| 結果中的上一個出現處 | Ctrl+Alt+Up | 導覽 › 使用處 | Previous Occurrence in Results | 结果中的上一个匹配项 |
| 跳至原始碼 | F4 | 檢視 | Jump to Source | 跳转到源 |

### 03:28 · 留下回程記號

要離開一段重要的程式碼，先把該行加進書籤。常用位置還能指定助憶鍵。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 切換書籤 | F11 | 導覽 › 書籤 | Toggle Bookmark | 切换书签 |
| 顯示書籤… | Shift+F11 | 導覽 › 書籤 | Show Bookmarks… | 显示书签… |
| 下一個書籤 | — | 導覽 › 書籤 | Next Bookmark | 下一个书签 |
| 上一個書籤 | — | 導覽 › 書籤 | Previous Bookmark | 上一个书签 |
| 切換助憶鍵書籤… | Ctrl+F11 | 導覽 › 書籤 | Toggle Bookmark with Mnemonic… | 使用助记符切换书签… |
| 前往助憶鍵… | Ctrl+Shift+F11 | 導覽 › 書籤 | Go to Mnemonic… | 转到助记符… |
| 書籤 | Alt+2 | 檢視 › 工具視窗 | Bookmarks | 书签 |

### 03:36 · 用數字回到原位

按 Ctrl+Shift+1 設定或取消 1 號書籤，按 Ctrl+1 跳回去。數字 0 到 9 都能使用。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 切換書籤 0 | Ctrl+Shift+0 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 0 | 书签 0 |
| 切換書籤 1 | Ctrl+Shift+1 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 1 | 书签 1 |
| 切換書籤 2 | Ctrl+Shift+2 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 2 | 书签 2 |
| 切換書籤 3 | Ctrl+Shift+3 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 3 | 书签 3 |
| 切換書籤 4 | Ctrl+Shift+4 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 4 | 书签 4 |
| 切換書籤 5 | Ctrl+Shift+5 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 5 | 书签 5 |
| 切換書籤 6 | Ctrl+Shift+6 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 6 | 书签 6 |
| 切換書籤 7 | Ctrl+Shift+7 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 7 | 书签 7 |
| 切換書籤 8 | Ctrl+Shift+8 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 8 | 书签 8 |
| 切換書籤 9 | Ctrl+Shift+9 | 導覽 › 書籤 › 切換編號書籤 | Bookmark 9 | 书签 9 |
| 前往書籤 0 | Ctrl+0 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 0 | 书签 0 |
| 前往書籤 1 | Ctrl+1 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 1 | 书签 1 |
| 前往書籤 2 | Ctrl+2 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 2 | 书签 2 |
| 前往書籤 3 | Ctrl+3 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 3 | 书签 3 |
| 前往書籤 4 | Ctrl+4 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 4 | 书签 4 |
| 前往書籤 5 | Ctrl+5 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 5 | 书签 5 |
| 前往書籤 6 | Ctrl+6 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 6 | 书签 6 |
| 前往書籤 7 | Ctrl+7 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 7 | 书签 7 |
| 前往書籤 8 | Ctrl+8 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 8 | 书签 8 |
| 前往書籤 9 | Ctrl+9 | 導覽 › 書籤 › 前往編號書籤 | Bookmark 9 | 书签 9 |

### 03:44 · 切到另一個分頁

按順序切換相鄰分頁，或叫出切換器，從最近檔案與工具視窗挑一個。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 下一個分頁 | Alt+Right | 導覽 › 分頁 | Next Tab | 下一个标签页 |
| 上一個分頁 | Alt+Left | 導覽 › 分頁 | Previous Tab | 上一个标签页 |
| 切換器 | Ctrl+Tab | 導覽 › 分頁 | Switcher | 切换器 |
| 切換器 (反向) | Ctrl+Shift+Backtab | 導覽 › 分頁 | Switcher Backward | 切换器（向后） |
| 顯示分頁清單… | — | 導覽 › 分頁 | Show List of Tabs… | 显示标签页列表… |
| 下一個編輯器分頁 | Alt+Shift+Right | 導覽 › 分頁 | Next Editor Tab | 下一个编辑器标签页 |
| 上一個編輯器分頁 | Alt+Shift+Left | 導覽 › 分頁 | Previous Editor Tab | 上一个编辑器标签页 |

### 03:52 · 把測試檔留下來

先釘選常用的分頁，再關閉其餘分頁。誤關檔案時可以重新開啟。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 關閉使用中的分頁 | Ctrl+Shift+F4 | 檢視 › 使用中的編輯器 | Close Active Tab | 关闭活动标签页 |
| 釘選目前分頁 | — | 檢視 › 編輯器分頁 | Pin Active Tab | 固定当前标签页 |
| 關閉其他分頁 | — | 檢視 › 編輯器分頁 | Close Other Tabs | 关闭其他标签页 |
| 關閉釘選以外的分頁 | — | 檢視 › 編輯器分頁 | Close All but Pinned | 关闭固定以外的标签页 |
| 重新開啟關閉的分頁 | — | 檢視 › 編輯器分頁 | Reopen Closed Tab | 重新打开关闭的标签页 |

### 04:00 · 讓測試和程式並排

向右或向下分割。把目前分頁移到另一側，也能在獨立視窗開啟。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 向右分割 | — | 檢視 › 編輯器分頁 | Split Right | 向右拆分 |
| 向下分割 | — | 檢視 › 編輯器分頁 | Split Down | 向下拆分 |
| 取消分割 | — | 檢視 › 編輯器分頁 | Unsplit | 取消拆分 |
| 全部取消分割 | — | 檢視 › 編輯器分頁 | Unsplit All | 全部取消拆分 |
| 移至另一側群組 | — | 檢視 › 編輯器分頁 | Move to Opposite Group | 移到相反组 |
| 在新視窗中開啟 | Shift+F4 | 檢視 › 編輯器分頁 | Open in New Window | 在新窗口中打开 |

### 04:08 · 讓程式碼占滿畫面

隱藏面板，或把要看的工具視窗放大。找不到原來的位置時，還原預設版面。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 隱藏工具面板 | Shift+Esc | 檢視 › 視窗版面配置 | Hide Tool Panel | 隐藏工具面板 |
| 隱藏所有工具視窗 | Ctrl+Shift+F12 | 檢視 › 視窗版面配置 | Hide All Tool Windows | 隐藏所有工具窗口 |
| 在編輯器分頁中開啟 | Alt+Shift+Enter | 檢視 › 視窗版面配置 | Open as Editor Tab | 在编辑器选项卡中打开 |
| 快速動作… | Ctrl+Alt+Enter | 檢視 | Quick Actions… | 快速操作… |
| 跳至上一個工具視窗 | F12 | 檢視 › 視窗版面配置 | Jump to Last Tool Window | 跳转到上一个工具窗口 |
| 最大化工具視窗 | Ctrl+Shift+' | 檢視 › 視窗版面配置 | Maximize Tool Window | 最大化工具窗口 |
| 還原預設版面配置 | Shift+F12 | 檢視 › 視窗版面配置 | Restore Default Layout | 恢复默认布局 |

## 04:16 · 選取與編輯

### 04:16 · 從一行開始改

切換行註解、複製或刪除整行。游標還在行中間，也能在上方或下方直接開新行。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 以行註解加上註解 | Ctrl+/ | 程式碼 › 註解 | Comment with Line Comment | 使用行注释进行注释 |
| 以區塊註解加上註解 | Ctrl+Shift+/ / Ctrl+Shift+? | 程式碼 › 註解 | Comment with Block Comment | 使用块注释进行注释 |
| 重複行或選取範圍 | Ctrl+D | 編輯 › 行 | Duplicate Line or Selection | 复制行或所选内容 |
| 刪除行 | — | 編輯 › 行 | Delete Line | 删除行 |
| 開始新行 | Shift+Enter | 編輯 › 行 | Start New Line | 开始新行 |
| 在目前行之前開始新行 | Ctrl+Alt+Enter | 編輯 › 行 | Start New Line Before Current | 在当前行之前开始新行 |

### 04:24 · 同時改好幾處

逐一加入相同文字，選多了就退回一個。也能在整塊欄位或多行末尾一起編輯。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 將下一個相符項目加入選取 | Alt+J | 編輯 › 游標與選取範圍 | Add Selection for Next Occurrence | 为下一个匹配项添加选择 |
| 取消選取相符項目 | Alt+Shift+J | 編輯 › 游標與選取範圍 | Unselect Occurrence | 取消选择匹配项 |
| 選取所有相符項目 | Ctrl+Alt+Shift+J | 編輯 › 游標與選取範圍 | Select All Occurrences | 选择所有匹配项 |
| 擴大選取範圍 | Ctrl+W | 編輯 › 游標與選取範圍 | Extend Selection | 扩展选择 |
| 縮小選取範圍 | Ctrl+Shift+W | 編輯 › 游標與選取範圍 | Shrink Selection | 缩小选择 |
| 在選取行的結尾加入游標 | Alt+Shift+G | 編輯 › 游標與選取範圍 | Add Carets to Ends of Selected Lines | 在所选行的末尾添加插入符 |
| 欄選取模式 | Alt+Shift+Ins | 編輯 › 游標與選取範圍 | Column Selection Mode | 列选择模式 |

### 04:32 · 調換程式的順序

調整文字可以移動整行。要調換敘述或引數的位置，使用陳述式與元素的移動指令。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 上移行 | Alt+Shift+Up | 編輯 › 行 | Move Line Up | 上移行 |
| 下移行 | Alt+Shift+Down | 編輯 › 行 | Move Line Down | 下移行 |
| 上移陳述式 | Ctrl+Shift+Up | 程式碼 › 移動 | Move Statement Up | 上移语句 |
| 下移陳述式 | Ctrl+Shift+Down | 程式碼 › 移動 | Move Statement Down | 下移语句 |
| 將元素左移 | Ctrl+Alt+Shift+Left | 程式碼 › 移動 | Move Element Left | 左移元素 |
| 將元素右移 | Ctrl+Alt+Shift+Right | 程式碼 › 移動 | Move Element Right | 右移元素 |

### 04:40 · 一次選取整個區塊

利用成對括號和區塊邊界移動游標。需要一起帶走內容時，改用選取指令。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 將游標移至對應的括號 | Ctrl+Shift+M | 編輯 › 游標與選取範圍 | Move Caret to Matching Brace | 将插入符移到匹配的括号 |
| 將游標移至程式碼區塊開頭 | Ctrl+[ | 編輯 › 游標與選取範圍 | Move Caret to Code Block Start | 将插入符移到代码块开头 |
| 將游標移至程式碼區塊結尾 | Ctrl+] | 編輯 › 游標與選取範圍 | Move Caret to Code Block End | 将插入符移到代码块结尾 |
| 選取至程式碼區塊開頭 | Ctrl+Shift+[ / Ctrl+Shift+{ | 編輯 › 游標與選取範圍 | Code Block Start with Selection | 选择到代码块开头 |
| 選取至程式碼區塊結尾 | Ctrl+Shift+] / Ctrl+Shift+} | 編輯 › 游標與選取範圍 | Code Block End with Selection | 选择到代码块结尾 |

### 04:48 · 調整換行與游標

從游標處拆開一行，也可合回去。只想調整閱讀位置時，讓目前行捲到畫面中央。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 捲動至中央 | Ctrl+M | 編輯 › 游標與選取範圍 | Scroll to Center | 滚动到中间 |
| 向上 / 向下捲動 | Ctrl+Up / Ctrl+Down | 編輯 › 游標與選取範圍 | Scroll Up / Down | 向上/向下滚动 |
| 切換插入/覆寫 | Insert | 編輯 › 游標與選取範圍 | Toggle Insert/Overwrite | 切换插入/改写 |
| 分割行 | Ctrl+Enter | 編輯 › 游標與選取範圍 | Split Line | 拆分行 |
| 跳出右括號/引號 | Tab | 編輯 › 游標與選取範圍 | Jump Outside Closing Bracket/Quote | 跳到右括号/引号之外 |
| 合併行 | Ctrl+Shift+J | 編輯 › 文字 | Join Lines | 合并行 |

### 04:56 · 把常用寫法存起來

用即時範本補出整段程式碼，或把選取的內容包進新結構。也能輪流試用附近的單字。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 插入即時範本… | Ctrl+J | 程式碼 › 程式碼補全 | Insert Live Template… | 插入实时模板… |
| 用即時範本包圍… | Ctrl+Alt+J | 程式碼 › 程式碼補全 | Surround with Live Template… | 使用实时模板环绕… |
| 循環展開單字 | Alt+/ | 編輯 › 文字 | Cyclic Expand Word | 循环展开单词 |
| 循環展開單字 (反向) | Alt+Shift+/ / Alt+Shift+? | 編輯 › 文字 | Cyclic Expand Word (Backward) | 循环展开单词（向后） |
| 環繞… | Ctrl+Alt+T | 程式碼 | Surround With… | 包围… |
| 解除包裝/移除… | Ctrl+Shift+Del | 程式碼 | Unwrap/Remove… | 解包/移除… |

### 05:04 · 統一命名風格

選取名稱後切換命名風格。需要連使用處一起更新時，改用重構裡的重新命名。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 切換大小寫 | Ctrl+Shift+U | 編輯 › 文字 | Toggle Case | 切换大小写 |
| snake_case | — | 編輯 › 文字 › 命名風格 | snake_case | snake_case |
| camelCase | — | 編輯 › 文字 › 命名風格 | camelCase | camelCase |
| PascalCase | — | 編輯 › 文字 › 命名風格 | PascalCase | PascalCase |
| kebab-case | — | 編輯 › 文字 › 命名風格 | kebab-case | kebab-case |
| UPPER_SNAKE_CASE | — | 編輯 › 文字 › 命名風格 | UPPER_SNAKE_CASE | UPPER_SNAKE_CASE |

### 05:12 · 把重複操作錄下來

先錄下操作，在下一筆資料重播。大量整理文字時，可用統計資訊確認選取範圍。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 開始錄製巨集 | — | 編輯 › 巨集 | Start Macro Recording | 开始录制宏 |
| 播放上一個巨集 | — | 編輯 › 巨集 | Play Back Last Macro | 回放上一个宏 |
| 統計資訊… | — | 編輯 › 文字 | Statistics… | 统计… |

## 05:20 · 文字轉換與程式碼提示

### 05:20 · 整理多行資料

自然排序會把編號 2 放在 10 前面。整理完再移除重複行、空白行或行尾空白。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 排序行 | — | 編輯 › 文字 | Sort Lines | 排序行 |
| 自然排序行 | — | 編輯 › 文字 | Sort Lines Naturally | 自然排序行 |
| 反轉行順序 | — | 編輯 › 文字 | Reverse Lines | 反转行 |
| 移除重複行 | — | 編輯 › 文字 | Remove Duplicate Lines | 移除重复行 |
| 移除空白行 | — | 編輯 › 文字 | Remove Blank Lines | 移除空行 |
| 移除行尾空白 | — | 編輯 › 文字 | Trim Trailing Whitespace | 去除尾随空格 |

### 05:28 · 統一縮排與欄位

依專案慣例轉換縮排。需要把文字排成欄位時，指定用來對齊的分隔符號。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 縮排轉為空格 | — | 編輯 › 文字 | Indentation to Spaces | 缩进转为空格 |
| 縮排轉為 Tab | — | 編輯 › 文字 | Indentation to Tabs | 缩进转为制表符 |
| 依分隔符號對齊… | — | 編輯 › 文字 | Align by Delimiter… | 按分隔符对齐… |
| 將縮排轉換為空格 | — | 縮排選單 | Convert Indentation to Spaces | 将缩进转换为空格 |
| 自動縮排行 | Ctrl+Alt+I | 程式碼 | Auto-Indent Lines | 自动缩进行 |

### 05:36 · 轉換資料格式

網址參數可用 URL 編碼。遇到以 Base64 表示的內容，可以在編輯器裡解碼查看。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| Base64 編碼 | — | 編輯 › 文字 › 編碼 / 解碼 | Base64 Encode | Base64 编码 |
| Base64 解碼 | — | 編輯 › 文字 › 編碼 / 解碼 | Base64 Decode | Base64 解码 |
| URL 編碼 | — | 編輯 › 文字 › 編碼 / 解碼 | URL Encode | URL 编码 |
| URL 解碼 | — | 編輯 › 文字 › 編碼 / 解碼 | URL Decode | URL 解码 |

### 05:44 · 在不同格式間搬字串

把文字放進 HTML 或 JSON 之前，先做相應的跳脫。需要閱讀原文時再反向轉換。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| HTML 跳脫 | — | 編輯 › 文字 › 編碼 / 解碼 | HTML Escape | HTML 转义 |
| HTML 反跳脫 | — | 編輯 › 文字 › 編碼 / 解碼 | HTML Unescape | HTML 反转义 |
| JSON 字串跳脫 | — | 編輯 › 文字 › 編碼 / 解碼 | JSON String Escape | JSON 字符串转义 |
| JSON 字串反跳脫 | — | 編輯 › 文字 › 編碼 / 解碼 | JSON String Unescape | JSON 字符串反转义 |

### 05:52 · 換個進位看數字

選取數字後，切換十六進位、十進位或二進位。測試邊界時可以直接加一或減一。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 轉為十六進位 | — | 編輯 › 文字 › 進位制 | To Hexadecimal | 转为十六进制 |
| 轉為十進位 | — | 編輯 › 文字 › 進位制 | To Decimal | 转为十进制 |
| 轉為二進位 | — | 編輯 › 文字 › 進位制 | To Binary | 转为二进制 |
| 數字加一 | — | 編輯 › 文字 | Increment Number | 递增数字 |
| 數字減一 | — | 編輯 › 文字 | Decrement Number | 递减数字 |

### 06:00 · 找出適用的補全

開啟候選清單，看參數資訊或按型別挑選。想研究排序時，可以把候選權重寫進記錄。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 基本補全 | Ctrl+Space | 程式碼 › 程式碼補全 | Basic Completion | 基本补全 |
| 第二次基本補全 | Ctrl+Alt+Space | 程式碼 › 程式碼補全 | Second Basic Completion | 第二次基本补全 |
| 型別比對補全 | Ctrl+Shift+Space | 程式碼 › 程式碼補全 | Type-Matching Completion | 类型匹配补全 |
| 將補全候選項目的權重寫入記錄 | Ctrl+Alt+Shift+W | 檢視 › 開發者 | Dump Lookup Element Weights to Log | 将补全候选项的权重写入日志 |
| 完成目前陳述式 | Ctrl+Shift+Enter | 程式碼 | Complete Current Statement | 补全当前语句 |
| 參數資訊 | Ctrl+P | 程式碼 | Parameter Info | 参数信息 |

### 06:08 · 游標下的程式是什麼？

不離開目前檔案，查看型別、定義、文件和錯誤說明。需要時再開啟外部文件。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 快速文件 | Ctrl+Q | 程式碼 | Quick Documentation | 快速文档 |
| 型別資訊 | Ctrl+Shift+P | 程式碼 › 程式碼資訊 | Type Info | 类型信息 |
| 快速定義 | Ctrl+Shift+I | 程式碼 › 程式碼資訊 | Quick Definition | 快速定义 |
| 內容資訊 | Alt+Q | 程式碼 › 程式碼資訊 | Context Info | 上下文信息 |
| 錯誤描述 | Ctrl+F1 | 程式碼 › 分析程式碼 | Error Description | 错误描述 |
| 外部文件 | Shift+F1 | 檢視 | External Documentation | 外部文档 |

### 06:16 · 提交前整理程式

先檢查程式碼並逐項看修正建議。完成後整理匯入與格式，再核對實際差異。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 重新格式化程式碼 | Ctrl+Alt+L | 程式碼 | Reformat Code | 重新格式化代码 |
| 顯示意圖動作 | Alt+Enter | 程式碼 | Show Intention Actions | 显示意图操作 |
| 最佳化匯入 | Ctrl+Alt+O | 程式碼 | Optimize Imports | 优化导入 |
| 重新格式化檔案… | Ctrl+Alt+Shift+L | 程式碼 | Reformat File… | 重新格式化文件… |
| 檢查程式碼… | Alt+Shift+I | 程式碼 › 分析程式碼 | Inspect Code… | 检查代码… |
| 執行指定檢查… | Ctrl+Alt+Shift+I | 程式碼 › 分析程式碼 | Run Inspection… | 运行指定检查… |
| 設定目前檔案分析… | Ctrl+Alt+Shift+H | 程式碼 › 分析程式碼 | Configure Current File Analysis… | 配置当前文件分析… |

## 06:24 · 摺疊、產生與重構

### 06:24 · 先看檔案骨架

摺疊函式先看整體結構，找到要查的部分再展開。常一起閱讀的內容也能設成自訂區段。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 自訂摺疊區段… | Ctrl+Alt+. | 導覽 › 在此檔案中 | Custom Folding Region… | 自定义折叠区域… |
| 展開 | Ctrl+= / Ctrl+Num++ | 程式碼 › 摺疊 | Expand | 展开 |
| 摺疊 | Ctrl+- / Ctrl+Num+- | 程式碼 › 摺疊 | Collapse | 折叠 |
| 全部展開 | Ctrl+Shift++ / Ctrl+Shift+Num++ | 程式碼 › 摺疊 | Expand All | 全部展开 |
| 全部摺疊 | Ctrl+Shift+- / Ctrl+Shift+Num+- | 程式碼 › 摺疊 | Collapse All | 全部折叠 |

### 06:32 · 只展開眼前的邏輯

摺疊選取範圍或游標所在區塊。想連裡面的結構一起處理，使用遞迴展開或摺疊。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 摺疊選取範圍 | Ctrl+. | 程式碼 › 摺疊 › 其他摺疊功能 | Fold Selection | 折叠所选内容 |
| 摺疊程式碼區塊 | Ctrl+Shift+. / Ctrl+Shift+&gt; | 程式碼 › 摺疊 › 其他摺疊功能 | Fold Code Block | 折叠代码块 |
| 遞迴展開 | Ctrl+Alt+= | 程式碼 › 摺疊 › 其他摺疊功能 | Expand Recursively | 递归展开 |
| 遞迴摺疊 | Ctrl+Alt+- | 程式碼 › 摺疊 › 其他摺疊功能 | Collapse Recursively | 递归折叠 |

### 06:40 · 指定展開的深度

只想多看一層時，先按 Ctrl 和星號，再按數字。從第 1 層到第 5 層都能選。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 展開至第 1 層 | Ctrl+*, 1 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand to Level 1 | 展开到第 1 级 |
| 展開至第 2 層 | Ctrl+*, 2 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand to Level 2 | 展开到第 2 级 |
| 展開至第 3 層 | Ctrl+*, 3 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand to Level 3 | 展开到第 3 级 |
| 展開至第 4 層 | Ctrl+*, 4 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand to Level 4 | 展开到第 4 级 |
| 展開至第 5 層 | Ctrl+*, 5 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand to Level 5 | 展开到第 5 级 |

### 06:48 · 讓整份檔案同樣清楚

把相同深度套用到整份檔案。快捷鍵中的逗號表示先放開前一組按鍵，再按數字。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 全部展開至第 1 層 | Ctrl+Shift+*, 1 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand All to Level 1 | 全部展开到第 1 级 |
| 全部展開至第 2 層 | Ctrl+Shift+*, 2 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand All to Level 2 | 全部展开到第 2 级 |
| 全部展開至第 3 層 | Ctrl+Shift+*, 3 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand All to Level 3 | 全部展开到第 3 级 |
| 全部展開至第 4 層 | Ctrl+Shift+*, 4 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand All to Level 4 | 全部展开到第 4 级 |
| 全部展開至第 5 層 | Ctrl+Shift+*, 5 | 程式碼 › 摺疊 › 其他摺疊功能 | Expand All to Level 5 | 全部展开到第 5 级 |

### 06:56 · 調整父子類別

先看哪些方法需要覆寫或實作。需要共用的成員可往上移，專用的則往下移。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 產生… | Alt+Ins | 程式碼 › 產生 | Generate… | 生成… |
| 覆寫方法… | Ctrl+O | 程式碼 › 產生 | Override Methods… | 重写方法… |
| 實作方法… | Ctrl+I | 程式碼 › 產生 | Implement Methods… | 实现方法… |
| 將成員上移至父類別… | — | 重構 | Pull Members Up… | 将成员上移至父类… |
| 將成員下移至子類別… | — | 重構 | Push Members Down… | 将成员下移至子类… |

### 07:04 · 改名以前先看影響

重新命名或調整參數時，先確認使用處。需要更改型別時，另外查看型別遷移的預覽。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 重新命名… | Shift+F6 | 重構 | Rename… | 重命名… |
| 變更簽章… | Ctrl+F6 | 重構 | Change Signature… | 更改签名… |
| 型別遷移… | Ctrl+Shift+F6 | 重構 | Type Migration… | 类型迁移… |
| 就地重構選項… | Alt+Shift+O | 重構 | In-place Refactoring Options… | 就地重构选项… |

### 07:12 · 從長函式拆出責任

把運費計算擷取成方法，再決定要放在哪裡。移除舊程式前，先檢查使用處。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 移動… | F6 | 重構 | Move… | 移动… |
| 將方法轉成函式… | — | 重構 | Make Function from Method… | 将方法转换为函数… |
| 安全刪除… | Alt+Del | 重構 | Safe Delete… | 安全删除… |
| 擷取方法… | Ctrl+Alt+M | 重構 | Extract Method… | 提取方法… |

### 07:20 · 替數值取一個名字

把反覆出現的值引入為常數，也能擷取變數、欄位或參數。多餘的間接引用則可內嵌。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 引入變數… | Ctrl+Alt+V | 重構 | Introduce Variable… | 引入变量… |
| 引入常數… | Ctrl+Alt+C | 重構 | Introduce Constant… | 引入常量… |
| 引入欄位… | Ctrl+Alt+F | 重構 | Introduce Field… | 引入字段… |
| 引入參數… | Ctrl+Alt+P | 重構 | Introduce Parameter… | 引入形参… |
| 內嵌… | Ctrl+Alt+N | 重構 | Inline… | 内联… |

## 07:28 · 執行、偵錯與測試

### 07:28 · 選對執行目標

只想試這支檔案就執行目前檔案。需要固定參數或工作目錄，先編輯組態再執行。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 執行選取的組態 | Shift+F10 | 執行 | Run Selected Configuration | 运行所选配置 |
| 偵錯選取的組態 | Shift+F9 | 執行 | Debug Selected Configuration | 调试所选配置 |
| 執行目前檔案 | Ctrl+Shift+F10 | 執行 | Run Current File | 运行当前文件 |
| 偵錯目前檔案 | Ctrl+Shift+F9 | 執行 | Debug Current File | 调试当前文件 |
| 執行… | Alt+Shift+F10 | 執行 | Run… | 运行… |
| 編輯組態… | — | 執行 | Edit Configurations… | 编辑配置… |
| 偵錯… | Alt+Shift+F9 | 執行 | Debug… | 调试… |

### 07:36 · 重跑前先確認目標

在工具列選好組態再啟動。處理多個背景工作時，先確認要停止的是哪一個。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 停止 | Ctrl+F2 | 執行 | Stop | 停止 |
| 重新執行 | Ctrl+F5 | 執行 | Rerun | 重新运行 |
| 停止背景處理程序… | Ctrl+Shift+F2 | 執行 | Stop Background Processes… | 停止后台进程… |
| 執行工具列 | — | 工具列選單 | Run toolbar | 运行工具栏 |
| 執行 | — | 主工具列 | Run | 运行 |
| 偵錯 | — | 主工具列 | Debug | 调试 |
| 以涵蓋範圍執行 | — | 主工具列 | Run with Coverage | 使用覆盖率运行 |
| 停止 | — | 主工具列 | Stop | 停止 |
| 隨處搜尋 | — | 主工具列 | Search Everywhere | 随处搜索 |
| 停止 | — | 偵錯工具列 | Stop | 停止 |

### 07:44 · 只停在有用的地方

設定一般或暫時中斷點。要追查例外，可以選擇在引發時或未被攔截時停下來。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 切換行中斷點 | Ctrl+F8 | 執行 › 中斷點 | Toggle Line Breakpoint | 切换行断点 |
| 略過中斷點 | — | 執行 › 中斷點 | Mute Breakpoints | 将断点设为静音 |
| 引發例外狀況時停止 | — | 執行 › 中斷點 › 例外狀況中斷點 | Stop on Raised Exceptions | 在引发异常时停止 |
| 發生未攔截的例外狀況時停止 | — | 執行 › 中斷點 › 例外狀況中斷點 | Stop on Uncaught Exceptions | 在未捕获的异常时停止 |
| 切換暫時行中斷點 | Ctrl+Alt+Shift+F8 | 執行 › 中斷點 | Toggle Temporary Line Breakpoint | 切换临时行断点 |
| 檢視中斷點… | Ctrl+Shift+F8 | 執行 › 中斷點 | View Breakpoints… | 查看断点… |

### 07:52 · 沿著呼叫逐步檢查

逐步進入函式，或略過已確認的計算。看完區域變數後，跳離函式回到呼叫端。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 繼續執行程式 | F9 | 執行 › 偵錯動作 | Resume Program | 恢复程序 |
| 暫停程式 | — | 執行 › 偵錯動作 | Pause Program | 暂停程序 |
| 不進入函式 | F8 | 執行 › 偵錯動作 | Step Over | 步过 |
| 逐步執行 | F7 | 執行 › 偵錯動作 | Step Into | 步入 |
| 跳離函式 | Shift+F8 | 執行 › 偵錯動作 | Step Out | 步出 |
| 智慧逐步執行 | Shift+F7 | 執行 › 偵錯動作 | Smart Step Into | 智能步入 |

### 08:00 · 移動到指定位置

要依序執行到某一行，使用執行至游標處。直接跳到游標處可能略過中間的程式。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 強制逐步執行 | Alt+Shift+F7 | 執行 › 偵錯動作 | Force Step Into | 强制步入 |
| 強制不進入函式 | Alt+Shift+F8 | 執行 › 偵錯動作 | Force Step Over | 强制步过 |
| 執行至游標處 | Alt+F9 | 執行 › 偵錯動作 | Run to Cursor | 运行到光标处 |
| 跳到游標處 | — | 執行 › 偵錯動作 | Jump to Cursor | 跳到光标处 |
| 顯示執行點 | Alt+F10 | 執行 › 偵錯動作 | Show Execution Point | 显示执行点 |
| 強制執行至游標處 | Ctrl+Alt+F9 | 執行 › 偵錯動作 | Force Run to Cursor | 强制运行到光标处 |

### 08:08 · 在停點核對條件

查看行內數值，評估條件是否成立。交給代理前先選擇要附上的停點資料。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 評估運算式… | Alt+F8 | 執行 › 偵錯動作 | Evaluate Expression… | 计算表达式… |
| 選擇要交辦的停點資料… | — | 執行 | Choose Stop Details for Handoff… | 选择要交接的停止点信息… |
| 快速計算運算式 | Ctrl+Alt+F8 | 執行 › 偵錯動作 | Quick Evaluate Expression | 快速计算表达式 |
| 在程式碼中顯示值 | — | 偵錯視窗 | Show Values Inline | 在代码中显示值 |
| 只偵錯自己的程式碼 | — | 偵錯視窗 | Just My Code | 仅我的代码 |
| 偵錯子程序 | — | 偵錯視窗 | Debug Child Processes | 调试子进程 |

### 08:16 · 接上另一個程序

依目標選擇 Python 程序、遠端主機、Node.js 或 Chrome。先確認對方已開啟偵錯。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 在遠端主機上偵錯… | — | 執行 › 附加 | Debug on Remote Host… | 在远程主机上调试… |
| 附加至 debugpy… | — | 執行 › 附加 | Attach to debugpy… | 附加到 debugpy… |
| 附加至處理程序… | Ctrl+Alt+F5 | 執行 › 附加 | Attach to Process… | 附加到进程… |
| 使用 Node.js 偵錯 JavaScript | — | 執行 › JavaScript | Debug JavaScript with Node.js | 使用 Node.js 调试 JavaScript |
| 連線到 Chrome… | — | 執行 › JavaScript | Connect to Chrome… | 连接到 Chrome… |
| Node.js 直譯器… | — | 執行 › JavaScript | Node.js Interpreter… | Node.js 解释器… |

### 08:24 · 先跑一個檔案，再跑全套

先重跑目前檔案裡的測試，再跑整個專案。用涵蓋率檢查新寫的條件有沒有執行到。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 執行目前檔案中的測試 | — | 執行 › 測試 | Run Tests in Current File | 运行当前文件中的测试 |
| 執行專案中的所有測試 | — | 執行 › 測試 | Run All Tests in Project | 运行项目中的所有测试 |
| 重新執行測試 | Alt+Shift+R | 執行 › 測試 | Rerun Tests | 重新运行测试 |
| 測試 | Alt+Shift+8 | 檢視 › 工具視窗 | Tests | 测试 |
| 以涵蓋範圍執行 | — | 執行 › 涵蓋範圍與效能分析 | Run with Coverage | 使用覆盖率运行 |
| 顯示程式碼涵蓋範圍資料 | Ctrl+Alt+F6 | 執行 › 涵蓋範圍與效能分析 | Show Code Coverage Data | 显示代码覆盖率数据 |

## 08:32 · Git 歷程與本機變更

### 08:32 · 取得專案的最新狀態

先擷取遠端資訊，再決定是否更新目前分支。重新整理狀態可以查看工作目錄的新變動。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 從版本控制取得… | — | Git | Get from Version Control… | 从版本控制获取… |
| 擷取 | — | Git | Fetch | 获取 |
| 更新專案… | Ctrl+T | Git | Update Project… | 更新项目… |
| 重新整理狀態 | — | Git | Refresh Status | 刷新状态 |
| VCS 操作快顯視窗… | Alt+&#96; | Git | VCS Operations Popup… | VCS 操作弹出窗口… |

### 08:40 · 讓修正各自進行

用分支整理修改，用工作樹同時開啟不同版本。另有子模組管理和 Rebase 操作。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 分支… | Ctrl+Shift+&#96; / Ctrl+~ | Git | Branches… | 分支… |
| 新增分支… | — | Git | New Branch… | 新建分支… |
| Rebase… | — | Git | Rebase… | Rebase… |
| 工作樹… | — | Git | Worktrees… | 工作树… |
| Submodule… | — | Git | Submodules… | Submodule… |

### 08:48 · 這一行是誰改的？

用 Git Blame 查這一行的來源，再開啟檔案歷史。也能與分支或指定版本逐行比較。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 以 Git Blame 標註 | — | Git › 目前檔案 | Annotate with Git Blame | 使用 Git Blame 注解 |
| 顯示目前檔案的歷史記錄 | — | Git › 目前檔案 | Show History for Current File | 显示当前文件的历史记录 |
| 與分支比較… | — | Git › 目前檔案 | Compare with Branch… | 与分支比较… |
| 與修訂版本比較… | — | Git › 目前檔案 | Compare with Revision… | 与修订比较… |
| Git 記錄 | Alt+9 | Git | Git Log | Git 日志 |

### 08:56 · 只還原要撤掉的行

在修改之間前後移動。只要撤掉其中一處，先確認範圍，再選還原游標所在行。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 顯示差異 | — | Git › 目前檔案 | Show Diff | 显示差异 |
| 還原游標所在行 | Ctrl+Alt+Z | Git › 變更 | Rollback Lines at Caret | 回滚插入符处的行 |
| 下一個變更 | Ctrl+Alt+Shift+Down | Git › 變更 | Next Change | 下一个更改 |
| 上一個變更 | Ctrl+Alt+Shift+Up | Git › 變更 | Previous Change | 上一个更改 |
| 將檔案加入 VCS | Ctrl+Alt+A | Git › 目前檔案 | Add File to VCS | 将文件添加到 VCS |
| 還原檔案… | — | Git › 目前檔案 | Rollback File… | 回滚文件… |

### 09:04 · 臨時要切換任務

用 Git 暫存變更，或把修改放到編輯器的擱置清單。切回來時從同一處取回。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 暫存變更… | — | Git › 未提交的變更 | Stash Changes… | 储藏更改… |
| 取回暫存的變更… | — | Git › 未提交的變更 | Unstash Changes… | 取消储藏更改… |
| 擱置變更… | — | Git › 未提交的變更 | Shelve Changes… | 搁置更改… |
| 顯示擱置 | — | Git › 未提交的變更 | Show Shelf | 显示搁置 |
| 擱置變更… | — | 提交視窗 | Shelve Changes… | 搁置更改… |

### 09:12 · 挑回擱置的修正

在擱置視窗檢查內容、重新命名或取回修改。確認套用成功後再清理已完成的項目。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 取回擱置 | — | 擱置視窗 | Unshelve | 取回搁置 |
| 顯示差異 | — | 擱置視窗 | Show Diff | 显示差异 |
| 重新命名… | — | 擱置視窗 | Rename… | 重命名… |
| 刪除… | — | 擱置視窗 | Delete… | 删除… |
| 從擱置中移除成功套用的檔案 | — | 擱置視窗 | Remove Successfully Applied Files from the Shelf | 从搁置中移除成功应用的文件 |

### 09:20 · 把不同任務分開

替兩件事建立不同變更清單。即使寫在同一個檔案裡，也能只搬動選取的行。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 新增變更清單… | — | 提交視窗 | New Changelist… | 新建变更列表… |
| 編輯變更清單… | F2 | 提交視窗 | Edit Changelist… | 编辑变更列表… |
| 刪除變更清單… | — | 提交視窗 | Delete Changelist… | 删除变更列表… |
| 設為使用中的變更清單 | Ctrl+Space | 提交視窗 | Set Active Changelist | 设为活动变更列表 |
| 移至其他變更清單… | Alt+Shift+M | 提交視窗 | Move to Another Changelist… | 移至其他变更列表… |
| 將選取行移至其他變更清單… | Alt+Shift+M | Git › 變更 | Move Lines to Another Changelist… | 将所选行移至其他变更列表… |

### 09:28 · 確認這次要提交什麼

在提交工具視窗按目錄或模組分組。查看尚未納入版本控制的檔案，避免漏掉新測試。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 依目錄分組 | Ctrl+Alt+P | 提交視窗 | Group by Directory | 按目录分组 |
| 依模組分組 | Ctrl+Alt+M | 提交視窗 | Group by Module | 按模块分组 |
| 顯示未納入版本控制的檔案 | — | 提交視窗 | Show Unversioned Files | 显示未纳入版本控制的文件 |
| 提交工具視窗 | Alt+0 | Git | Commit Tool Window | 提交工具窗口 |
| 提交… | Ctrl+K | Git | Commit… | 提交… |

## 09:36 · 送審、議題與資料分析

### 09:36 · 寫好提交訊息

從歷史訊息找回常用說明。選擇修改上次提交前，先確認是否真的要改寫那一筆。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 加入 Signed-off-by 簽署資訊 | — | 提交視窗 | Add Signed-off-by Trailer | 添加 Signed-off-by 签署信息 |
| 切換修改上次提交 | Alt+M | 提交視窗 | Toggle Amend | 切换修改上次提交 |
| 提交訊息歷史紀錄 | Ctrl+M | 提交視窗 | Commit Message History | 提交消息历史记录 |
| 提交並推送… | — | 提交視窗 | Commit and Push… | 提交并推送… |

### 09:44 · 送出合併請求

有衝突先解決，再把分支推送出去。可建立新請求，或打開清單檢查同事的修改。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 推送… | Ctrl+Shift+K | Git | Push… | 推送… |
| 解決衝突… | — | Git | Resolve Conflicts… | 解决冲突… |
| 檢視 Pull Request | — | Git › GitHub 與 GitLab | View Pull Requests | 查看 Pull Request |
| 建立 Pull Request… | — | Git › GitHub 與 GitLab | Create Pull Request… | 创建 Pull Request… |
| Pull Request | — | 檢視 › 工具視窗 | Pull Requests | Pull Request |

### 09:52 · 回到剛才的進度

離開一件工作前先儲存情境。下次載入時就能接續原來的檔案，不必重新找一遍。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 儲存情境… | Alt+Shift+S | 工具 › 工作與情境 | Save Context… | 保存上下文… |
| 載入情境… | Alt+Shift+L | 工具 › 工作與情境 | Load Context… | 加载上下文… |
| 清除情境 | Alt+Shift+X | 工具 › 工作與情境 | Clear Context | 清除上下文 |
| 刪除情境… | — | 工具 › 工作與情境 | Delete Context… | 删除上下文… |

### 10:00 · 從議題開始交辦

先設定議題系統。開啟工作後，可以把議題交給代理，並在通知裡查看新消息。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 開啟工作… | Alt+Shift+N | 工具 › 工作與情境 | Open Task… | 打开任务… |
| 讓代理處理議題… | — | 工具 › 工作與情境 | Start Agent on Issue… | 让代理处理议题… |
| 設定議題系統… | — | 工具 › 工作與情境 | Configure Issue Tracker… | 配置议题系统… |
| 通知 | — | 檢視 › 工具視窗 | Notifications | 通知 |

### 10:08 · 試跑一小段程式

用終端機執行指令，或將選取的程式送到 Python 主控台。不同任務可分開終端機分頁。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 終端機 | Alt+F12 | 檢視 › 工具視窗 | Terminal | 终端 |
| Python 主控台 | — | 檢視 › 工具視窗 | Python Console | Python 控制台 |
| 新增終端機分頁 | Ctrl+Shift+T | 終端機 | New Terminal Tab | 新建终端标签页 |
| 在 Python 主控台中執行選取範圍 | Alt+Shift+E | 工具 › Python | Execute Selection in Python Console | 在 Python 控制台中执行所选内容 |

### 10:16 · 把回傳資料攤開看

在資料庫視窗核對訂單，將結果匯出為文字。看趨勢時也能開啟圖表或繪圖視窗。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 繪圖 | — | 工具視窗 | Plots | 绘图 |
| 圖表 | — | 工具 | Charts | 图表 |
| 資料庫 | — | 工具 | Database | 数据库 |
| 匯出至文字檔… | Alt+O | 工具 | Export to Text File… | 导出到文本文件… |

### 10:24 · 哪個函式最耗時？

先用內建工具分析。要分辨等待和運算時間，可選 yappi 的實際時間或 CPU 時間模式。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 分析效能 | — | 執行 › 涵蓋範圍與效能分析 | Profile | 分析性能 |
| cProfile（內建） | — | 執行 › 涵蓋範圍與效能分析 › 使用分析工具 | cProfile (built in) | cProfile（内置） |
| yappi（實際時間） | — | 執行 › 涵蓋範圍與效能分析 › 使用分析工具 | yappi (wall clock) | yappi（实际时间） |
| yappi（CPU 時間） | — | 執行 › 涵蓋範圍與效能分析 › 使用分析工具 | yappi (CPU time) | yappi（CPU 时间） |
| pyinstrument（取樣） | — | 執行 › 涵蓋範圍與效能分析 › 使用分析工具 | pyinstrument (sampling) | pyinstrument（采样） |

### 10:32 · 重複測量同一段操作

用基準測試比較程式耗時。要量編輯器本身的操作，從說明選單執行效能腳本。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 基準測試… | — | 執行 › 涵蓋範圍與效能分析 | Benchmark… | 基准测试… |
| 顯示效能分析器 | — | 執行 › 涵蓋範圍與效能分析 | Show Profiler | 显示性能分析器 |
| 執行效能腳本… | — | 說明 | Run Performance Script… | 运行性能脚本… |

## 10:40 · 網頁、部署與遠端開發

### 10:40 · 核對網頁與 API

從網頁切到 HTTP 請求，查看先前的回應。用 JSONPath 找到要核對的運費欄位。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 在瀏覽器中開啟 | Alt+F2 | 檢視 | Open in Browser | 在浏览器中打开 |
| 網頁瀏覽器 | — | 檢視 | Web Browser | 网页浏览器 |
| 在 HTTP Client 建立請求 | — | 工具 › HTTP Client | Create Request in HTTP Client | 在 HTTP Client 创建请求 |
| 顯示 HTTP 請求記錄 | — | 工具 › HTTP Client | Show HTTP Requests History | 显示 HTTP 请求历史 |
| JSONPath | — | 工具 | JSONPath | JSONPath |

### 10:48 · 從網址回到程式

用端點清單尋找路由。Django 專案能執行管理任務，字串內的另一種語言可單獨編輯。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 端點 | — | 檢視 › 工具視窗 | Endpoints | 端点 |
| 執行 manage.py 任務… | Ctrl+Alt+R | 工具 › Django | Run manage.py Task… | 运行 manage.py 任务… |
| 編輯內嵌程式碼… | — | 程式碼 | Edit Injected Code… | 编辑嵌入的代码… |
| 語言注入 | — | 檢視 › 編輯器外觀 | Language Injection | 语言注入 |

### 10:56 · 邊寫文件邊看結果

打開 Markdown 預覽，在原文、左右並排和單獨預覽之間切換。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 僅編輯器 | — | 檢視 › Markdown 預覽 | Editor Only | 仅编辑器 |
| 編輯器與預覽 | — | 檢視 › Markdown 預覽 | Editor and Preview | 编辑器和预览 |
| 僅預覽 | — | 檢視 › Markdown 預覽 | Preview Only | 仅预览 |
| 切換 Markdown 預覽 | Ctrl+Alt+Q | 檢視 › Markdown 預覽 | Toggle Markdown Preview | 切换 Markdown 预览 |

### 11:04 · 接上遠端專案

選擇遠端主機後開啟專案。從主機同步檔案，並在遠端終端機確認工作位置。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 遠端主機 | — | 工具 | Remote Hosts | 远程主机 |
| 開啟遠端專案… | — | 工具 › 遠端開發 | Open Remote Project… | 打开远程项目… |
| 從遠端同步 | — | 工具 › 遠端開發 | Synchronize from Remote | 从远程同步 |
| 開啟遠端終端機 | — | 工具 › 遠端開發 | Open Remote Terminal | 打开远程终端 |

### 11:12 · 把修改傳到指定主機

先確認部署目標。要傳單一檔案或整批變更，可以分開操作。也能設定存檔時上傳。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 上傳變更的檔案… | — | 工具 › 部署 | Upload Changed Files… | 上传已更改的文件… |
| 上傳目前的檔案 | — | 工具 › 部署 | Upload Current File | 上传当前文件 |
| 儲存時自動上傳 | — | 工具 › 部署 | Automatic Upload on Save | 保存时自动上传 |
| 選擇部署主機… | — | 工具 › 部署 | Choose Deployment Host… | 选择部署主机… |

### 11:20 · 在容器裡工作

用開發容器開啟專案，在容器裡執行指令。需要調整環境時可重建，再切回本機。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 服務 | Alt+8 | 執行 | Services | 服务 |
| 在 Dev Container 中開啟… | — | 工具 › Dev Container | Open in Dev Container… | 在 Dev Container 中打开… |
| 重建 Dev Container… | — | 工具 › Dev Container | Rebuild Dev Container… | 重建 Dev Container… |
| Dev Container 終端機 | — | 工具 › Dev Container | Dev Container Terminal | Dev Container 终端 |
| 回到這台電腦 | — | 工具 › Dev Container | Return to This Computer | 回到这台电脑 |

### 11:28 · 把程式帶到開發板

用 MicroPython 試跑目前的檔案。要把程式留在開發板上，再選擇上傳檔案或專案。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| MicroPython | — | 工具 | MicroPython | MicroPython |
| 執行／停止 | — | MicroPython 面板 | Run / Stop | 运行／停止 |
| 上傳檔案／上傳專案 | — | MicroPython 面板 | Upload file / project | 上传文件／上传项目 |
| 開啟 REPL | — | MicroPython 面板 | Open REPL | 打开 REPL |
| 重新整理／重設 | — | MicroPython 面板 | Refresh / Reset | 刷新／重置 |

### 11:36 · 出問題時去哪裡查？

從說明選單查看版本、檢查更新或尋找說明。要回報異常時，先查有沒有當機紀錄。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 檢查更新… | — | 說明 | Check for Updates… | 检查更新… |
| 顯示當機報告 | — | 說明 | Show Crash Reports | 显示崩溃报告 |
| 關於 JEditor Native | — | 說明 | About JEditor Native | 关于 JEditor Native |
| 內容說明 | F1 | 說明 | Context Help | 上下文帮助 |

## 11:44 · 工作視窗與版面

### 11:44 · 找回被收起的面板

顯示側邊工具或工具視窗，快速回到專案檔案樹。專案入口會顯示目前的專案名稱。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 工具視窗 | — | 工具視窗 | Tool Windows | 工具窗口 |
| 工具視窗（右側） | — | 工具視窗 | Tool Windows (Right) | 工具窗口（右侧） |
| 工具 | — | 工具視窗 | Tools | 工具 |
| 側邊工具 | — | 工具視窗 | Side Tools | 侧边工具 |
| 專案檔案樹 | Alt+1 | 檢視 › 工具視窗 | Project | 项目文件树 |

### 11:52 · 打開需要的結果視窗

從檢視選單叫出執行、偵錯和問題結果。待辦項目與記錄也各有自己的視窗。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 執行 | Alt+4 | 檢視 › 工具視窗 | Run | 运行 |
| 偵錯 | Alt+5 | 檢視 › 工具視窗 | Debug | 调试 |
| 問題 | Alt+6 | 檢視 › 工具視窗 | Problems | 问题 |
| 記錄 | — | 檢視 › 工具視窗 | Log | 日志 |
| TODO | — | 檢視 › 工具視窗 | TODO | TODO |
| 裝訂邊執行標記 | — | 檢視 › 編輯器外觀 | Run Markers in Gutter | 边栏中的运行标记 |

### 12:00 · 看清楚空白與分隔

打開行號、空白字元與縮排輔助線。校對文字時，啟用拼字檢查並逐一查看。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 顯示空白字元 | — | 檢視 › 編輯器外觀 | Show Whitespaces | 显示空白 |
| 顯示行號 | — | 檢視 › 編輯器外觀 | Show Line Numbers | 显示行号 |
| 顯示縮排輔助線 | — | 檢視 › 編輯器外觀 | Show Indent Guides | 显示缩进参考线 |
| 顯示方法分隔線 | — | 檢視 › 編輯器外觀 | Show Method Separators | 显示方法分隔符 |
| 檢查拼字 | — | 檢視 › 編輯器外觀 | Check Spelling | 检查拼写 |
| 下一個拼字錯誤 | Ctrl+; | 程式碼 › 分析程式碼 | Next Typo | 下一个拼写错误 |

### 12:08 · 長檔案也知道在哪裡

用階層連結列、固定行和縮圖辨認位置。嵌入提示與使用次數可以分開調整。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 階層連結列 | — | 檢視 › 編輯器外觀 | Breadcrumbs | 面包屑 |
| 固定行 | — | 檢視 › 編輯器外觀 | Sticky Lines | 粘滞行 |
| 縮圖 | — | 檢視 › 編輯器外觀 | Minimap | 缩略图 |
| 嵌入提示 | — | 檢視 › 編輯器外觀 | Inlay Hints | 嵌入提示 |
| Code Vision：Python 使用次數 | — | 檢視 › 編輯器外觀 | Code Vision: Python Usages | Code Vision：Python 使用次数 |

### 12:16 · 少一點畫面干擾

依閱讀、分享或專注編輯的需要，選擇簡報、無干擾、禪模式或全螢幕。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 切換簡報模式 | — | 檢視 › 外觀 | Toggle Presentation Mode | 切换演示模式 |
| 切換無干擾模式 | — | 檢視 › 外觀 | Toggle Distraction Free Mode | 切换无干扰模式 |
| 切換禪模式 | — | 檢視 › 外觀 | Toggle Zen Mode | 切换禅模式 |
| 切換全螢幕 | — | 檢視 › 外觀 | Toggle Full Screen | 切换全屏 |

### 12:24 · 讓長行更容易讀

調整編輯器字體大小，或把長行折到下一個顯示行。自動換行保留原始檔內容。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 放大 | Alt+Shift+. / Alt+Shift+&gt; | 檢視 › 外觀 | Zoom In | 放大 |
| 縮小 | Alt+Shift+, / Alt+Shift+&lt; | 檢視 › 外觀 | Zoom Out | 缩小 |
| 重設縮放 | — | 檢視 › 外觀 | Reset Zoom | 重置缩放 |
| 自動換行 | — | 檢視 › 使用中的編輯器 | Soft-Wrap | 软换行 |

### 12:32 · 把選單放在順手處

調整主選單在視窗上的位置。要找目前檔案的上層目錄，可以開啟導覽列。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 主選單獨立一列 | — | 檢視 › 外觀 | Main Menu in a Separate Row | 主菜单单独一行 |
| 顯示主選單 | Alt+\ | 檢視 › 外觀 | Show Main Menu | 显示主菜单 |
| 主選單 | — | 主工具列 | Main Menu | 主菜单 |
| 導覽列 | Alt+Home | 導覽 › 前往 | Navigation Bar | 导航栏 |

### 12:40 · 調好比例，動手試試

調整整個介面的縮放比例。現在開啟專案，按 Ctrl+Shift+A，找出你想先試的指令。

| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |
| --- | --- | --- | --- | --- |
| 放大 IDE | Alt+Shift+= | 檢視 › 外觀 › 縮放 IDE | Zoom In IDE | 放大 IDE |
| 縮小 IDE | Alt+Shift+- | 檢視 › 外觀 › 縮放 IDE | Zoom Out IDE | 缩小 IDE |
| 重設 IDE 縮放 | Alt+Shift+0 | 檢視 › 外觀 › 縮放 IDE | Reset IDE Zoom | 重置 IDE 缩放 |
