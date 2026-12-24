---
title: PyCharm 功能對照表
parent: 繁體中文
nav_order: 20
---

# PyCharm 功能對照表

這一頁給用過 PyCharm 的人看，說明這裡有什麼、哪些地方不同、少了什麼。

內容依據 PyCharm Community 的原始碼（`JetBrains/intellij-community`，commit `a07a8c3`），以及編輯器用 `JEDITOR_DUMP_ACTIONS` 自己列出的指令清單。

## 總覽

| 項目 | PyCharm | 這裡 |
| --- | --- | --- |
| [預設快捷鍵](#預設快捷鍵逐項對照) | 398 | 除了一個開啟 .NET 視窗的以外，全部都有。少數地方的同一組按鍵做的是相關但不同的事。 |
| [Python 檢查](pycharm-inspections.md) | 114 | 語言伺服器的即時錯誤、25 項內建檢查，以及可以挑選 100 條 Ruff 和 38 條 Pyright 規則的選單 |
| 意圖動作（`Alt+Enter`） | 41 | 39，另外還有型別標註和匯入別名 |
| 重構 | PyCharm 所有的 Python 重構 | 同一份清單，但[有限制](#重構) |
| 執行組態 | Python、測試、文件、tox、Shell 指令碼 | 相同，再加上 Django、Flask 和 FastAPI |
| 偵錯器 | debugpy 或 pydevd | debugpy。**強制逐步執行** 和 **強制不進入函式** 的作用和一般的指令相同。 |

## 哪些地方不同

| PyCharm | 這裡 |
| --- | --- |
| `Ctrl+Y` 刪除一行 | 重做。**刪除行** 沒有快捷鍵，要自己設定。 |
| IDE 用自己的分析建立專案索引 | 由語言伺服器分析：ty，或你選擇的伺服器 |
| Settings Sync 使用 JetBrains 帳號 | **檔案 › 管理 IDE 設定 › 設定倉庫…** 使用你自己的 Git 倉庫 |
| Full Line 補全使用 JetBrains 的模型 | [補完這一行](collaboration-ai.md#補完這一行)使用助理、你自己的程式碼，或你自己執行的模型 |
| Gateway 顯示遠端的 IDE | [遠端開發](remote.md#遠端開發)把檔案鏡像過來，並在主機上執行語言伺服器 |
| Dev Containers 開啟遠端的 IDE | [Dev Container](remote.md#dev-container) 讓編輯器留在這裡，在容器裡執行 Python |
| 遠端直譯器執行所有工作 | 在[遠端專案](remote.md#執行測試與偵錯)裡，執行、測試、涵蓋範圍和偵錯都在主機上進行；效能分析在本機 |
| Web 框架、資料庫、HTTP 用戶端、Docker 和 JavaScript 偵錯需要付費功能 | 內建，形式較簡單，見[工具](tools.md) |

## 值得知道的限制

### 重構

- 重新命名使用語言伺服器。其他重構大多使用 rope，而且預覽之後沒有任何檔案變動時才會套用。
- **將成員上移至父類別** 和 **將成員下移至子類別** 在能用名稱找到的類別之間移動一般的 Python 方法。
- **型別遷移** 會變更明確寫出的標註，以及它能直接解析的用法。
- 把套件轉為模組時，套件必須只有一個檔案，而且使用絕對匯入。

### 導覽

- 方法導覽會跟隨明確的匯入和別名，看不到程式執行時才建立或改變的類別。
- 找出函式的測試，或從測試找回函式，依據的是檔案和符號的名稱。
- **使用處** 視窗依使用處前後的文字判斷是讀取、寫入還是匯入，請當成提示就好。
- **端點** 只讀取原始碼。在迴圈裡建立或掛載的路由器，以及由函式傳回的路由器，只會顯示寫在自己檔案裡的網址；Django REST framework 的 view set
  裡額外的 `@action` 方法不會列出。
- 類別圖用名稱比對父類別，最多涵蓋 500 個檔案和 300 個類別。

### 大小

| 項目 | 上限 |
| --- | --- |
| 有補全、錯誤提示、導覽、摺疊和上色的檔案 | 1 MiB |
| 有拼字檢查和語言注入的檔案 | 128 KiB |
| 可以開啟的檔案 | 50 MiB |
| 一次搜尋的使用處 | 20,000 |
| 在提交裡挑選個別的變更 | 每個檔案 2 MiB 和 2,000 處變更 |
| 比較檔案 | 1 MiB 和 30,000 行 |
| 比較資料夾 | 50,000 個檔案 |
| 涵蓋範圍報告 | 8 MiB |
| Emmet 縮寫 | 256 個字元和 100 個元素 |

## 外掛

PyCharm 以外掛提供的功能，這裡大多已經內建：Git、GitHub、終端機、Markdown、JSON、YAML、TOML、HTML、CSS、`.editorconfig`、TODO、涵蓋範圍、
效能分析、筆記本、資料庫工具、Docker、HTTP 用戶端、JSONPath、圖表、類別圖、JavaScript 偵錯、工作、遠端主機、部署、Code With Me、AI 助理和 MCP 伺服器。

其他的在[市集](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins)，例如 Java、Kotlin、Scala、Groovy、Vue、Angular、React、
ESLint、Prettier、Tailwind CSS、Mermaid、Swagger、Mercurial、Subversion 和 Perforce。

## 沒有的功能

- 需要 JetBrains 伺服器或檔案的功能：JetBrains 帳號、JetBrains 自己的補全模型和 Gateway 用戶端。
- 透過 FTP 部署，或透過 SFTP 部署到沒有 Python 的伺服器。
- HTTP 用戶端回應處理裡的 JavaScript；只支援把值留給後面的請求。

## 預設快捷鍵逐項對照

第一欄括號裡是 PyCharm 的英文名稱和動作代號。✓ 後面有快捷鍵時，冒號後面是這裡使用相同按鍵的指令。「在編輯器、清單或快顯視窗裡處理」表示按鍵在那裡
有效，但選單裡看不到。

| PyCharm 的動作 | 預設按鍵 | JEditor Native |
| --- | --- | --- |
| 複製（Copy，`$Copy`） | Ctrl+C / Ctrl+Ins | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 剪下（Cut，`$Cut`） | Ctrl+X / Shift+Del | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 刪除（Delete，`$Delete`） | Del | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 貼上（Paste，`$Paste`） | Ctrl+V / Shift+Ins | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 重做（Redo，`$Redo`） | Ctrl+Shift+Z / Alt+Shift+Backspace | ✓ Ctrl+Shift+Z：重做 |
| 全選（Select All，`$SelectAll`） | Ctrl+A | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 復原（Undo，`$Undo`） | Ctrl+Z / Alt+Backspace | ✓ Ctrl+Z：復原 |
| 開啟書籤工具視窗（`ActivateBookmarksToolWindow`） | Alt+2 | ✓ Alt+2：書籤 |
| 開啟提交工具視窗（`ActivateCommitToolWindow`） | Alt+0 | ✓ Alt+0：提交工具視窗 |
| 開啟偵錯工具視窗（`ActivateDebugToolWindow`） | Alt+5 | ✓ Alt+5：偵錯 |
| 尋找（Find，`ActivateFindToolWindow`） | Alt+3 | ✓ Alt+3：尋找 |
| 開啟 NuGet 工具視窗（`ActivateNuGetToolWindow`） | Alt+Shift+7 | — 只用於 .NET |
| 開啟問題工具視窗（`ActivateProblemsViewToolWindow`） | Alt+6 | ✓ Alt+6：問題 |
| 開啟專案工具視窗（`ActivateProjectToolWindow`） | Alt+1 | ✓ Alt+1：專案 |
| 執行（Run，`ActivateRunToolWindow`） | Alt+4 | ✓ Alt+4：執行 |
| 開啟服務工具視窗（`ActivateServicesToolWindow`） | Alt+8 | ✓ 執行和測試的服務 |
| 開啟結構工具視窗（`ActivateStructureToolWindow`） | Alt+7 | ✓ Alt+7：結構 |
| 開啟終端機工具視窗（`ActivateTerminalToolWindow`） | Alt+F12 | ✓ Alt+F12：終端機 |
| 開啟單元測試工具視窗（`ActivateUnitTestsToolWindow`） | Alt+Shift+8 | ✓ Alt+Shift+8：測試 |
| 開啟版本控制工具視窗（`ActivateVersionControlToolWindow`） | Alt+9 | ✓ Alt+9：Git 記錄 |
| 自動縮排行（Auto-Indent Lines，`AutoIndentLines`） | Ctrl+Alt+I | ✓ Ctrl+Alt+I：自動縮排行 |
| 返回（`Back`） | Ctrl+Alt+Left | ✓ Ctrl+Alt+Left：返回 |
| 跳出目前的括號/引號（Jump Outside Current Bracket/Quote，`BraceOrQuoteOut`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 呼叫階層（Call Hierarchy，`CallHierarchy`） | Ctrl+Alt+H | ✓ Ctrl+Alt+H：呼叫階層 |
| 變更簽章…（Change Signature…，`ChangeSignature`） | Ctrl+F6 | ✓ Ctrl+F6：變更簽章… |
| 型別遷移…（Type Migration…，`ChangeTypeSignature`） | Ctrl+Shift+F6 | ✓ 遷移明確寫出的 Python 型別標註，並有預覽。 |
| 目錄（Directory，`ChangesView.GroupBy.Directory`） | Ctrl+Alt+P | ✓ 在提交視窗按 Ctrl+Alt+P 依目錄分組。 |
| 模組（Module，`ChangesView.GroupBy.Module`） | Ctrl+Alt+M | ✓ 在提交視窗按 Ctrl+Alt+M 依模組分組。 |
| 移至其他變更清單…（Move to Another Changelist…，`ChangesView.Move`） | Alt+Shift+M | ✓ 在提交視窗按 Alt+Shift+M 移動選取的變更。 |
| 編輯變更清單…（Edit Changelist…，`ChangesView.Rename`） | F2 / Shift+F6 | ✓ 在提交視窗按 F2 或 Shift+F6 重新命名變更清單。 |
| 還原…（Rollback…，`ChangesView.Revert`） | Ctrl+Alt+Z | ✓ 在提交視窗按 Ctrl+Alt+Z 還原選取的檔案。 |
| 設為使用中的變更清單（Set Active Changelist，`ChangesView.SetDefault`） | Ctrl+Space | ✓ 在提交視窗按 Ctrl+Space，把選取的變更清單設為使用中。 |
| 顯示提交選項（Show Commit Options，`ChangesView.ShowCommitOptions`） | Ctrl+O | ✓ 在提交視窗按 Ctrl+O 顯示提交選項。 |
| 偵錯…（Debug…，`ChooseDebugConfiguration`） | Alt+Shift+F9 | ✓ Alt+Shift+F9：偵錯… |
| 執行…（Run…，`ChooseRunConfiguration`） | Alt+Shift+F10 | ✓ Alt+Shift+F10：執行… |
| 第二次基本補全（Second Basic Completion，`ClassNameCompletion`） | Ctrl+Alt+Space | ✓ Ctrl+Alt+Space：第二次基本補全 |
| 關閉使用中的分頁（Close Active Tab，`CloseActiveTab`） | Ctrl+Shift+F4 | ✓ Ctrl+Shift+F4：關閉使用中的分頁 |
| 關閉分頁（Close Tab，`CloseContent`） | Ctrl+F4 | ✓ Ctrl+F4：關閉分頁 |
| 關閉「知道了」提示（Close Got It Tooltip，`CloseGotItTooltip`） | Esc | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 基本補全（Basic，`CodeCompletion`） | Ctrl+Space | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 前往工具列的下一個選單（Go to Next Toolbar Menu，`CodeFloatingToolbar.GotoNextMenu`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 前往工具列的上一個選單（Go to Previous Toolbar Menu，`CodeFloatingToolbar.GotoPrevMenu`） | Shift+Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 以編輯器設定檢查程式碼（Inspect Code with Editor Settings，`CodeInspection.OnEditor`） | Alt+Shift+I | ✓ Alt+Shift+I：檢查程式碼… |
| 全部摺疊（Collapse All，`CollapseAll`） | Ctrl+- / Ctrl+- | ✓ Ctrl+-：摺疊 |
| 全部摺疊（Collapse All，`CollapseAllRegions`） | Ctrl+Shift+- / Ctrl+Shift+- | ✓ Ctrl+Shift+-：全部摺疊 |
| 摺疊程式碼區塊（Fold Code Block，`CollapseBlock`） | Ctrl+Shift+. | ✓ Ctrl+Shift+.：摺疊程式碼區塊 |
| 摺疊元件（Collapse Component，`CollapseExpandableComponent`） | Shift+Return / Ctrl+- / Ctrl+- | ✓ Ctrl+-：摺疊 |
| 摺疊（Collapse，`CollapseRegion`） | Ctrl+- / Ctrl+- | ✓ Ctrl+-：摺疊 |
| 遞迴摺疊（Collapse Recursively，`CollapseRegionRecursively`） | Ctrl+Alt+- / Ctrl+Alt+- | ✓ Ctrl+Alt+-：遞迴摺疊 |
| 摺疊選取範圍／移除區段（Fold Selection / Remove Region，`CollapseSelection`） | Ctrl+. | ✓ Ctrl+.：摺疊選取範圍 |
| 摺疊樹狀節點（Collapse Tree Node，`CollapseTreeNode`） | - | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 以區塊註解加上註解（Comment with Block Comment，`CommentByBlockComment`） | Ctrl+Shift+/ / Ctrl+Shift+/ | ✓ Ctrl+Shift+/：以區塊註解加上註解 |
| 以行註解加上註解（Comment with Line Comment，`CommentByLineComment`） | Ctrl+/ / Ctrl+/ | ✓ Ctrl+/：以行註解加上註解 |
| 與倉庫的相同版本比較（Compare with Same Repository Version，`Compare.SameVersion`） | Ctrl+D | ✓ Ctrl+D：重複行或選取範圍 |
| 比較檔案（Compare Files，`CompareTwoFiles`） | Ctrl+D | ✓ Ctrl+D：重複行或選取範圍 |
| 重新建置（Rebuild，`Compile`） | Ctrl+Shift+F9 | ✓ Ctrl+Shift+F9：偵錯目前檔案 |
| 建置專案（Build Project，`CompileDirty`） | Ctrl+F9 | ✓ 全部儲存後，用專案的直譯器編譯 .py 和 .pyw 檔案，沒有變動的位元組碼會沿用。 |
| 在主控台執行目前的陳述式（Execute Current Statement in Console，`Console.Execute`） | Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 在多行主控台執行目前的陳述式（Execute Current Statement in Multiline Console，`Console.Execute.Multiline`） | Ctrl+Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 瀏覽查詢歷史記錄（Browse Query History，`Console.History.Browse`） | Ctrl+Alt+E | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 開啟主控台（Open Console，`Console.Open`） | Ctrl+Shift+F10 | ✓ Ctrl+Shift+F10：執行目前檔案 |
| 內容說明（Context Help，`ContextHelp`） | F1 | ✓ F1：內容說明 |
| 複製…（Copy…，`CopyElement`） | F5 | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 複製路徑（Copy Paths，`CopyPaths`） | Ctrl+Shift+C | ✓ Ctrl+Shift+C：複製絕對路徑 |
| 複製參考（Copy Reference，`CopyReference`） | Ctrl+Alt+Shift+C | ✓ Ctrl+Alt+Shift+C：複製路徑/參考… |
| 偵錯（`Debug`） | Shift+F9 | ✓ Shift+F9：偵錯選取的組態 |
| 採用左側內容（Accept Left Side，`Diff.ApplyLeftSide`） | Ctrl+Alt+R | ✓ 在可編輯的差異草稿裡採用左側的區塊。「套用至編輯器」一次套用整份草稿，復原一次就能還原。 |
| 採用右側內容（Accept Right Side，`Diff.ApplyRightSide`） | Ctrl+Alt+A | ✓ Ctrl+Alt+A：將檔案加入 VCS |
| 切換到另一側的差異窗格（Select Opposite Diff Pane，`Diff.FocusOppositePane`） | Ctrl+Shift+Tab | ✓ 把焦點移到另一側的比較窗格 |
| 比較下一個檔案（Compare Next File，`Diff.NextChange`） | Alt+Shift+Right | ✓ Alt+Shift+Right：下一個編輯器分頁 |
| 比較上一個檔案（Compare Previous File，`Diff.PrevChange`） | Alt+Shift+Left | ✓ Alt+Shift+Left：上一個編輯器分頁 |
| 顯示差異（Show Diff，`Diff.ShowDiff`） | Ctrl+D | ✓ Ctrl+D：重複行或選取範圍 |
| 顯示差異設定快顯視窗…（Show Diff Settings Popup…，`Diff.ShowSettingsPopup`） | Ctrl+Shift+D | ✓ 開啟差異設定 |
| 同步選取項目（Synchronize Selected，`DirDiffMenu.SynchronizeDiff`） | Return | ✓ 先預覽選取的資料夾複製項目，再確認 |
| 全部同步（Synchronize All，`DirDiffMenu.SynchronizeDiff.All`） | Ctrl+Return | ✓ 先預覽所有的資料夾複製項目，再確認 |
| 將補全候選項目的權重寫入記錄（Dump Lookup Element Weights to Log，`DumpLookupElementWeights`） | Ctrl+Alt+Shift+W | ✓ Ctrl+Alt+Shift+W：將補全候選項目的權重寫入記錄 |
| 重複項目：送到左側（`DuplicatesForm.SendToLeft`） | Ctrl+1 | ✓ Ctrl+1：前往書籤 1 |
| 重複項目：送到右側（`DuplicatesForm.SendToRight`） | Ctrl+2 | ✓ Ctrl+2：前往書籤 2 |
| 編輯中斷點（Edit Breakpoint，`EditBreakpoint`） | Ctrl+Shift+F8 | ✓ Ctrl+Shift+F8：檢視中斷點… |
| 跳至原始碼（Jump to Source，`EditSource`） | F4 | ✓ F4：跳至原始碼 |
| 在新視窗中開啟分頁（Open Tab in New Window，`EditSourceInNewWindow`） | Shift+F4 | ✓ Shift+F4：在新視窗中開啟 |
| 在選取行的結尾加入游標（Add Carets to Ends of Selected Lines，`EditorAddCaretPerSelectedLine`） | Alt+Shift+G | ✓ Alt+Shift+G：在選取行的結尾加入游標 |
| 刪除前一個字元（Backspace，`EditorBackSpace`） | Backspace / Shift+Backspace | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選擇補全項目（Choose Lookup Item，`EditorChooseLookupItem`） | Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選擇補全項目並插入句點（Choose Lookup Item and Insert Dot，`EditorChooseLookupItemDot`） | Ctrl+. | ✓ Ctrl+.：摺疊選取範圍 |
| 選擇補全項目並取代（Choose Lookup Item Replace，`EditorChooseLookupItemReplace`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至程式碼區塊結尾（Move Caret to Code Block End，`EditorCodeBlockEnd`） | Ctrl+] | ✓ Ctrl+]：將游標移至程式碼區塊結尾 |
| 選取至程式碼區塊結尾（Move Caret to Code Block End with Selection，`EditorCodeBlockEndWithSelection`） | Ctrl+Shift+] | ✓ Ctrl+Shift+]：選取至程式碼區塊結尾 |
| 將游標移至程式碼區塊開頭（Move Caret to Code Block Start，`EditorCodeBlockStart`） | Ctrl+[ | ✓ Ctrl+[：將游標移至程式碼區塊開頭 |
| 選取至程式碼區塊開頭（Move Caret to Code Block Start with Selection，`EditorCodeBlockStartWithSelection`） | Ctrl+Shift+[ | ✓ Ctrl+Shift+[：選取至程式碼區塊開頭 |
| 完成目前陳述式（Complete Current Statement，`EditorCompleteStatement`） | Ctrl+Shift+Return | ✓ Ctrl+Shift+Return：完成目前陳述式 |
| 內容資訊（Context Info，`EditorContextInfo`） | Alt+Q | ✓ Alt+Q：內容資訊 |
| 縮小所有編輯器的字型（Decrease Font Size in All Editors，`EditorDecreaseFontSizeGlobal`） | Alt+Shift+, | ✓ Alt+Shift+,：縮小 |
| 刪除行（Delete Line，`EditorDeleteLine`） | Ctrl+Y | ✓ Ctrl+Y：重做 |
| 刪除至單字結尾（Delete to Word End，`EditorDeleteToWordEnd`） | Ctrl+Del | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 刪除至單字開頭（Delete to Word Start，`EditorDeleteToWordStart`） | Ctrl+Backspace | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向下（Down，`EditorDown`） | Down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向下選取（Down with Selection，`EditorDownWithSelection`） | Shift+Down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 重複行或選取範圍（Duplicate Line or Selection，`EditorDuplicate`） | Ctrl+D | ✓ Ctrl+D：重複行或選取範圍 |
| 換行（Enter，`EditorEnter`） | Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 取消（Escape，`EditorEscape`） | Esc | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 把焦點移到裝訂邊（無障礙）（Focus Gutter (Accessibility)，`EditorFocusGutter`） | Alt+Shift+6 | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 放大所有編輯器的字型（Increase Font Size in All Editors，`EditorIncreaseFontSizeGlobal`） | Alt+Shift+. | ✓ Alt+Shift+.：放大 |
| 縮排選取範圍（Indent Selection，`EditorIndentSelection`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 合併行（Join Lines，`EditorJoinLines`） | Ctrl+Shift+J | ✓ Ctrl+Shift+J：合併行 |
| 向左（Left，`EditorLeft`） | Left | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向左選取（Left with Selection，`EditorLeftWithSelection`） | Shift+Left | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至行尾（Move Caret to Line End，`EditorLineEnd`） | End | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至行尾（Move Caret to Line End with Selection，`EditorLineEndWithSelection`） | Shift+End | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至行首（Move Caret to Line Start，`EditorLineStart`） | Home | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至行首（Move Caret to Line Start with Selection，`EditorLineStartWithSelection`） | Shift+Home | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 補全清單向下（Lookup Down，`EditorLookupDown`） | Ctrl+Down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 補全清單向上（Lookup Up，`EditorLookupUp`） | Ctrl+Up | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至對應的括號（Move Caret to Matching Brace，`EditorMatchBrace`） | Ctrl+Shift+M | ✓ Ctrl+Shift+M：將游標移至對應的括號 |
| 將游標移至頁面底部（Move Caret to Page Bottom，`EditorMoveToPageBottom`） | Ctrl+PgDown | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至頁面底部（Move Caret to Page Bottom with Selection，`EditorMoveToPageBottomWithSelection`） | Ctrl+Shift+PgDown | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至頁面頂端（Move Caret to Page Top，`EditorMoveToPageTop`） | Ctrl+PgUp | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至頁面頂端（Move Caret to Page Top with Selection，`EditorMoveToPageTopWithSelection`） | Ctrl+Shift+PgUp | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至下一個單字（Move Caret to Next Word，`EditorNextWord`） | Ctrl+Right | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至下一個單字（Move Caret to Next Word with Selection，`EditorNextWordWithSelection`） | Ctrl+Shift+Right | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 下一頁（Page Down，`EditorPageDown`） | PgDown | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向下選取一頁（Page Down with Selection，`EditorPageDownWithSelection`） | Shift+PgDown | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 上一頁（Page Up，`EditorPageUp`） | PgUp | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向上選取一頁（Page Up with Selection，`EditorPageUpWithSelection`） | Shift+PgUp | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 以純文字貼上（Paste as Plain Text，`EditorPasteSimple`） | Ctrl+Alt+Shift+V | ✓ Ctrl+Alt+Shift+V：以純文字貼上 |
| 將游標移至上一個單字（Move Caret to Previous Word，`EditorPreviousWord`） | Ctrl+Left | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至上一個單字（Move Caret to Previous Word with Selection，`EditorPreviousWordWithSelection`） | Ctrl+Shift+Left | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向右（Right，`EditorRight`） | Right | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向右選取（Right with Selection，`EditorRightWithSelection`） | Shift+Right | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向下捲動（Scroll Down，`EditorScrollDown`） | Ctrl+Down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 捲動至中央（Scroll to Center，`EditorScrollToCenter`） | Ctrl+M | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向上捲動（Scroll Up，`EditorScrollUp`） | Ctrl+Up | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 擴大選取範圍（Extend Selection，`EditorSelectWord`） | Ctrl+W | ✓ Ctrl+W：擴大選取範圍 |
| 顯示裝訂邊圖示的工具提示（無障礙）（Show Gutter Icon Tooltip (Accessibility)，`EditorShowGutterIconTooltip`） | Alt+Shift+6 | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 分割行（Split Line，`EditorSplitLine`） | Ctrl+Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 開始新行（Start New Line，`EditorStartNewLine`） | Shift+Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 在目前行之前開始新行（Start New Line Before Current，`EditorStartNewLineBefore`） | Ctrl+Alt+Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| Tab（`EditorTab`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至文件結尾（Move Caret to Text End，`EditorTextEnd`） | Ctrl+End | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至文件結尾（Move Caret to Text End with Selection，`EditorTextEndWithSelection`） | Ctrl+Shift+End | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 將游標移至文件開頭（Move Caret to Text Start，`EditorTextStart`） | Ctrl+Home | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取至文件開頭（Move Caret to Text Start with Selection，`EditorTextStartWithSelection`） | Ctrl+Shift+Home | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 切換大小寫（Toggle Case，`EditorToggleCase`） | Ctrl+Shift+U | ✓ Ctrl+Shift+U：切換大小寫 |
| 欄選取模式（Column Selection Mode，`EditorToggleColumnMode`） | Alt+Shift+Ins | ✓ Alt+Shift+Ins：欄選取模式 |
| 切換插入/覆寫（Toggle Insert/Overwrite，`EditorToggleInsertState`） | Ins | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 縮小選取範圍（Shrink Selection，`EditorUnSelectWord`） | Ctrl+Shift+W | ✓ Ctrl+Shift+W：縮小選取範圍 |
| 取消行或選取範圍的縮排（Unindent Line or Selection，`EditorUnindentSelection`） | Shift+Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向上（Up，`EditorUp`） | Up | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 向上選取（Up with Selection，`EditorUpWithSelection`） | Shift+Up | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 評估運算式…（Evaluate Expression…，`EvaluateExpression`） | Alt+F8 | ✓ Alt+F8：評估運算式… |
| 全部展開（Expand All，`ExpandAll`） | Ctrl++ / Ctrl+= | ✓ Ctrl+=：展開 |
| 全部展開（Expand All，`ExpandAllRegions`） | Ctrl+Shift++ / Ctrl+Shift+= | ✓ Ctrl+Shift++：全部展開 |
| 全部展開至第 1 層（`ExpandAllToLevel1`） | Ctrl+Shift+* / Ctrl+Shift+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 全部展開至第 2 層（`ExpandAllToLevel2`） | Ctrl+Shift+* / Ctrl+Shift+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 全部展開至第 3 層（`ExpandAllToLevel3`） | Ctrl+Shift+* / Ctrl+Shift+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 全部展開至第 4 層（`ExpandAllToLevel4`） | Ctrl+Shift+* / Ctrl+Shift+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 全部展開至第 5 層（`ExpandAllToLevel5`） | Ctrl+Shift+* / Ctrl+Shift+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開元件（Expand Component，`ExpandExpandableComponent`） | Shift+Return / Ctrl++ / Ctrl+= | ✓ Ctrl+=：展開 |
| 用 Tab 展開即時範本（Expand Live Template by Tab，`ExpandLiveTemplateByTab`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開（Expand，`ExpandRegion`） | Ctrl++ / Ctrl+= | ✓ Ctrl+=：展開 |
| 遞迴展開（Expand Recursively，`ExpandRegionRecursively`） | Ctrl+Alt++ / Ctrl+Alt+= | ✓ Ctrl+Alt+=：遞迴展開 |
| 展開至第 1 層（`ExpandToLevel1`） | Ctrl+* / Ctrl+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開至第 2 層（`ExpandToLevel2`） | Ctrl+* / Ctrl+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開至第 3 層（`ExpandToLevel3`） | Ctrl+* / Ctrl+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開至第 4 層（`ExpandToLevel4`） | Ctrl+* / Ctrl+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開至第 5 層（`ExpandToLevel5`） | Ctrl+* / Ctrl+* | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 展開樹狀節點（Expand Tree Node，`ExpandTreeNode`） | + | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 匯出至文字檔（Export to Text File，`ExportToTextFile`） | Alt+O | ✓ Alt+O：匯出至文字檔… |
| 型別資訊（Type Info，`ExpressionTypeInfo`） | Ctrl+Shift+P | ✓ Ctrl+Shift+P：型別資訊 |
| 外部文件（External Documentation，`ExternalJavaDoc`） | Shift+F1 | ✓ Shift+F1：外部文件 |
| 擷取方法…（Extract Method…，`ExtractMethod`） | Ctrl+Alt+M | ✓ Ctrl+Alt+M：擷取方法… |
| 上層目錄（Parent Directory，`FileChooser.GoToParent`） | Backspace | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 根目錄（Root Directory，`FileChooser.GoToRoot`） | Ctrl+\ | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 桌面目錄（Desktop Directory，`FileChooser.GotoDesktop`） | Ctrl+D | ✓ Ctrl+D：重複行或選取範圍 |
| 家目錄（Home Directory，`FileChooser.GotoHome`） | Ctrl+1 | ✓ Ctrl+1：前往書籤 1 |
| 模組目錄（Module Directory，`FileChooser.GotoModule`） | Ctrl+3 | ✓ Ctrl+3：前往書籤 3 |
| 專案目錄（Project Directory，`FileChooser.GotoProject`） | Ctrl+2 | ✓ Ctrl+2：前往書籤 2 |
| 新增目錄…（New Directory…，`FileChooser.NewFolder`） | Alt+Ins / Ctrl+N | ✓ Alt+Ins：產生…；Ctrl+N：前往類別… |
| 顯示/隱藏路徑輸入欄（Show/Hide Path Input Field，`FileChooser.TogglePathBar`） | Ctrl+P | ✓ Ctrl+P：參數資訊 |
| 檔案結構（File Structure，`FileStructurePopup`） | Ctrl+F12 | ✓ Ctrl+F12：檔案結構… |
| 尋找…（Find…，`Find`） | Ctrl+F / Alt+F3 | ✓ Ctrl+F：尋找… |
| 在檔案中尋找…（Find in Files…，`FindInPath`） | Ctrl+Shift+F | ✓ Ctrl+Shift+F：在檔案中尋找… |
| 尋找下一個／移至下一個出現處（Find Next / Move to Next Occurrence，`FindNext`） | F3 / Ctrl+L | ✓ F3：尋找下一個 |
| 游標處單字的上一個相符項目（Previous Occurrence of the Word at Caret，`FindPrevWordAtCaret`） | Ctrl+Shift+F3 | ✓ Ctrl+Shift+F3：游標處單字的上一個相符項目 |
| 尋找上一個／移至上一個出現處（Find Previous / Move to Previous Occurrence，`FindPrevious`） | Shift+F3 / Ctrl+Shift+L | ✓ Shift+F3：尋找上一個 |
| 尋找使用處（Find Usages，`FindUsages`） | Alt+F7 | ✓ Alt+F7：尋找使用處 |
| 在檔案中尋找使用處（Find Usages in File，`FindUsagesInFile`） | Ctrl+F7 | ✓ Ctrl+F7：在檔案中尋找使用處 |
| 游標處單字的下一個相符項目（Next Occurrence of the Word at Caret，`FindWordAtCaret`） | Ctrl+F3 | ✓ Ctrl+F3：游標處單字的下一個相符項目 |
| 回到編輯器（Focus Editor，`FocusEditor`） | Esc | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 強制重新整理（Force Refresh，`ForceRefresh`） | Ctrl+Shift+F5 | ✓ 重建專案索引並重新整理 Git 狀態，不會取代未儲存的內容 |
| 強制執行至游標處（Force Run to Cursor，`ForceRunToCursor`） | Ctrl+Alt+F9 | ✓ Ctrl+Alt+F9：強制執行至游標處 |
| 強制逐步執行（Force Step Into，`ForceStepInto`） | Alt+Shift+F7 | ✓ Alt+Shift+F7：強制逐步執行 |
| 強制不進入函式（Force Step Over，`ForceStepOver`） | Alt+Shift+F8 | ✓ Alt+Shift+F8：強制不進入函式 |
| 前進（`Forward`） | Ctrl+Alt+Right | ✓ Ctrl+Alt+Right：前進 |
| 完全展開樹狀節點（Fully Expand Tree Node，`FullyExpandTreeNode`） | * | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 產生…（Generate…，`Generate`） | Alt+Ins | ✓ Alt+Ins：產生… |
| 建立新分支（`Git.CreateNewBranch`） | Ctrl+Alt+N | ✓ 在分支清單按 Ctrl+Alt+N 建立分支。 |
| 在記錄裡建立新分支（`Git.New.Branch.In.Log`） | Ctrl+Alt+N | ✓ 在 Git 記錄按 Ctrl+Alt+N，從選取的修訂版本建立分支。 |
| 重新命名本機分支（`Git.Rename.Local.Branch`） | F2 / Shift+F6 | ✓ 在分支清單按 F2 或 Shift+F6 重新命名本機分支。 |
| 改寫提交訊息（`Git.Reword.Commit`） | F2 / Shift+F6 | ✓ 在 Git 記錄按 F2 或 Shift+F6 可以改寫 HEAD 的訊息，更早的歷史不變。 |
| 尋找動作…（Find Action…，`GotoAction`） | Ctrl+Shift+A | ✓ Ctrl+Shift+A：尋找動作… |
| 前往書籤 0（`GotoBookmark0`） | Ctrl+0 | ✓ Ctrl+0：前往書籤 0 |
| 前往書籤 1（`GotoBookmark1`） | Ctrl+1 | ✓ Ctrl+1：前往書籤 1 |
| 前往書籤 2（`GotoBookmark2`） | Ctrl+2 | ✓ Ctrl+2：前往書籤 2 |
| 前往書籤 3（`GotoBookmark3`） | Ctrl+3 | ✓ Ctrl+3：前往書籤 3 |
| 前往書籤 4（`GotoBookmark4`） | Ctrl+4 | ✓ Ctrl+4：前往書籤 4 |
| 前往書籤 5（`GotoBookmark5`） | Ctrl+5 | ✓ Ctrl+5：前往書籤 5 |
| 前往書籤 6（`GotoBookmark6`） | Ctrl+6 | ✓ Ctrl+6：前往書籤 6 |
| 前往書籤 7（`GotoBookmark7`） | Ctrl+7 | ✓ Ctrl+7：前往書籤 7 |
| 前往書籤 8（`GotoBookmark8`） | Ctrl+8 | ✓ Ctrl+8：前往書籤 8 |
| 前往書籤 9（`GotoBookmark9`） | Ctrl+9 | ✓ Ctrl+9：前往書籤 9 |
| 前往類別…（Go to Class…，`GotoClass`） | Ctrl+N | ✓ Ctrl+N：前往類別… |
| 自訂摺疊…（Custom Folding…，`GotoCustomRegion`） | Ctrl+Alt+. | ✓ Ctrl+Alt+.：自訂摺疊區段… |
| 前往宣告或使用處（Go to Declaration or Usages，`GotoDeclaration`） | Ctrl+B | ✓ Ctrl+B：前往宣告 |
| 前往檔案…（Go to File…，`GotoFile`） | Ctrl+Shift+N | ✓ Ctrl+Shift+N：前往檔案… |
| 前往實作（Go to Implementation(s)，`GotoImplementation`） | Ctrl+Alt+B | ✓ Ctrl+Alt+B：前往實作 |
| 前往行:欄…（Go to Line:Column…，`GotoLine`） | Ctrl+G | ✓ Ctrl+G：前往行… |
| 下一個醒目提示的錯誤（Next Highlighted Error，`GotoNextError`） | F2 | ✓ F2：下一個醒目提示的錯誤 |
| 上一個醒目提示的錯誤（Previous Highlighted Error，`GotoPreviousError`） | Shift+F2 | ✓ Shift+F2：上一個醒目提示的錯誤 |
| 相關符號…（Related Symbol…，`GotoRelated`） | Ctrl+Alt+Home | ✓ Ctrl+Alt+Home 列出對應的 Python 測試和 stub、父類別的方法和覆寫的方法。 |
| 前往父類別方法（Go to Super Method，`GotoSuperMethod`） | Ctrl+U | ✓ Ctrl+U：前往父類別方法 |
| 前往符號…（Go to Symbol…，`GotoSymbol`） | Ctrl+Alt+Shift+N | ✓ Ctrl+Alt+Shift+N：前往符號… |
| 前往測試（Go to Test，`GotoTest`） | Ctrl+Shift+T | ✓ Ctrl+Shift+T：新增終端機分頁 |
| 前往型別宣告（Go to Type Declaration，`GotoTypeDeclaration`） | Ctrl+Shift+B | ✓ Ctrl+Shift+B：前往型別宣告 |
| 隱藏使用中的工具視窗（Hide Active Tool Window，`HideActiveWindow`） | Shift+Esc | ✓ Shift+Esc：隱藏工具面板 |
| 隱藏所有工具視窗（Hide All Tool Windows，`HideAllWindows`） | Ctrl+Shift+F12 | ✓ Ctrl+Shift+F12：隱藏所有工具視窗 |
| 醒目提示檔案中的使用處（Highlight Usages in File，`HighlightUsagesInFile`） | Ctrl+Shift+F7 | ✓ Ctrl+Shift+F7：醒目提示檔案中的使用處 |
| 循環展開單字 (反向)（Cyclic Expand Word (Backward)，`HippieBackwardCompletion`） | Alt+Shift+/ | ✓ Alt+Shift+/：循環展開單字 (反向) |
| 循環展開單字（Cyclic Expand Word，`HippieCompletion`） | Alt+/ | ✓ Alt+/：循環展開單字 |
| 實作方法…（Implement Methods…，`ImplementMethods`） | Ctrl+I | ✓ Ctrl+I：實作方法… |
| 內嵌…（Inline…，`Inline`） | Ctrl+Alt+N | ✓ Ctrl+Alt+N：內嵌… |
| 插入即時範本…（Insert Live Template…，`InsertLiveTemplate`） | Ctrl+J | ✓ Ctrl+J：插入即時範本… |
| 引入常數…（Introduce Constant…，`IntroduceConstant`） | Ctrl+Alt+C | ✓ Ctrl+Alt+C：引入常數… |
| 引入欄位…（Introduce Field…，`IntroduceField`） | Ctrl+Alt+F | ✓ Ctrl+Alt+F：引入欄位… |
| 引入參數…（Introduce Parameter…，`IntroduceParameter`） | Ctrl+Alt+P | ✓ Ctrl+Alt+P：引入參數… |
| 引入變數…（Introduce Variable…，`IntroduceVariable`） | Ctrl+Alt+V | ✓ Ctrl+Alt+V：引入變數… |
| 上次編輯位置（Last Edit Location，`JumpToLastChange`） | Ctrl+Shift+Backspace | ✓ Ctrl+Shift+Backspace：上次編輯位置 |
| 跳至上一個工具視窗（Jump to Last Tool Window，`JumpToLastWindow`） | F12 | ✓ F12：跳至上一個工具視窗 |
| 顯示收合的主選單（Show Collapsed Main Menu，`MainMenuButton.ShowMenu`） | Alt+\ | ✓ 顯示主選單 |
| 最大化工具視窗（`MaximizeToolWindow`） | Ctrl+Shift+' | ✓ Ctrl+Shift+'：最大化工具視窗 |
| 下一個方法（Next Method，`MethodDown`） | Alt+Down | ✓ Alt+Down：下一個方法 |
| 方法階層（Method Hierarchy，`MethodHierarchy`） | Ctrl+Shift+H | ✓ Ctrl+Shift+H 瀏覽 Python 父類別的方法和覆寫的方法。 |
| 下一個多載方法（Next Method Overload，`MethodOverloadSwitchDown`） | Ctrl+Down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 上一個多載方法（Previous Method Overload，`MethodOverloadSwitchUp`） | Ctrl+Up | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 上一個方法（Previous Method，`MethodUp`） | Alt+Up | ✓ Alt+Up：上一個方法 |
| 移動…（Move…，`Move`） | F6 | ✓ F6：移動… |
| 將元素左移（Move Element Left，`MoveElementLeft`） | Ctrl+Alt+Shift+Left | ✓ Ctrl+Alt+Shift+Left：將元素左移 |
| 將元素右移（Move Element Right，`MoveElementRight`） | Ctrl+Alt+Shift+Right | ✓ Ctrl+Alt+Shift+Right：將元素右移 |
| 下移行（Move Line Down，`MoveLineDown`） | Alt+Shift+Down | ✓ Alt+Shift+Down：下移行 |
| 上移行（Move Line Up，`MoveLineUp`） | Alt+Shift+Up | ✓ Alt+Shift+Up：上移行 |
| 下移陳述式（Move Statement Down，`MoveStatementDown`） | Ctrl+Shift+Down | ✓ Ctrl+Shift+Down：下移陳述式 |
| 上移陳述式（Move Statement Up，`MoveStatementUp`） | Ctrl+Shift+Up | ✓ Ctrl+Shift+Up：上移陳述式 |
| 在編輯器分頁中開啟（Open as Editor Tab，`MoveToolWindowTabToEditorAction`） | Alt+Shift+Return | ✓ 讓目前的下方工具在工具視窗和編輯器區域之間切換。 |
| 新增…（New…，`NewElement`） | Alt+Ins | ✓ Alt+Ins：產生… |
| 在此目錄中新增…（New in This Directory…，`NewElementSamePlace`） | Ctrl+Alt+Ins | ✓ Ctrl+Alt+Ins：在此目錄中新增… |
| 草稿檔案（Scratch File，`NewScratchFile`） | Ctrl+Alt+Shift+Ins | ✓ Ctrl+Alt+Shift+Ins：新增草稿檔案… |
| 下一處差異（Next Difference，`NextDiff`） | F7 | ✓ F7：逐步執行 |
| 在多重編輯器檔案中選取下一個分頁（Select Next Tab in Multi-Editor File，`NextEditorTab`） | Alt+Shift+Right | ✓ Alt+Shift+Right：下一個編輯器分頁 |
| 下一個出現處（Next Occurrence，`NextOccurence`） | Ctrl+Alt+Down | ✓ Ctrl+Alt+Down：結果中的下一個出現處 |
| 下一個參數（Next Parameter，`NextParameter`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 下一個專案視窗（Next Project Window，`NextProjectWindow`） | Ctrl+Alt+] | ✓ Ctrl+Alt+]：下一個專案視窗 |
| 選取下一個分頁（Select Next Tab，`NextTab`） | Alt+Right | ✓ Alt+Right：下一個分頁 |
| 下一個範本變數，或完成就地重構（Next Template Variable or Finish In-Place Refactoring，`NextTemplateVariable`） | Tab / Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 在右側分割中開啟（Open in Right Split，`OpenInRightSplit`） | Shift+Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 最佳化匯入（Optimize Imports，`OptimizeImports`） | Ctrl+Alt+O | ✓ Ctrl+Alt+O：最佳化匯入 |
| 覆寫方法…（Override Methods…，`OverrideMethods`） | Ctrl+O | ✓ Ctrl+O：覆寫方法… |
| 參數資訊（Parameter Info，`ParameterInfo`） | Ctrl+P | ✓ Ctrl+P：參數資訊 |
| 從歷史記錄貼上…（Paste from History…，`PasteMultiple`） | Ctrl+Shift+V / Ctrl+Shift+Ins | ✓ Ctrl+Shift+V：從歷史記錄貼上… |
| 設定目前檔案分析…（Configure Current File Analysis…，`PopupHector`） | Ctrl+Alt+Shift+H | ✓ 選擇內建規則，儲存這個檔案的設定並檢查 |
| 上一個參數（Prev Parameter，`PrevParameter`） | Shift+Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 上一處差異（Previous Difference，`PreviousDiff`） | Shift+F7 | ✓ Shift+F7：智慧逐步執行 |
| 在多重編輯器檔案中選取上一個分頁（Select Previous Tab in Multi-Editor File，`PreviousEditorTab`） | Alt+Shift+Left | ✓ Alt+Shift+Left：上一個編輯器分頁 |
| 上一個出現處（Previous Occurrence，`PreviousOccurence`） | Ctrl+Alt+Up | ✓ Ctrl+Alt+Up：結果中的上一個出現處 |
| 上一個專案視窗（Previous Project Window，`PreviousProjectWindow`） | Ctrl+Alt+[ | ✓ Ctrl+Alt+[：上一個專案視窗 |
| 選取上一個分頁（Select Previous Tab，`PreviousTab`） | Alt+Left | ✓ Alt+Left：上一個分頁 |
| 上一個範本變數（Previous Template Variable，`PreviousTemplateVariable`） | Shift+Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 顯示快速動作快顯視窗（Show Quick Actions Popup，`QuickActionPopup`） | Ctrl+Alt+Return | ✓ 顯示目前的下方工具，或已移到編輯器分頁的工具可用的動作。在程式碼裡則是在上方插入一行。 |
| 快速切換配置…（Quick Switch Scheme…，`QuickChangeScheme`） | Ctrl+\` | ✓ Ctrl+\`：快速切換配置… |
| 快速計算運算式（`QuickEvaluateExpression`） | Ctrl+Alt+F8 | ✓ Ctrl+Alt+F8：快速計算運算式 |
| 快速定義（Quick Definition，`QuickImplementations`） | Ctrl+Shift+I | ✓ Ctrl+Shift+I：快速定義 |
| 快速文件（Quick Documentation，`QuickJavaDoc`） | Ctrl+Q | ✓ Ctrl+Q：快速文件 |
| 最近的檔案（Recent Files，`RecentFiles`） | Ctrl+E | ✓ Ctrl+E：最近的檔案… |
| 最近的位置（Recent Locations，`RecentLocations`） | Ctrl+Shift+E | ✓ Ctrl+Shift+E：最近的位置… |
| 重新格式化程式碼（Reformat Code，`ReformatCode`） | Ctrl+Alt+L | ✓ Ctrl+Alt+L：重新格式化程式碼 |
| 重新整理（`Refresh`） | Ctrl+F5 | ✓ Ctrl+F5：重新執行 |
| 重新命名…（Rename…，`RenameElement`） | Shift+F6 | ✓ Shift+F6：重新命名… |
| 取代…（Replace…，`Replace`） | Ctrl+R | ✓ Ctrl+R：取代… |
| 在檔案中取代…（Replace in Files…，`ReplaceInPath`） | Ctrl+Shift+R | ✓ Ctrl+Shift+R：在檔案中取代… |
| 重新執行（`Rerun`） | Ctrl+F5 | ✓ Ctrl+F5：重新執行 |
| 重新執行測試（Rerun Tests，`RerunTests`） | Alt+Shift+R | ✓ Alt+Shift+R：重新執行測試 |
| 重設 IDE 縮放（Reset IDE Scale，`ResetIdeScaleAction`） | Alt+Shift+0 | ✓ Alt+Shift+0：重設 IDE 縮放 |
| 向下延伸（Stretch to Bottom，`ResizeToolWindowDown`） | Ctrl+Alt+Shift+Down | ✓ Ctrl+Alt+Shift+Down：下一個變更 |
| 向左延伸（Stretch to Left，`ResizeToolWindowLeft`） | Ctrl+Alt+Shift+Left | ✓ Ctrl+Alt+Shift+Left：將元素左移 |
| 向右延伸（Stretch to Right，`ResizeToolWindowRight`） | Ctrl+Alt+Shift+Right | ✓ Ctrl+Alt+Shift+Right：將元素右移 |
| 向上延伸（Stretch to Top，`ResizeToolWindowUp`） | Ctrl+Alt+Shift+Up | ✓ Ctrl+Alt+Shift+Up：上一個變更 |
| 還原目前的版面配置（Restore Current Layout，`RestoreDefaultLayout`） | Shift+F12 | ✓ Shift+F12：還原預設版面配置 |
| 繼續執行程式（Resume Program，`Resume`） | F9 | ✓ F9：繼續執行程式 |
| 執行（`Run`） | Shift+F10 | ✓ Shift+F10：執行選取的組態 |
| 執行類別（`RunClass`） | Ctrl+Shift+F10 | ✓ Ctrl+Shift+F10：執行目前檔案 |
| 執行指定檢查（`RunInspection`） | Ctrl+Alt+Shift+I | ✓ 用名稱或代碼選擇一項檢查，再對目前的檔案或專案執行 |
| 執行至游標處（Run to Cursor，`RunToCursor`） | Alt+F9 | ✓ Alt+F9：執行至游標處 |
| 安全刪除…（Safe Delete…，`SafeDelete`） | Alt+Del | ✓ Alt+Del：安全刪除… |
| 全部儲存（Save All，`SaveAll`） | Ctrl+S | ✓ Ctrl+S：儲存 |
| 另存新檔…（Save As…，`SaveAs`） | Ctrl+Shift+S | ✓ Ctrl+Shift+S：全部儲存 |
| 補全指令（Complete Command，`SearchEverywhere.CompleteCommand`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 下一組項目（Next Group Element，`SearchEverywhere.NavigateToNextGroup`） | PgDown / Ctrl+Down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 上一組項目（Prev Group Element，`SearchEverywhere.NavigateToPrevGroup`） | PgUp / Ctrl+Up | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 下一個分頁（Next Tab，`SearchEverywhere.NextTab`） | Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 上一個分頁（Prev Tab，`SearchEverywhere.PrevTab`） | Shift+Tab | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取項目（Select Item，`SearchEverywhere.SelectItem`） | Enter | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 選取所有相符項目（Select All Occurrences，`SelectAllOccurrences`） | Ctrl+Alt+Shift+J | ✓ Ctrl+Alt+Shift+J：選取所有相符項目 |
| 選取於…（Select In…，`SelectIn`） | Alt+F1 | ✓ Alt+F1：選取於… |
| 將下一個相符項目加入選取（Add Selection for Next Occurrence，`SelectNextOccurrence`） | Alt+J | ✓ Alt+J：將下一個相符項目加入選取 |
| 顯示就地重構的選項快顯視窗（Show Options Popup for In-place Refactoring，`SelectVirtualTemplateElement`） | Alt+Shift+O | ✓ 開啟進行中的 Python 擷取的選項。 |
| 送出 EOF（Send EOF，`SendEOF`） | Ctrl+D | ✓ Ctrl+D：重複行或選取範圍 |
| 依類型分組服務（Group Services by Type，`ServiceView.GroupByContributor`） | Ctrl+Alt+T | ✓ Ctrl+Alt+T：環繞… |
| 顯示服務樹（Show Services Tree，`ServiceView.ShowServices`） | Ctrl+Shift+T | ✓ Ctrl+Shift+T：新增終端機分頁 |
| 取回擱置…（Unshelve…，`ShelveChanges.UnshelveWithDialog`） | Ctrl+Shift+U | ✓ Ctrl+Shift+U：切換大小寫 |
| 重新命名…（Rename…，`ShelvedChanges.Rename`） | F2 / Shift+F6 | ✓ F2：下一個醒目提示的錯誤；Shift+F6：重新命名… |
| 顯示書籤…（Show Bookmarks…，`ShowBookmarks`） | Shift+F11 | ✓ Shift+F11：顯示書籤… |
| 顯示分頁清單（Show List of Tabs，`ShowContent`） | Alt+Down | ✓ Alt+Down：下一個方法 |
| 錯誤描述（Error Description，`ShowErrorDescription`） | Ctrl+F1 | ✓ Ctrl+F1：錯誤描述 |
| 顯示執行點（Show Execution Point，`ShowExecutionPoint`） | Alt+F10 | ✓ Alt+F10：顯示執行點 |
| 檔案路徑（File Path，`ShowFilePath`） | Ctrl+Alt+F12 | ✓ Ctrl+Alt+F12：檔案路徑… |
| 顯示篩選快顯視窗（`ShowFilterPopup`） | Ctrl+Alt+F | ✓ Ctrl+Alt+F：引入欄位… |
| 顯示情境動作（Show Context Actions，`ShowIntentionActions`） | Alt+Return | ✓ Alt+Return：顯示意圖動作 |
| 顯示導覽列（`ShowNavBar`） | Alt+Home | ✓ 用 ← →、Backspace 和 Enter 瀏覽目錄和開啟中檔案的語法大綱。 |
| 顯示右鍵選單（Show Context Menu，`ShowPopupMenu`） | CONTEXT_MENU | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 專案結構…（Project Structure…，`ShowProjectStructureSettings`） | Ctrl+Alt+Shift+S | ✓ Ctrl+Alt+Shift+S：專案結構… |
| 重新格式化檔案…（Reformat File…，`ShowReformatFileDialog`） | Ctrl+Alt+Shift+L | ✓ Ctrl+Alt+Shift+L：重新格式化檔案… |
| 顯示搜尋歷史記錄（Show Search History，`ShowSearchHistory`） | Alt+down | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 顯示設定（`ShowSettings`） | Ctrl+Alt+S | ✓ Ctrl+Alt+S：設定… |
| 尋找使用處設定…（Find Usages Settings…，`ShowSettingsAndFindUsages`） | Ctrl+Alt+Shift+F7 | ✓ 選擇專案、已開啟的檔案、目前的檔案或所有檔案，並可包含宣告 |
| 前往助憶鍵…（Go to Mnemonic…，`ShowTypeBookmarks`） | Ctrl+Shift+F11 | ✓ Ctrl+Shift+F11：前往助憶鍵… |
| 顯示使用處（Show Usages，`ShowUsages`） | Ctrl+Alt+F7 | ✓ Ctrl+Alt+F7：顯示使用處… |
| 智慧逐步執行（Smart Step Into，`SmartStepInto`） | Shift+F7 | ✓ Shift+F7：智慧逐步執行 |
| 型別比對（Type-Matching，`SmartTypeCompletion`） | Ctrl+Shift+Space | ✓ Ctrl+Shift+Space：型別比對補全 |
| 逐步執行（Step Into，`StepInto`） | F7 | ✓ F7：逐步執行 |
| 跳離函式（Step Out，`StepOut`） | Shift+F8 | ✓ Shift+F8：跳離函式 |
| 不進入函式（Step Over，`StepOver`） | F8 | ✓ F8：不進入函式 |
| 停止（`Stop`） | Ctrl+F2 | ✓ Ctrl+F2：停止 |
| 停止背景處理程序…（Stop Background Processes…，`StopBackgroundProcesses`） | Ctrl+Shift+F2 | ✓ Ctrl+Shift+F2：停止背景處理程序… |
| 環繞…（Surround With…，`SurroundWith`） | Ctrl+Alt+T | ✓ Ctrl+Alt+T：環繞… |
| 用即時範本包圍…（Surround with Live Template…，`SurroundWithLiveTemplate`） | Ctrl+Alt+J | ✓ Ctrl+Alt+J：用即時範本包圍… |
| 顯示程式碼涵蓋範圍資料（Show Code Coverage Data，`SwitchCoverage`） | Ctrl+Alt+F6 | ✓ Ctrl+Alt+F6：顯示程式碼涵蓋範圍資料 |
| 切換標頭與原始檔（`SwitchHeaderSource`） | F10 | ✓ 切換標頭與原始檔 |
| 切換器（`Switcher`） | Ctrl+Tab / Ctrl+Shift+Tab | ✓ Ctrl+Tab：切換器 |
| 逐一切換最近的檔案（Iterate Recent Files，`SwitcherIterateItems`） | Ctrl+E | ✓ Ctrl+E：最近的檔案… |
| 切換只顯示變更過的檔案（Toggle Changed Only Files，`SwitcherRecentEditedChangedToggleCheckBox`） | Ctrl+E | ✓ Ctrl+E：最近的檔案… |
| 全部從磁碟重新載入（Reload All from Disk，`Synchronize`） | Ctrl+Alt+Y | ✓ Ctrl+Alt+Y：全部從磁碟重新載入 |
| 文字…（Text…，`TextSearchAction`） | Ctrl+Alt+Shift+E | ✓ Ctrl+Alt+Shift+E：在專案中搜尋文字… |
| TODO：平鋪套件（`TodoViewGroupByFlattenPackage`） | Ctrl+Alt+C | ✓ Ctrl+Alt+C：引入常數… |
| TODO：依模組分組（`TodoViewGroupByShowModules`） | Ctrl+Alt+M | ✓ Ctrl+Alt+M：擷取方法… |
| TODO：依套件分組（`TodoViewGroupByShowPackages`） | Ctrl+Alt+P | ✓ Ctrl+Alt+P：引入參數… |
| 切換書籤（Toggle Bookmark，`ToggleBookmark`） | F11 | ✓ F11：切換書籤 |
| 切換書籤 0（`ToggleBookmark0`） | Ctrl+Shift+0 | ✓ Ctrl+Shift+0：切換書籤 0 |
| 切換書籤 1（`ToggleBookmark1`） | Ctrl+Shift+1 | ✓ Ctrl+Shift+1：切換書籤 1 |
| 切換書籤 2（`ToggleBookmark2`） | Ctrl+Shift+2 | ✓ Ctrl+Shift+2：切換書籤 2 |
| 切換書籤 3（`ToggleBookmark3`） | Ctrl+Shift+3 | ✓ Ctrl+Shift+3：切換書籤 3 |
| 切換書籤 4（`ToggleBookmark4`） | Ctrl+Shift+4 | ✓ Ctrl+Shift+4：切換書籤 4 |
| 切換書籤 5（`ToggleBookmark5`） | Ctrl+Shift+5 | ✓ Ctrl+Shift+5：切換書籤 5 |
| 切換書籤 6（`ToggleBookmark6`） | Ctrl+Shift+6 | ✓ Ctrl+Shift+6：切換書籤 6 |
| 切換書籤 7（`ToggleBookmark7`） | Ctrl+Shift+7 | ✓ Ctrl+Shift+7：切換書籤 7 |
| 切換書籤 8（`ToggleBookmark8`） | Ctrl+Shift+8 | ✓ Ctrl+Shift+8：切換書籤 8 |
| 切換書籤 9（`ToggleBookmark9`） | Ctrl+Shift+9 | ✓ Ctrl+Shift+9：切換書籤 9 |
| 切換書籤助憶鍵…（Toggle Bookmark Mnemonic…，`ToggleBookmarkWithMnemonic`） | Ctrl+F11 | ✓ Ctrl+F11：切換助憶鍵書籤… |
| 只在選取範圍內搜尋（Search in Selection Only，`ToggleFindInSelection`） | Ctrl+Alt+E | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 切換行中斷點（Toggle Line Breakpoint，`ToggleLineBreakpoint`） | Ctrl+F8 | ✓ Ctrl+F8：切換行中斷點 |
| 切換轉譯檢視（Toggle Rendered View，`ToggleRenderedDocPresentation`） | Ctrl+Alt+Q | ✓ 切換 Markdown 預覽（只限 Markdown） |
| 切換暫時行中斷點（Toggle Temporary Line Breakpoint，`ToggleTemporaryLineBreakpoint`） | Ctrl+Alt+Shift+F8 | ✓ Ctrl+Alt+Shift+F8：切換暫時行中斷點 |
| 型別階層（Type Hierarchy，`TypeHierarchy`） | Ctrl+H | ✓ Ctrl+H：型別階層 |
| 取消選取相符項目（Unselect Occurrence，`UnselectPreviousOccurrence`） | Alt+Shift+J | ✓ Alt+Shift+J：取消選取相符項目 |
| 解除包裝/移除…（Unwrap/Remove…，`Unwrap`） | Ctrl+Shift+Del | ✓ Ctrl+Shift+Del：解除包裝/移除… |
| 使用處：篩選匯入（`UsageFiltering.Imports`） | Ctrl+I | ✓ 在使用處的樹狀清單顯示或隱藏匯入 |
| 使用處：篩選讀取（`UsageFiltering.ReadAccess`） | Ctrl+R | ✓ 在使用處的樹狀清單顯示或隱藏讀取 |
| 使用處：篩選寫入（`UsageFiltering.WriteAccess`） | Ctrl+W | ✓ 在使用處的樹狀清單顯示或隱藏寫入 |
| 使用處：依目錄結構分組（`UsageGrouping.DirectoryStructure`） | Ctrl+Alt+D | ✓ 使用處的樹狀清單依資料夾分組 |
| 使用處：依檔案結構分組（`UsageGrouping.FileStructure`） | Ctrl+Alt+F | ✓ 使用處的樹狀清單依所在的類別和函式，將 Python 參考分組 |
| 使用處：平鋪模組（`UsageGrouping.FlattenModules`） | Ctrl+Alt+O | ✓ 使用處的樹狀清單平鋪模組目錄 |
| 使用處：依模組分組（`UsageGrouping.Module`） | Ctrl+Alt+M | ✓ 使用處的樹狀清單依最上層的目錄分組 |
| 使用處：依使用類型分組（`UsageGrouping.UsageType`） | Ctrl+Alt+T | ✓ 使用處的樹狀清單依存取類型分組 |
| 包含（Include，`UsageView.Include`） | Ins | ✓ 把排除的結果重新納入使用處的樹狀清單 |
| 將選取行移至其他變更清單…（Move Lines to Another Changelist…，`Vcs.MoveChangedLinesToChangelist`） | Alt+Shift+M | ✓ Alt+Shift+M 移動游標處的變更區塊，或選取範圍涵蓋的變更區塊。 |
| VCS 操作快顯視窗…（VCS Operations Popup…，`Vcs.QuickListPopupAction`） | Alt+\` | ✓ Alt+\`：VCS 操作快顯視窗… |
| 還原行（Rollback Lines，`Vcs.RollbackChangedLines`） | Ctrl+Alt+Z | ✓ Ctrl+Alt+Z：還原游標所在行 |
| 提交訊息歷史紀錄（Commit Message History，`Vcs.ShowMessageHistory`） | Ctrl+M | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 修訂提交（Amend Commit，`Vcs.ToggleAmendCommitMode`） | Alt+M | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 顯示所有受影響的檔案（Show All Affected Files，`VcsHistory.ShowAllAffected`） | Alt+Shift+A | ✓ 在 Git 記錄按 Alt+Shift+A 顯示選取的修訂版本影響的檔案。 |
| 下一個變更（Next Change，`VcsShowNextChangeMarker`） | Ctrl+Alt+Shift+Down | ✓ Ctrl+Alt+Shift+Down：下一個變更 |
| 上一個變更（Previous Change，`VcsShowPrevChangeMarker`） | Ctrl+Alt+Shift+Up | ✓ Ctrl+Alt+Shift+Up：上一個變更 |
| 檢視中斷點…（View Breakpoints…，`ViewBreakpoints`） | Ctrl+Shift+F8 | ✓ Ctrl+Shift+F8：檢視中斷點… |
| 顯示原始碼（Show Source，`ViewSource`） | Ctrl+Return | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 附加至處理程序（`XDebugger.AttachToProcess`） | Ctrl+Alt+F5 | ✓ Ctrl+Alt+F5：附加至處理程序… |
| 跳至型別的原始碼（`XDebugger.JumpToTypeSource`） | Shift+F4 | ✓ 在偵錯視窗按 Shift+F4 跳到型別的原始碼。 |
| 新增監看式（`XDebugger.NewWatch`） | Ins | ✓ 在編輯器、清單或快顯視窗裡處理 |
| 設定值（`XDebugger.SetValue`） | F2 | ✓ 在偵錯視窗按 F2 設定變數的值。 |
| 放大 IDE（Zoom In IDE，`ZoomInIdeAction`） | Alt+Shift+= | ✓ Alt+Shift+=：放大 IDE |
| 縮小 IDE（Zoom Out IDE，`ZoomOutIdeAction`） | Alt+Shift+- | ✓ Alt+Shift+-：縮小 IDE |
