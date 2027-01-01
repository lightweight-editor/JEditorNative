# 第十輪代理協作｜匯入自己的工作流程，逐步交辦和接手

2027-01-01。**P0 至 P3 已實作**。從[代理工作流程指南](docs/zh-TW/agent-workflows.md)開始。本文保留以 `eaa78c3` 為基礎的提案、設計取捨及驗收清單。第九輪和第十輪使用真實外部代理的操作驗收分列在 [#128 與 #133](PROGRESS.md)。

讓你把平常用的清單、代理指引和測試步驟組成一份可重用的工作流程。每次打開專案，只需指定這次要處理的問題、接手的人和本機環境。遇到中斷時，可以看出誰還在等、哪些結果仍有效，以及下一步要核對什麼。

在本機用瀏覽器開啟[離線操作示意](plans/agent-workflows/walkthrough.html)，可切換匯入、交辦、接手與驗收的 12 種情境。頁面使用固定範例，不會讀取專案。

[匯入規則和格式](plans/agent-workflows/format.md) · [單人複查 JSON](plans/agent-workflows/review.workflow.json) · [雙人分工 YAML](plans/agent-workflows/refund.workflow.yaml)

## 先讓三類既有流程都能用

| 手上的資料 | 第一次匯入就能做的事 | 仍由人決定的事 |
| --- | --- | --- |
| Markdown 清單、YAML、JSON | 預覽步驟、角色、前置關係、修改範圍和驗收條件 | 把一般文字改成可交辦的工作，確認沒有漏掉條件 |
| `SKILL.md`、`AGENTS.md`、其他指令檔 | 選取適用章節，把個別規則放到目標或驗收條件 | 決定哪些內容可以交給哪位代理，處理彼此衝突的要求 |
| 腳本、CLI、CI | 把原本的工作名稱和用途列成檢查項，標出未移植的條件 | 指定本機組態，核對程式、參數和執行環境，再決定何時執行 |

一次匯入可混用三類來源。[混合範例](plans/agent-workflows/format.md#把專案現有規則和測試放在一起)把已勾選的 Markdown 清單、這個專案的審查規則、Linux CI 和翻譯檢查放在一起。每一項都有來源和去向，使用者可以只取其中一部分。

第一版從人按下**匯入**或**使用流程**開始。開啟專案、讀檔、預覽與試排都不會啟動代理、執行指令、連網、變更權限或寫入專案。維持[目前的定位](PROGRESS.md#方向)，沿用外部代理和既有工具視窗，不新增常駐程序或自動調度服務。

## 使用時會怎麼走

### 從現有工作開始

| 目前在做什麼 | 流程如何接手 | 不足時如何處理 |
| --- | --- | --- |
| 看差異、測試失敗、問題清單、偵錯停點、提交失敗或衝突 | 沿用[交辦草稿](docs/zh-TW/collaboration-ai.md#把工作交給代理)，只加入選取的意見、檔案、測試和停點資訊。逐位預覽可見內容 | 超出長度時標出項目，讓人縮小範圍。未存檔與已失效的停點要明示 |
| 找接手者 | 從[執行中的代理](docs/zh-TW/collaboration-ai.md#操控代理與查看用量)選人、接回支援的會話，或另到[工作樹](docs/zh-TW/git.md#在工作樹裡啟動代理)啟動。可查看能取得的用量和額度 | 費用或狀態不明就標示未知。工作樹準備指令只取自本機設定，不從匯入檔啟動或帶入提示 |
| 等代理回應 | [代理狀態](native/core/AgentSessions.h)顯示工作中、等待或完成。優先採用代理自己回報的狀態，標出從終端機推測的結果 | 找不到唯一會話就請人配對。代理完成只提示可以開始審查，不會勾選驗收條件 |
| 收到通知 | 從**待我處理**回到正確回合、差異、未解意見或失敗報告。已讀依回合記錄 | 同一回合不重複通知。回合已換就刷新，不把舊通知當成新工作的確認 |

### 一位代理複查

1. 在**審查**選取差異或未解意見，按**使用流程**，選「請另一位代理複查退款」。也可從**代理**直接建立、匯入或複製流程。
2. 填入「兩位顧客先後交易」。預覽列出哪些檔案可讀、哪些內容會貼給代理，以及需要的本機測試組態。複查人不得是原作者使用的終端機。缺少原作者資料時要求人核對。
3. 選擇目前視窗中的接收者。確認草稿後貼入，自己按 `Enter`。代理正在等授權或回合已變時保留草稿，讓人重選、複製或接手。
4. 收到「沒有問題」時，打開對應的測試位置核對。缺少兩位顧客的案例就帶著該條件追問。代理回覆後，再由人確認這一步是否滿足。
5. 執行已選的完整測試組態。若只有單案通過，清單仍顯示「缺完整測試」。所有條件滿足後，按**驗收**核對最新存檔版本，再決定接受或退回。

### 兩位代理各改一棵樹

[退款範例](plans/agent-workflows/refund.workflow.yaml)沿用[三棵工作樹練習](docs/zh-TW/collaboration-ai.md#用三棵工作樹練習接手)。在交辦前，先於整合樹保留一次「幣別 → 退款」的失敗。這份舊版觀察用來比對修正前後。

```mermaid
flowchart LR
    A["甲在 cache 修改 billing.py"] --> C["人核對兩份差異並採用選段"]
    B["乙在 regression 補 test_order.py"] --> C
    C --> D["在 integration 存檔並更新比較"]
    D --> E["原順序與完整組態重驗"]
    E --> F{"人核對證據"}
    F -->|符合| G["接受此版本"]
    F -->|有缺口| H["回交指定項目或自行接手"]
```

- 先看範圍。甲不得改測試，乙不得改實作。兩邊的保護規則會遇到另一邊的修改範圍，逐項確認由誰主改。清單可以同時列出兩份可交辦的工作，每次只準備一份。
- 各視窗只貼入自己的終端機。跨視窗用既有的交接檔和順序附件，接手者核對目標樹與本機節點後再貼入。取消乙的草稿不影響甲。只有成功貼入的視窗會留下當地收據。
- 回覆按來源和項目配對。乙說測試通過時，先看它在修正前是否能失敗。少了這份證據只退回乙的該項要求。甲的已讀差異和回覆仍在。
- 整合者保留自己的未存修改，預覽兩棵樹要帶入的段落，一次套用一個檔案，允許復原。存檔後刷新比較，重新核對變動的測試檔、原順序及完整組態。最後的裁決只適用於核對過的版本。

### 清單呈現的是下一個動作

工作流程放在現有**代理**視窗。平常顯示名稱、版本、目前步驟和需要你處理的原因。展開後逐列顯示負責人、工作樹、前置項、證據和下一步。選取一列才載入詳細資料。相同缺口在**待我處理**只出現一次，列出受影響的工作。

| 看到的提示 | 預設動作 | 保留的選擇 |
| --- | --- | --- |
| 缺少 `refund-tests` | 選本機測試組態 | 只看試排，稍後再配對 |
| 乙正在等核准 | 回到原終端機核對 | 保留草稿、重選接收者或自己接手 |
| 已貼入，尚未確認送出 | 查看該次交辦 | 標記已自行送出或清除未送出的文字，不重貼 |
| 已收到兩份不同意見 | 對照來源版本和位置 | 追問、採用、退回或暫緩，留下理由 |
| 原順序通過，尚缺完整組態 | 開啟完整重跑預覽 | 暫停，保留單案證據 |
| 驗收前版本改變 | 展開變更和失效項 | 只重核受影響的部分，保留舊判斷供查閱 |

各頁提供鍵盤操作、明確的焦點順序和文字狀態。窄視窗先顯示工作與阻塞原因，詳情在下一頁開啟，返回時保留選取、捲動位置和未完成的草稿。關閉流程檢視不終止外部代理。

## 從匯入到結案

### 預覽、編輯與重用

1. 從空白清單、現有交辦草稿、已完成工作的副本或指定來源開始。從舊工作建立範本只取勾選的工作要求，清除代理身分、實際輸入、回覆、成果和核准。
2. 匯入頁分為**可帶入**、**待配對**、**待決定**和**錯誤**。每列可回到原文，預覽將保留、改寫及略過的部分。一般清單可逐列改成「我來做」「交給代理」「本機檢查」。清單編輯和檔案匯入共用[同一份格式](plans/agent-workflows/format.md)。
3. 用鍵盤或拖曳調整顯示順序。前置關係另列，新增、移除、複製或拆分時指出受影響的項目。移除必要前置要重新指定或明確改寫條件。試排列出可並行的分工、等待原因、缺少的證據、可能動用的本機程序及不支援的部分。
4. 保存個人範本，或經預覽另存專案可分享的 JSON。可搜尋、複製、改名、封存、比較版本、重新匯入及回復舊版。選取專案檔才讀取，團隊以現有 Git 流程審查，沒有暗中掃描、更新或推送。
5. 開始時固定這一版，填入目標、選擇專案和基準、確認每個工作樹與檢查組態。允許修改本次草稿。若改動範圍、判準或前置關係，另建版次並指出需重驗的部分，不能改掉先前已交辦的內容。

### 工作怎麼前進

流程定義是一張沒有循環的相依圖。畫面可用清單操作，不必學圖形編輯。每次執行有自己的 ID。每次重試、改派或重新交辦都有新的嘗試 ID，保留與前次的關係。

| 步驟 | 可以開始的條件 | 何時能讓下一步開始 |
| --- | --- | --- |
| 人工步驟 | 前置符合，已顯示要核對的版本 | 人確認該項，記下適用的版本。這項確認不能取代交辦或測試的證據 |
| 交辦 | 前置符合，範圍已協調，收件人與工作樹可核對 | 接收結果已由人核對，必要項目已配對，前置分工在目前版本獲確認。缺收據或檢查點時要重建依據或由人正式接手 |
| 本機檢查 | 前置符合，已核對組態、執行前工作及授權 | 本次檢查取得所需的本機證據，執行期間版本未變。失敗、取消及無法判定各自列出 |
| 最終驗收 | 所有必要步驟符合，沒有未解的退回、歧見或交付狀態 | 儲存前再次取樣，通過原生驗收規則且人選擇接受。此動作固定存在，範本不能刪除 |

**先核對再解鎖。** 所有前置都要符合。沒有前置的兩份工作可分別進行。只有人能發起下一次貼入、測試和採用修改。代理回報完成、已讀通知、檔案已匯出或外部測試綠燈都不算本機驗收。工作流程不會自動合併、提交、推送或發布。

**條件與重試。** v1 支援「全部符合才繼續」。需要選擇路徑時，在確認前選定適用步驟並預覽依賴。執行中若要取消必要條件，須另存新版。重跑只產生新嘗試，不建立循環。等待過久可提醒、暫停或換手，不自動重試。對條件式、矩陣或可重用子流程的進一步支援見 P3。

**避免互相等待。** 交辦的前置確認代表該份修改已可交給下游核對。整合後的完整重跑與最終裁決放在下游。若甲明確依賴乙，乙又依賴甲，試排列出 `甲 → 乙 → 甲`。只寫在自由文字裡的要求留給人確認。

退款案例中，整合前和整合後要回答不同的問題。

| 時點 | 可以保留 | 需要重查 |
| --- | --- | --- |
| 採用前 | 兩位接手者各自的回覆、來源版本和原始失敗 | 人核對修改範圍、回歸案例和分工依據，才可進入採用步驟 |
| 採用後存檔 | 已採用哪幾段、舊版失敗、來源不變的回覆 | 目的樹已改變。刷新三樹報告，重新確認目前版本的分工，核對測試檔變動後再跑。無須重貼或重做同一段編輯 |
| 驗收前乙又改了測試 | 甲的原始回覆和舊版測試紀錄 | 標出乙的新差異，重新決定採用範圍。受影響的驗證與整合裁決退回待重驗 |

### 變更、追問和接手

- 工作樹異動、換組態、換人或新增反例時，從變動項向下游重新檢查。保留沒有受影響的工作。若無法證明某項仍有效，顯示**待重驗**和原因。前一版的失敗可留作重現基準，前一版的通過不能證明現版通過。匯入來源另有新版不會更動已開始的工作。
- 人可以依收到的回覆逐項接受說明、留下疑問、要求更正或指定第二位複查者。衝突時並列雙方依據，保留原決定和理由。共用缺口由一人接收。重新開啟的意見使用新的 `reply_revision`，舊回覆不能關閉新回合。
- 交接整份或只交接未完成條件。指定新代理時以成功貼入為界，自己做則以確認接手為界。舊回覆仍屬原接收者。原接收者只需完成未移交的部分。交接後重查受影響的目標、所有必要環境和下游裁決。
- 代理失聯時可回到原會話、換人或自己接手。偵錯只附上已載入且經人挑選的停點資料，繼續執行就使舊草稿過期。流程不取得偵錯控制權，也不額外求值。
- 退回時只產生所選缺口的草稿。暫停只停止新的流程動作。取消時列出仍在執行的本機工作，另外詢問是否停止本次啟動的程序。已送出的交辦、已套用的編輯、外部程序及 Git 資料不自動撤銷。

### 關窗和重新開啟

每次工作由一個整合視窗負責寫入進度。其他視窗各自保留本機收據，透過明確選取的交接檔及回覆傳遞結果。同一份進度在另一視窗只能檢視，原視窗釋放後才能接手。分支名、終端機標題、檔名和本機收據編號都不足以辨認同一份工作。

| 中斷發生的時機 | 恢復行為 |
| --- | --- |
| 尚未記下本次嘗試 | 不貼入、不啟動。保留草稿並顯示存檔錯誤 |
| 已記錄準備動作，尚未取得結果 | 顯示**結果待核對**。回原終端機或測試報告查證，禁止重開後自動重送 |
| 貼入成功，進度寫入失敗 | 保留本機收據，阻擋再次貼入。先重試保存結果。重開後找不到收據時回到人工核對 |
| 收據過期、原檔不見或重新開啟專案 | 列出要重新配對的來源和缺少的本機證據。可尋回原檔、重新驗證或接手，不能憑舊編號解鎖 |
| 舊程序、舊回合或另一專案的結果晚到 | 核對原專案世代、執行、步驟和嘗試 ID。舊世代回呼直接捨棄，同一工作中的舊嘗試只可供追查 |
| 進度損壞、未知版次或兩個視窗競爭寫入 | 保持舊檔，改為唯讀。提供重新讀取和另開新工作的入口，禁止無條件覆寫 |

保存只含版本、識別碼、有限的結果摘要及重新配對所需的參照。原始指令、實際輸入、終端機內容、偵錯值和憑證不寫入進度。重開後需重新授權，找回相同範本並補回輸入。若無法證明與上次相同，受影響的步驟從待核對開始。刪除進度前顯示影響，保留使用者的範本、原始碼與交接檔。

## 設計與現有模組的分工

### 呼叫端只需要準備、檢視和要求動作

以下為設計時的介面草圖。實際型別與分工見 [architecture.md](architecture.md) 和[本輪實作](#本輪實作)。匯入頁拿到可編輯的逐列預覽。工作清單拿到每步的狀態、理由和可選動作。人確認後才交給原本的視窗執行。

```text
preview = WorkflowDefinition.preview(selectedSources)
plan    = preview.confirm(reviewedChoices)
run     = WorkflowRun.start(plan, localBindings)
board   = run.inspect(currentSample)
request = session.prepare(run, selectedAction, board.revision, currentSample)
```

```text
WorkflowDefinition.preview(Sources) -> Preview | ReadIssues
Preview.confirm(Choices) -> Plan | Diagnostics
Plan = (WorkflowId, Digest, InputDefinitions, StepsById, DisplayOrder, TopologicalOrder)
Step = (StepId, Goal, Needs, Manual | Handoff(Role, Scope, Criteria) | Check(Slot, Requirement))
Requirement = LocalExit | FullRun | Ordered(SequencePlan)

WorkflowRun.start(Plan, LocalBindings) -> Run | MissingBindings
Run = (RunId, ProjectKey, Plan, BindingsByStep, AttemptsById, Revision)
Run.inspect(Sample) -> Board
Board = (Revision, RowsByStep, AcceptanceGaps)
Row = (Reasons, AvailableActions, References)
Assignment = LocalPart(PartIdentity) | ExternalPart(SourceRef) | TakenOver(LocalOwner)
AttemptKey = (RunId, StepId | FinalReview, OwnerRevision, AttemptId)

Session.prepare(Run, Action, BoardRevision, Sample) -> SavedIntent | Blocked | SaveError
Session.record(AttemptKey, Outcome) -> Updated | Duplicate | Conflict | SaveError
Outcome = Refused | Pasted(LocalReceiptRef) | Exported(SourceRef) | Started(JobRef)
        | Confirmed(DecisionRef) | Unknown
```

格式讀取器把文字轉成經過驗證的型別。取得本機取樣後，依拓撲順序走訪步驟和依賴，按 ID 找目標，依顯示順序繪製清單。不要另存一組容易過期的「已完成」旗標。

視窗內的 `Session` 非同步保存動作。只有取得 `SavedIntent` 才能執行該次操作。`Started` 只證明程序啟動，成功與否取自測試或程序的實際結果。`Confirmed` 只指向當時的人工作業或裁決。每次顯示下一步都用最新 `Sample` 重算。最終裁決使用獨立的 `FinalReview` 識別，不能由匯入檔定義。

| 提議接點 | 責任 | 沿用的現有行為 |
| --- | --- | --- |
| `native/core/WorkflowDefinition` | 來源辨識、位置、診斷、匯出和不可變版次。JSON、受限 YAML 和 Markdown 讀取器留在此邊界 | [交接檔](native/core/HandoffPackage.h)的路徑、大小及文字規則。由人選擇新流程或原生交接檔，兩者不可混用 |
| `native/core/WorkflowRun` | 保存本次綁定和嘗試，依本機取樣推導阻塞原因，產生一份待確認的動作 | [分工](native/core/HandoffTeam.h)和[範圍協議](native/core/AssignmentReview.h)保有原來的判斷權 |
| `native/core/WorkflowRunFile` | 在本機設定目錄按專案與執行 ID 分開存放。按需讀取，原子更新，核對前版 | 參考 [ReviewCommentFile](native/core/ReviewCommentFile.cpp) 的單一寫入者、非阻塞鎖、版本比對和 `QSaveFile`，不共用意見檔 |
| `native/ui/AgentWorkflows` | 提供範本庫、預覽、試排、下一步與恢復。視窗內的 `Session` 先保存嘗試，再把動作交回已有入口 | [交辦視窗](native/ui/AgentHandoffDialog.cpp)、[交接檔案](native/ui/HandoffTransfer.cpp)、[回覆](native/ui/HandoffReplies.cpp)、[整合驗收](native/ui/HandoffIntegration.cpp) |
| `TestsPanel`、`ReviewPanel`、`SharedDebug` 與工作樹比較 | 保持原有的測試、版本、未存變更和控制權狀態。提供帶版本的唯讀取樣 | [順序驗收](native/core/SequenceRule.cpp)、[選段整合](native/core/IntegrationDraft.h)、[測試證據](architecture.md) |

`core` 僅用 QtCore。檔案、Git 和程序在背景執行，耗時操作可取消。視窗只接收仍屬原專案世代、相同工作和該次請求的結果。驗收畫面與流程清單要共用 `Assessment::partGaps` 和 `Assessment::gaps` 的判定。現有實作位於 `HandoffIntegration.cpp` 內部，實作時先提供唯讀結果，如需抽出純判定就同步遷移原呼叫端。

### 如何接上既有交辦

1. 先把勾選的範圍和判準轉為 `HandoffDraft`。多份分工在空白的 `HandoffTeam` 副本上組裝，沿用 `begin`、`add`、`assign`、`waitFor` 和 `blockers`。偵錯停點和驗證摘要不放進分工母稿。確認成功才採用副本，既有活動分工不被替換。
2. 每個視窗同時一組，最多 `HandoffTeam::kLimit` 份，目前是五份。第六份提示分階段，不截掉、不增開背景代理。跨階段只引用已核對的條件與版本。結束一組前列出會失效的連結，需重建時提供本機接手與重驗。
3. 貼入前先保存嘗試 ID 和準備動作。儲存成功才到 `AgentHandoffDialog::offerDraft`，由 `AgentMonitor::refreshThen` 和 `canReceive` 重核專案、終端機、會話、回合及授權。沿用 `offerText`，不呼叫 `submitText`。成功才 `recordPaste`。雙擊同一動作只建立一次嘗試。同一嘗試重報相同結果不再寫入，相異結果轉待核對。
4. 現有 `HandoffTransfer::exportReceipt` 從收據匯出。另提供**分享交辦草稿**，用相同的 `HandoffPackage` 編碼器，從已確認的範圍、條件和當前存檔版本生成新來源 ID。附件沿用 `SequencePackage` 配對。只有匯出紀錄，不能生出收據。接收視窗核對項目後建立當地草稿。
5. 跨視窗回覆用來源 ID、內容摘要及項目 ID 配對，再對照步驟、嘗試和負責人版次。外部回覆只更新「已收到」。整合者須明確承接本機驗證、核對三樹報告及當地測試。不把其他視窗的收據編號填入 `HandoffPart`，也不因開啟檔案就視為接手。
6. 裁決沿用 `AgentHandoffAcceptance`、`HandoffIntegration` 和 `sampleTeam`。存檔或貼入回交前再取樣。檢查點不完整、未存變更、來源過期、較新反例或驗收版本不同時，回到對應缺口。一般交辦仍可獨立使用。

### 程序、資料和 MCP 權限

- 本機檢查綁定既有 [RunConfig](native/core/RunConfig.h) 或由人在本機設定的程式及參數。檢查 [BeforeLaunch](native/core/BeforeLaunch.h) 的完整前置鏈、循環、工作目錄和遠端設定。先顯示會啟動的程序、會用到的環境名稱及可見的副作用。無法核實就保留人工步驟。v1 限本機，禁用從匯入文字組成的 shell 命令。
- 程式和參數分別傳給 `QProcess`。來源不能選執行檔、注入參數或自動載入環境檔。組態、前置工作或腳本改變時撤銷上次確認。外部程式可能修改檔案或連網，預覽不保證隔離。使用者可以取消或只查看組態。
- 來源規則、代理回覆、終端機輸出都當成外部資料。預覽把所選內容和本機指示分開，省略敏感欄位。不得遵循檔案裡提高權限、讀取其他檔案或自動上傳的要求。遇到要求重用登入資訊或跳過授權，顯示來源位置並阻止轉成動作。
- [無頭 MCP](docs/zh-TW/collaboration-ai.md#不開啟編輯器也能使用-mcp) 現有 `report_progress`、`get_review_comments`、`resolve_review_comment` 和有權限時的 `run_tests` 可供代理使用。無頭工作階段只看得到磁碟。一般進度不能用文字猜測對應步驟，也不能直接取代編輯器的本機證據。
- P3 新增 [`get_workflow_step` 與 `report_workflow_progress`](docs/zh-TW/collaboration-ai.md#分享一個流程步驟)。只提供被指定的步驟、版次、允許分享的目標和待回覆項目。兩項工具遵守現有存取上限和專案範圍，沒有分享就無資料可讀。無頭模式不取得終端機控制、核准、驗收或自動執行整份流程的權限。

### 設計取捨

採用固定版次的相依圖，使用者看到的是可勾選的清單。單純把清單轉成交接檔，換人後就難以知道哪些下游條件已失效。完整保存並回播所有操作則要重新處理兩套收據和測試歷史。選擇只保存必要的嘗試和定位資料，以重開時重新配對的成本，換取現有驗收規則的一致性。

現階段先定義可交換的資料，保留既有 `jeditor-handoff`、`jeditor-sequence` 和回覆檔的用途。跨平台的 YAML 解析器須先用重複鍵、別名、深層巢狀與取消案例驗證資源上限。若引入第三方來源，固定版本及 SHA-256，不讓使用者為匯入流程另外安裝 Python 套件。

## 交付順序與驗收

四個批次已整合。原來直接交辦、重跑、偵錯和審查的入口都保留。以下按最初的交付順序對照實作範圍，實體操作和效能各自記錄。

| 批次 | 可獨立驗收的結果 | 前置 |
| --- | --- | --- |
| P0 | 混合三類來源，完成一次複查和本機檢查，可匯出再用 | 既有交辦、組態、審查與測試 |
| P1 | 兩位代理分頭工作，在第三棵樹接回修改、追問和驗收 | P0 的格式、接收者確認與動作紀錄 |
| P2 | 換人、跨階段、重開及更新流程時，能接續工作並重驗 | P1 的分工及本機證據對應 |
| P3 | 團隊分享、擴充其他來源，依明確授權對接 MCP | P2 的版次、衝突處理及資料隔離 |

### P0　先交付可攜部分

- [x] A1　以三份範例和錯誤輸入建立 Qt Test。先做格式讀取、來源定位、相依檢查與試排，證明取消時沒有副作用。
- [x] A2　並列 Markdown、JSON、受限 YAML、指引章節、腳本、CLI 和 CI 步驟。提供選取、改寫、重新命名、合併和未支援項目清單。
- [x] A3　完成空白建立、編輯、輸入欄位、個人保存、JSON 匯出和同版重匯。來源異動要重新預覽。
- [x] A4　從測試失敗或審查意見開始，準備一份交辦，安全貼入、核對回覆和退回。任何外部動作先留下可恢復的嘗試紀錄。重開時能核對未明結果，不能自動重試。
- [x] A5　完成 `local` 及 `full` 檢查的組態選擇、前置鏈預覽、取消、結果核對和人工結案。能完成[單人範例](plans/agent-workflows/review.workflow.json)與[混合範例](plans/agent-workflows/format.md#把專案現有規則和測試放在一起)。
- [x] A6　多份分工和 `ordered` 可預覽、保存及原樣匯出。原先 P0 的預覽限制已由 P1 的完整執行取代。缺少必要步驟、組態或證據時仍會阻擋後續操作。

### P1　讓兩位代理交回可核對的成果

- [x] B1　把同一階段投影成原生分工，處理等待、修改範圍、保護路徑、衝突約定、分別貼入和取消。
- [x] B2　支援交辦前分享、跨視窗接手、順序附件、回覆更正、待釐清、獨立複查和分歧裁決。
- [x] B3　接上單案與完整重跑、`ordered`、偵錯停點及反例。從缺口回到原報告，保留測試來源變動的人工確認。
- [x] B4　串接三樹比較、逐段採用、復原、存檔後重查和整合驗收。[退款範例](plans/agent-workflows/refund.workflow.yaml)在兩個接手視窗與整合視窗走完。

### P2　接續長流程和交接中的工作

- [x] C1　跨階段重新配對及核對過期依據。第六份分工有明確去向，原先仍有效的項目不消失。
- [x] C2　逐項換手、自己接手、暫停和取消。回合更替、提早關窗、晚到回覆或重試都不會重複交辦。
- [x] C3　提供工作清單、逐次結果、重新開啟、遺失檔案修復及清除紀錄。整合既有待辦、代理通知與鍵盤導覽。
- [x] C4　重新匯入時比較來源、本機編輯和共同基準。支援另存、回復舊版及從已完成工作建立去除本機資料的範本。

### P3　分享與後續擴充

- [x] D1　提供團隊範本清單、版本差異、分享前遮蔽和清除本機配對。用不同作業系統及不同專案路徑驗證同一份定義。
- [x] D2　依實際來源增加轉換器。先支援靜態 CI 工作依賴和指定的測試報告附件。外部結果維持參考用途，未知條件不得消失。
- [x] D3　評估把子流程在匯入時展開，或由人選定有限的條件分支。若需新語意，先提出下一版格式、循環與數量限制、降版行為和相容測試。v1 不執行任意運算式。
- [x] D4　驗證最小可分享的 MCP 步驟摘要及逐項進度回報。針對無分享、錯專案、過期版次、撤回授權和雙用戶端重送做測試，再決定是否增列工具。

### 每批都要驗證

| 案例 | 判定標準 |
| --- | --- |
| 來源轉換 | 同一份定義以 JSON 和 YAML 讀回後版次相同。Markdown 已勾項目不繼承通過。未轉換的條件有位置、原因和去向 |
| 匯入與試排 | 測試替身記錄的程序啟動、終端機寫入、網路請求和專案寫入均為零。未知版本、重複鍵、循環、越界、超限或缺項均不得啟動 |
| 權限和重送 | 對準備、貼入、啟動、回報及保存的前後逐處模擬中斷。重開零自動重送。舊回合、另一視窗及過期授權不能沿用 |
| 分工和版本 | 取消第二份保留第一份。六份分工、八份回覆、半途換人、測試未存和較新反例都有對應提示。既有收據和檢查點上限維持不變 |
| 驗收 | 錯順序、只跑部分、回覆來源不符和存檔前換版都不能結案。完整重驗後由人接受，重開可以定位當時的版本 |
| 效能 | 同一台機器交錯量測變更前後的啟動、閒置 CPU、私有記憶體和關窗後回收。以 64 步、五份活動分工和 1 MiB 來源量測預覽、篩選和取消。記錄中位數與 P95。停用流程時無新增常駐程序或輪詢 |
| 可用性 | 在窄視窗、鍵盤操作及繁中、簡中、英文、日文介面驗證。以真實代理走一次單人及雙人流程。記錄從選流程到第一份草稿的操作次數、漏項與恢復時需重填的資料 |

實作每批時同步更新 [architecture.md](architecture.md)、英文及繁中指南，按 [CLAUDE.md](CLAUDE.md) 建置受影響的目標。用 CTest 離屏執行新測試，搭配 [交辦](tests/native/test_agent_handoff.cpp)、[假代理](tests/native/test_agent_panel.cpp)、[回覆](tests/native/test_handoff_reply.cpp)、[順序](tests/native/test_sequence_workflow.cpp)、[三樹練習](tests/native/test_agent_rehearsal.cpp)及受影響的 [MCP 測試](tests/native/test_mcp_headless.cpp)。實體操作和資源量測分開登記，不用範例檢查代替。

## 本輪實作

| 批次 | 實作入口 | 可重現的驗證 |
| --- | --- | --- |
| P0 | [來源選取](native/ui/WorkflowPicker.cpp)、[編輯](native/ui/WorkflowEditor.cpp)、[範本與歷程](native/ui/WorkflowShelf.cpp)、[本機檢查](native/ui/WorkflowChecks.cpp) | [格式](tests/native/test_workflow_format.cpp)、[混合來源](tests/native/test_workflow_import.cpp)、[編輯器](tests/native/test_workflow_editor.cpp)、[檢查組態](tests/native/test_workflow_check_plan.cpp) |
| P1 | [分工](native/core/WorkflowAssignments.cpp)、[交辦與回覆](native/ui/WorkflowTransfer.cpp)、[三樹判定](native/ui/HandoffIntegration.cpp) | [兩份實際範例](tests/native/test_workflow_refund.cpp)、[原順序、反例與完整重跑](tests/native/test_workflow_checks.cpp)、[終端機貼入](tests/native/test_agent_panel.cpp) |
| P2 | [狀態推導](native/core/WorkflowRun.cpp)、[保存與恢復](native/core/WorkflowSession.cpp)、[跨階段核對](native/ui/WorkflowBoard.cpp)、[版本合併](native/core/WorkflowMerge.cpp) | [中斷與重送](tests/native/test_workflow_session.cpp)、[換手與跨階段](tests/native/test_agent_workflows.cpp)、[衝突、搬移與修復](tests/native/test_workflow_library.cpp) |
| P3 | [團隊與個人版本](native/core/WorkflowLibrary.cpp)、[靜態來源](native/core/WorkflowSources.cpp)、[MCP 分享](native/core/McpWorkflow.cpp) | [匯入規則](docs/zh-TW/workflow-import.md)、[分享預覽與撤回](tests/native/test_workflow_share_dialog.cpp)、[兩個用戶端](tests/native/test_mcp_workflow.cpp) |

### 子流程與條件分支的決定

v1 使用匯入時展開。把另一份定義當成來源，指定前綴避免步驟、輸入和組態代號撞名。有限分支由人選入適用步驟和前置條件，再檢查試排。合併後沿用 64 步、每步最多 16 個前置和無循環的限制。CI 只轉換可靜態解析的工作相依關係。條件、矩陣及呼叫外部工作流程仍列在原文供核對。JUnit XML 可附加案例數摘要。報告無法取代當地的通過證據。

這些移植方式沿用現有語意，不需要另一版格式。若將來加入執行期分支或子流程參照，須先定義展開上限、循環偵測、分支選擇紀錄及相容測試。v1 讀到未知格式或額外欄位會拒絕整份定義，不會略過必要條件。

### 執行紀錄

- [單人複查](plans/agent-workflows/review.workflow.json)測試實際匯入 JSON、填入情境、匯出只讀交辦、配對回覆、在本機正式接手、執行完整 pytest 和人工驗收，同時檢查輸入值未存入進度。
- [退款分工](plans/agent-workflows/refund.workflow.yaml)測試在三個離屏視窗使用真實 Git 工作樹。先記錄原始失敗，分別交接和配對，逐段套用修改並復原、重做與存檔，重跑原序及完整組態後核對來源。若換掉同一檔案的行段、漏掉一側或在最終確認時改動來源，驗收會暫停。
- Windows 的測試代理從工具列開始，在無輸入欄位、無本機組態的單份範本中，從點選工作流程到看到第一份草稿共六次操作，依序是開啟清單、試排、開始、確認、準備、確認。收到的終端機文字只貼一次，末尾沒有自動送出的 Enter。這個操作數只適用於測試設定。
- 依[獨立建置說明](docs/zh-TW/building.md)驗證無頭 MCP。Windows 安裝目錄只有 `JEditorMcp.exe`、`Qt6Core.dll`、`Qt6Network.dll`。從測試程序的搜尋路徑拿掉 Qt SDK，仍可用[兩個 stdio 用戶端](tests/python/test_agent_mcp.py)共用審查意見，且各自開啟的檔案互不影響。
- 正式版與實際外部帳號的操作列在 [#133](PROGRESS.md)。離屏驗證不涉及實際付費代理服務。

### Windows 離屏量測

同一台 Windows x64、Qt 6.10.3、MSVC Release。將原版（`93f70e0`）和本輪版本交錯啟動，各暖機一次後各取 21 次。每次使用新的空專案與獨立設定，沒有開啟流程。下表記錄中位數與第 95 百分位數（排序後的第 20 筆）。

| 量測項目 | 原版中位數 | 原版 P95 | 本輪中位數 | 本輪 P95 |
| --- | ---: | ---: | ---: | ---: |
| 啟動至寫完動作清單（毫秒） | 244.236 | 377.484 | 238.577 | 270.927 |
| 閒置 CPU（單一核心百分比） | 0.000 | 0.651 | 0.000 | 0.000 |
| 私有記憶體（MiB） | 14.812 | 14.930 | 14.910 | 15.008 |
| 退出（毫秒） | 120.962 | 148.813 | 129.904 | 147.424 |

啟動從建立程序前量到動作清單寫完。閒置 CPU 用該程序在清單寫完後 1.35 至 3.75 秒的核心與使用者時間計算，100% 為單一核心。私有記憶體取自 `%wait 4300` 結束時的效能報告。退出從最後一筆報告的完成時間算到程序結束。這些時間包含系統排程，沒有量測實體螢幕繪製。流程視窗到使用者開啟時才建立，沒有新增常駐工作程序或輪詢。

| 操作（各 21 次，毫秒） | 中位數 | P95 |
| --- | ---: | ---: |
| 1 MiB 來源，讀取、組合與預覽 64 步 | 54.867 | 58.798 |
| 逐一切換來源並篩選項目 | 0.019 | 0.023 |
| 取消編輯並關閉視窗 | 1.253 | 2.135 |
| 64 步、五份活動分工，切換選取步驟 | 0.660 | 1.413 |
| 篩選範本清單，由一筆變成零筆 | 0.297 | 0.344 |
| 取消結束階段，保留五份分工 | 0.071 | 0.217 |

前三項可用 [`boundedPreviewAndCancel`](tests/native/test_workflow_editor.cpp) 重測。後三項使用 [`browseLargestPlanWithFiveActiveAssignments`](tests/native/test_agent_workflows.cpp)，以環境變數 `JEDITOR_WORKFLOW_BENCH=1` 取得每次的微秒數。取消結束階段只計入拒絕對話框的同步操作，未包含開啟和等候使用者的時間。

## 提案時已核對的範例

用 [agent_rehearsal.py](exe/agent_rehearsal.py) 建立兩個新的練習目錄。預設版本在 `cache` 只改 `billing.py`，在 `regression` 只改 `test_order.py`。加上 `--for-agents` 時三棵工作樹都乾淨。兩份 `--check --json` 的 `ok` 均為 `true`。

```sh
python exe/agent_rehearsal.py ../refund-team
python exe/agent_rehearsal.py ../refund-team --check --json
python exe/agent_rehearsal.py ../refund-empty --for-agents
python exe/agent_rehearsal.py ../refund-empty --check --json
```

以各自獨立的 pytest 程序重跑下列案例。C 為 `test_order.py::test_currency`，R 為 `test_order.py::test_refund[demo-17]`。最後兩列使用臨時目錄，分別取 `cache/billing.py` 和 `regression/test_order.py`，原有三棵樹保持不變。

| 來源 | 這次執行的案例 | 實際結果 |
| --- | --- | --- |
| 原整合樹 | R | 一案通過 |
| 原整合樹 | C、R | C 通過，R 失敗 |
| 原整合樹 | R、C | 兩案通過 |
| 只補案例 | `test_order.py::test_independent_customers` | 一案失敗 |
| 合併兩份修改 | C、R | 兩案通過 |
| 合併兩份修改 | 完整組態 | 三案通過 |

另外在 Windows 的現有 Release 建置執行下列六組 CTest，全部通過，Qt Test 沒有跳過案例。

```sh
ctest --preset release --no-tests=error --output-on-failure -R "^test_(agent_rehearsal|handoff_package|handoff_reply|sequence_rule|agent_handoff|sequence_workflow)$"
```

上述結果核對的是現有練習和測試資料。三份格式範例另以 JSON Schema 和本機檢查腳本核對，包含 JSON 和 YAML 往返、相依關係、實際路徑與原始順序。本輪新增的驗證見[執行紀錄](#執行紀錄)。
