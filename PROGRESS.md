# PROGRESS：JEditor Native 待辦

只放還沒做的事，一律以繁體中文記錄。做完就在同一個 commit 裡刪掉這條，並在 `docs/updates/` 新增一筆 `#done` 紀錄。
編號 `#n` 不重用。標記：〔決定〕需擁有者拍板、〔阻塞〕在等別的事、〔未確認〕觀察到但還沒證實。

## 實體驗收

- **#1** 互動操作還沒有人實際點過。自動化測試涵蓋了編輯行為（`test_code_editor`）與真正的 basedpyright 對話
  （`test_lsp_integration`：診斷、補全、定義、說明、重新命名），截圖確認了上色、問題面板與記憶體指示；但以下要在真的
  螢幕上用滑鼠鍵盤確認：打字時的補全清單（上下選、Enter／Tab 接受、Esc 關閉）、滑鼠停留的說明提示、`Ctrl`＋點擊跳轉、
  `Shift+F6` 重新命名對話框跨檔案套用、`Ctrl+Alt+L` 排版、`Ctrl+F` 尋找列與 `Ctrl+Shift+F` 全專案搜尋結果的雙擊跳轉、
  `Shift+F10` 執行與追蹤訊息雙擊、`Ctrl+Shift+N`／`Ctrl+E`／`Ctrl+F12`／`Ctrl+Shift+A` 快速清單、關閉時的未存檔提示與
  下次啟動的工作階段還原。
- **#2** Nuitka 執行檔（`dist\launcher.dist\JEditorNative.exe`）要在一台沒有裝 Python、Visual Studio 與 Qt 的 Windows 上
  確認能啟動（這台機器的檢查已把 PATH 限縮到 System32，但系統上仍有 VC 執行階段）。
- **#3** 只在 1920×1080、100% 縮放下看過 GDI 字型引擎的畫面。要在 125%、150% 縮放與高解析度螢幕上確認文字與中文字
  不模糊、不鋸齒；若 GDI 在高縮放下明顯較差，考慮只在 100% 時預設 GDI。

## 待辦

- **#4** 〔決定〕要不要建立 GitHub 遠端倉庫（例如 `Jeffrey-Automations/JEditorNative`）並推送，以及之後與 JEditor／PyBreeze
  的關係（並存、取代、或讓 PyBreeze 改用這個）。目前只有本機倉庫。
- **#5** CI：GitHub Actions 的 Windows 工作流程（以 aqtinstall 安裝 Qt、CMake 建置、CTest、pytest、Nuitka 建置與啟動檢查）。
  相依 #4。
- **#6** 除錯：以 DAP 接 debugpy（中斷點、逐步執行、變數），對應 PyCharm 的 Debug。
- **#7** 內嵌終端機與 Python 主控台（PyCharm 的 Terminal / Python Console）。
- **#8** Git 整合：行號區的變更標記、變更清單、提交、分支（用 git 命令列，在背景執行）。
- **#9** 編輯器：程式碼摺疊（用語法樹的區塊）、簽名提示（`signatureHelp`）、快速修正 `Alt+Enter`（`codeAction`）、
  多游標、外部修改檔案時的重新載入提示、設定畫面（目前只能改 INI）。
- **#10** 其他語言的 Tree-sitter 上色（JavaScript、JSON、TOML、Markdown 等）；目前只有 Python 上色，其他語言只有 LSP。
- **#11** 測試面板（pytest 結果樹、重新執行失敗的測試）。
- **#12** Linux 與 macOS 的建置（程式碼大致可攜，但 CMakePresets、windeployqt 與 Nuitka 腳本只寫了 Windows）。
- **#13** 介面文字目前只有英文；要做繁中／簡中翻譯（Qt Linguist `.ts`）。
