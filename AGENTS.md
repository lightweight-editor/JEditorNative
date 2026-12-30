# JEditor Native 工作規則

這份規則適用於本儲存庫及其所有 Git worktree。使用者當次另有指示時，以當次指示為準。

## 開始工作

- 先讀 [PROGRESS.md](PROGRESS.md) 和 [architecture.md](architecture.md)，確認目前方向和受影響的模組。
- 用 `git status --short --branch` 和 `git worktree list` 確認所在分支、工作目錄與既有修改。保留使用者及其他任務的工作。
- 全程在背景執行。不要搶佔前景、移動滑鼠或向桌面注入鍵盤和滑鼠事件。Qt 測試使用 CTest 設定的 `offscreen` 平台和獨立設定目錄。

## 驗證變更

- 依 [CLAUDE.md](CLAUDE.md) 的建置與設計規則，編譯受影響的目標並執行相關測試。修改語言伺服器時，確認 `test_lsp_integration` 實際執行且未跳過。
- 修改 README 時，同步檢查英文、繁中和簡中版本。核對相對連結、章節錨點及圖片，實際執行可重現的範例。
- 變更模組分工或介面時，同步更新 [architecture.md](architecture.md)。提交前檢查差異，確認沒有夾帶憑證、個人設定或建置產物。

## 提交、推送與清理

1. 程式、測試、文件、設定和素材都適用。只按路徑暫存本次變更，用 `git diff --cached --check` 檢查。每個邏輯變更各自提交，提交訊息使用英文祈使句。純查詢或沒有變更時不建立空提交。
2. 開發分支為 `dev`。若已在 `dev`，直接提交。使用獨立 worktree 時，先在該處提交，再將本次提交整合到 `dev`。保留 `main` 和其他任務的分支。
3. 執行 `git fetch origin dev`，確認本機 `dev` 已包含遠端進度。若有分歧，先整合並重新驗證受影響的部分。確認待推送的提交都在授權範圍內，再執行 `git push origin dev`。不要強制推送。
4. 再次取得遠端 `dev`，用 `git merge-base --is-ancestor <本次整合後的提交> origin/dev` 確認遠端已包含本次變更。若推送或驗證失敗，保留尚未確認的工作並說明原因。
5. 確認遠端已收錄變更後，才移除本次建立的獨立 worktree。逐一檢查獨有提交、暫存與未暫存變更、未追蹤及被忽略的檔案。遇到尚未保存的內容先保留。用 `git worktree remove` 移除已核對的目錄，再用 `git worktree list` 確認。保留主工作區及其他任務的 worktree，除非使用者明確要求清理。
