---
title: 匯入工作流程
parent: 繁體中文
nav_order: 14.2
---

# 匯入自己的工作流程

[English](../workflow-import.md) · [代理協作](agent-workflows.md) · [格式規格與範例](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/format.md)

從**代理**視窗的工作流程範本庫匯入檔案，或建立空白草稿。編輯現有草稿時，可用**加入來源…** 合併選取的項目。
開啟專案不會搜尋這些檔案。匯入和試排期間不啟動程式、不聯絡代理，也不改寫專案。

## 不啟動代理，先試排清單

開啟專案，選擇**工具 › 代理工作流程… › 範本 › 匯入…**。
按**貼上文字…**，選擇 **Markdown**，貼上下列兩行並確認。

```markdown
- [x] 核對退款幣別
- [ ] 複查兩位顧客先後交易的測試
```

1. 按**選取可帶入的項目**，保留**依勾選順序串接清單項目**的勾選。選取第二列，核對原文、手動步驟和前置關係。
2. 按**繼續編輯**。ID 填 `refund-check`，名稱填「退款複查」。
3. 按**核對定義**。試排會列出兩個階段。第一項雖然在原文打了勾，本次仍要重新確認。第二項會等第一項完成。
4. 按**取消**可捨棄草稿。要保留這份清單，請按**使用這份定義**並確認儲存。
   之後可用**試排流程**檢查範本，確認後再開始執行。

| 選取兩行原文 | 核對兩個階段 |
| --- | --- |
| [![第二項要等幣別核對完成](../assets/images/workflow-import-zh-tw.png)](../assets/images/workflow-import-zh-tw.png) | [![定義預覽列出兩個階段與 JSON](../assets/images/workflow-preview-zh-tw.png)](../assets/images/workflow-preview-zh-tw.png) |

## 試用一份完整流程

下列檔案位於原始碼的 `plans/agent-workflows/`。若使用封裝版，可從連結下載 JSON 或 YAML 原始檔。
儲存前可以修改目標和驗收條件。保留步驟 ID，方便對照[代理工作流程指南](agent-workflows.md)。

1. 按**開啟檔案…**，選取[單人複查範例](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/review.workflow.json)。
2. 選取一列，查看原文、用途與轉換說明。按**選取可帶入的項目**，核對草稿後按**繼續編輯**。
   複查可先開始，測試必須等複查完成。
3. 在**輸入欄位**核對 `focus` 的標籤。這裡只宣告每次開始時要問什麼，實際答案不放進範本。
4. 按**核對定義**，確認試排階段、缺少的路徑、待配對的本機組態和 JSON。
   按**使用這份定義**把草稿交回範本庫。按**取消**則捨棄這次編輯。

也可以開啟[退款範例](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/refund.workflow.yaml)，查看兩份可分別進行的交辦、
後續整合與順序測試。試排列出哪些工作可以一起進行。接收者、本機組態和實際動作仍由你選擇。

## 自己寫一份可重用的範本

將下列內容存成 `review-and-test.workflow.yaml`，或按 **貼上文字…** 並選擇 **YAML**。
第一步由人核對修改，第二步要求在這台電腦上執行完整測試。

<!-- {% raw %} -->

```yaml
format: jeditor-workflow/1
id: review-and-test
name: 檢查修改並執行測試
inputs:
  - id: focus
    label: "這次要核對哪個情境？"
steps:
  - id: review
    kind: manual
    goal: "核對已存檔的修改是否涵蓋 {{input.focus}}。"
  - id: tests
    kind: check
    needs: [review]
    goal: "重跑完整測試。"
    mode: full
    slot: project-tests
```

<!-- {% endraw %} -->

選取兩步，核對定義後儲存。在 **試排流程** 為 `focus` 填入情境，檢查代入後的目標，
再把 `project-tests` 配對到[本機測試組態](workflow-checks.md)。
開始後，`tests` 會等待你核對 `review`。真正啟動測試前還需要另行確認。

- 每個步驟的 ID 都要不同。以小寫英文字母開頭，只能用小寫英文字母、數字和連字號，最多 48 個字元。
- 把前置步驟的 ID 列在 `needs`，列出的步驟都要存在且先完成。匯入時會拒絕循環相依。
- 要[交辦給代理](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/review.workflow.json)，用 `kind: handoff`，填入 `role`（`fix`、`test` 或 `review`）、以專案為基準的 `scope` 和驗收條件 `criteria`。每個條件都要填 `id` 和 `text`。
- 要[依指定順序檢查](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/refund.workflow.yaml)，用 `mode: ordered`，在 `order` 列出完整的 pytest 節點，並以 `target` 指定預期失敗的位置，從 1 開始計算。

JSON 可以使用相同欄位。先用 [JSON Schema](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/workflow-v1.schema.json) 核對結構，
編輯器還會檢查識別碼、引用和專案路徑。匯出範本時一律寫成 UTF-8 JSON。

## 選擇需要的內容

按**開啟檔案…** 選取一或多份本機檔案，或用**貼上文字…** 直接輸入。
貼上指令、檔名不常見或清單結構不明時，請自行選擇來源類型。
切換來源不會清除勾選。可依章節、陣列欄位、狀態或文字篩選。按空白鍵可勾選或取消勾選目前這一列。
視窗較窄時，清單移到獨立分頁。

| 來源 | 可以帶入的內容 |
| --- | --- |
| 可攜 JSON 或 YAML | 步驟、輸入宣告、角色、範圍、判準、前置關係和檢查要求。宣告 `format` 的檔案需符合 `jeditor-workflow/1`，未知欄位或版本會停止匯入。 |
| Markdown | 標題和清單項目預設成為人工步驟。原本的勾選不代表這次已完成。 |
| 其他 JSON 或 YAML | 可選取文字列或 `tasks[].title` 這類欄位。指令與條件另行確認。 |
| `SKILL.md`、`AGENTS.md` 和專案指引 | 先核對適用目錄與章節。選取個別條文或篩選後的整組條文，附加到指定目標或交辦判準。前言、連結、程式區塊和工具清單留在來源。 |
| 腳本和 **CLI 指令** | 為本機檢查命名。腳本可採用檔名，貼上的指令須另填用途。不帶入程式、參數和環境。 |
| CI | `jobs.<id>.steps` 的靜態名稱成為待配對的本機檢查。靜態 `needs` 連到前置工作中選取的檢查。CI 步驟的排列不會自動產生相依關係。條件式、矩陣、執行環境、動作、權限、指令和產物須分別核對。 |
| **JUnit XML 報告** | 指定一個本機檢查。本機摘要只記匯入時的步驟位置、案例數、失敗數和略過數。案例名稱、輸出和結果不進入流程定義。需要正式證據時仍要執行本機檢查。 |

標為**待決定**的項目需要你判斷。可改寫成人工步驟，或略過並確認差異。
比對重複或可能互相衝突的指引時，請逐條閱讀，程式只能辨認部分常見寫法。
**僅供參考**的項目不能變成步驟。調整選取或用途後，需重新確認差異。

## 合併清單、指引和測試

以 Markdown 貼上下列內容，選取兩個項目。

```markdown
- [x] 核對這次文件修改的範圍
- [ ] 複查三份 README
```

將 ID 分別改為 `scope` 和 `review`。第二項的**用途**選**複查 · 唯讀**。
保留**依勾選順序串接清單項目**，讓 `review` 等待 `scope`。
再選一條專案指引，將用途改為**加入條件**，指定 `review` 為目的步驟。
從 [linux.yml](https://github.com/lightweight-editor/JEditorNative/blob/dev/.github/workflows/linux.yml) 選取 **Python tests**。
另以 **CLI 指令**貼上原有的翻譯檢查，並描述用途。

確認本機要替代或略過的項目，再進入編輯器。填寫工作流程 ID 和名稱，在複查步驟逐行輸入專案相對路徑。
兩項檢查的前置步驟都指定 `review`，Python 測試選**完整測試**。
本例只有同一份清單的兩項自動串接。複查完成後，兩項檢查可以分別執行。

## 編輯步驟和選擇分支

- 選取步驟，用**上移**、**下移**或 Alt+↑、Alt+↓ 調整顯示順序。何時可以開始只看列出的前置步驟。
  步驟重新命名後，相關引用會一起更新。
- **複製**沿用所選步驟的要求。**分割**建立一個後續步驟，並讓依賴原步驟的工作改為等待這個新步驟。
  移除前置步驟之前，先核對受影響的項目。
- 範圍使用 `src/` 或 `!src/config.py` 等專案相對路徑。目錄以 `/` 結尾，`!` 開頭代表不得修改。
  在 YAML 中請把保護路徑加上引號。不能使用連結或專案外路徑。尚不存在的檔案可以列為預計新增。
- 僅目標和判準能用 <code>&#123;&#123;input.id&#125;&#125;</code> 引用已宣告的輸入。重新命名時會更新引用。
  刪除欄位後，須先處理剩下的引用才能保存。
- 相同組態代號共用一份本機設定。順序檢查每行填一個完整 pytest 節點，保留重複項目，目標位置從 1 起算。
- 加入另一份流程時，會把它展開為一般步驟。用 **ID 前綴（選填）**區別步驟、輸入和組態代號。
  相同 ID 必須先處理。只要部分分支時，選取適用的步驟及其前置條件。
  確定要改變要求才勾選**移除這次未匯入的前置條件**，逐一核對將移除的關係。匯入時不執行運算式或子流程。

## 分享前核對

來源改變後，原有預覽會失效。按**復原匯入**可回到第一次匯入前的草稿，再重新選取來源。
這會一併捨棄匯入後所做的編輯。
分享前請檢查 JSON 內的自由文字。程式無法辨認所有機密資訊。
來源路徑、輸入值、報告、權限、接收者和實際程式設定都不會匯出。SHA-256 用來辨識內容，不能證明作者身分。

每批最多 16 份 UTF-8 來源，每份最多 256 KiB，合計 1 MiB，開頭可有一個 BOM。
JSON 與 YAML 最多 16 層，不接受重複鍵。YAML 只接受單一文件，不能使用自訂標籤、指示詞、錨點、別名或合併鍵。
一份定義最多 256 KiB，可有 16 個輸入和 64 個步驟。每步最多 16 個前置步驟。
每份交辦最多 32 條範圍和 32 項判準。順序檢查最多 50 個節點。超限時請拆成較小的流程。
