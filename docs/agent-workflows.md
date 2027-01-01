---
title: Agent workflows
nav_order: 14.1
---

# Work with agents using your own workflow

[繁體中文](zh-TW/agent-workflows.md) · [Import sources](workflow-import.md) · [Local checks](workflow-checks.md) · [Format and examples](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/format.md)

Open **Agents › Workflows** or **Tools › Agent Workflows…**. If you already have review comments or failed tests, choose **Use workflow…** in Review or in the handoff draft. A template describes reusable work. Each run has its own progress. You choose a recipient and confirm the draft before any text reaches a terminal. You can still read and edit it there before pressing Enter.

## Pick a starting point

| What you have | Where to start |
| --- | --- |
| A checklist and no agent session | [Paste two Markdown items](workflow-import.md#preview-a-checklist-without-an-agent). You can stop at the preview. |
| A review comment or a failed test | [Choose the review items](review.md#hand-your-comments-back) or [add failures to a draft](run-debug-test.md#test). Choose **Use workflow…** and [start from the draft](#start-from-a-draft). |
| A template you want to keep in Git | [Write a YAML template](workflow-import.md#write-a-reusable-template) and bind its checks on each computer. |
| A project with its own instructions and checks | [Combine sources](workflow-import.md#combine-a-checklist-instructions-and-tests). Assign each check to a local configuration before running it. |
| A saved run | [Reopen it in History](#change-owners-pause-or-reopen). The last attempt may need your attention. |

For the refund examples, create the [practice worktrees](collaboration-ai.md#practice-with-three-worktrees).
Open `integration` as the project and create a [local pytest configuration](run-debug-test.md#run-configurations)
for `test_order.py`. Choose the starting point that fits the exercise.

- **Independent review** works on a saved fix. In the default exercise, bring both edits to `billing.py`
  from `cache` into `integration` and save. The two original tests should now pass. The reviewer leaves the files unchanged.
- **Two assignments** start in a fresh `integration` tree. [Reproduce the failure](workflow-checks.md#reproduce-the-refund-failure)
  before bringing in any changes. Use `--for-agents` when creating the exercise if you want the two agents
  to write their own changes.

## Start with an independent review

1. Choose **Templates › Import…** and open [the refund review](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/review.workflow.json). Select the items to include, continue to the editor and review the definition. You can also choose **New…**, start **From draft…**, or [combine instructions, checklists and existing tests](workflow-import.md).
2. Save a personal template and choose **Preview run**. For `focus`, enter a situation such as “two customers making consecutive purchases”. Select `tests` and bind `refund-tests` to a full local test configuration under **Local checks**. Review the program, arguments and environment before running it.
3. Choose **Start…** and check the project and saved version. This creates the progress record. Select `review` and prepare the handoff. If a draft exists, choose the one assignment that may receive its selected content. Check the scope, criteria and recipient. A reviewer must be independent of the author and must leave files unchanged.
4. Use the [handoff draft](collaboration-ai.md#prepare-a-handoff) to make a checkpoint and paste the instructions. Check the terminal before pressing Enter. The agent inbox leads back to the relevant turn and outstanding work. Use **Request changes…** to reopen a step, then review the proposed follow-up before deciding whether to send it.
5. Verify the receipt, open comments and current version. Confirm prerequisites in the work plan where required. Check each requirement you have verified. Once `tests` becomes available, preview and start the full check. When all steps are verified, choose **Accept this version…**. Acceptance rechecks the evidence. Committing, pushing and publishing are separate actions.

In **Current run**, select a step with the arrow keys and use Tab to move between controls. Press Return or Enter to open the selected step. In a narrow window, Alt+Left takes you back to the list. You can also use **Details** and **Back**. **Requirements** shows missing evidence. **Attempts** shows times, results, versions and IDs. Use **Actions** for other ways to proceed. A step waits for every prerequisite. Ordered tests also support recording a failure before work begins.

## Start from a draft

Choose **Use workflow…** in Review or the handoff draft. Select **From draft…** to turn the selected work
into a reusable definition. If you are already working on one assignment or a reply, finish or clear that draft first.

**From draft…** proposes an independent review when the draft has no explicit edit scope. Check the suggested project paths and fill in missing ones. Selected failures add a full check after the handoff. Bind the `tests` slot before starting. The reusable template includes the goal and criteria you choose to save. Remove private details before sharing it. Selected excerpts and failure output stay in the draft.

## Bring two changes back to the integration window

Use the [three-worktree exercise](collaboration-ai.md#practice-with-three-worktrees) and the [refund workflow](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/refund.workflow.yaml). Keep the run open in the integration window and use separate windows for the two sources.

1. Bind `refund-tests` in the integration window and start the run. [Reproduce the failure](workflow-checks.md#reproduce-the-refund-failure) by matching nodes, running the comparisons and recording the original failing order.
2. In **Actions › Prepare assignments…**, select `cache` and `regression`. Check who can change `billing.py` and who can change `test_order.py`. A leading `!` protects a path. Use the work plan to resolve overlaps by assigning one editor or agreeing on an available order.
3. Choose **Share handoff draft…** for each assignment. Inspect the actual text and paths. Select `reproduce` to include the test order. Save the handoff and the order as two new files. A file export has no local paste receipt. Give each recipient only the intended files.
4. In each receiving window, use **Handoff files and replies…** to check the source, paths and outstanding items. [Match the test order](collaboration-ai.md#share-a-pytest-order-with-another-agent) if needed. Pick a local recipient or do the work yourself. Save a reply for the integrator. Keep the original when sending a correction.
5. In the integration window, select the original step and choose **Match a reply file…**. Compare up to eight replies per handoff. For questions, blocked items, uncertain versions or disagreements, use **Compare replies…** and record what you verified and why. An empty reason leaves that item open. External replies are evidence to investigate. After **Take over locally…**, confirm the assignment and verify each requirement yourself.
6. Use **Compare worktrees…** to inspect both changes. Select ranges, preview, adopt and save. You can undo edits in the editor. Refresh the comparison and send it for integration review. Include the relevant changes from both sources and resolve pending items. Recheck the affected assignments and `adopt` on the saved version. Rerun the original order, run the full configuration and review changes to test sources. The integrator makes the final decision.

If a source changes before acceptance, refresh the comparison and review the affected ranges and downstream work. After saving changes to the destination, verify the new version. Earlier replies and attempts remain useful for tracing the work without sending the same handoff again.

## Change owners, pause or reopen

| Situation | What to do |
| --- | --- |
| More than five assignments | Select up to five per stage. Review the local links that **Finish this stage…** will release before preparing the rest. Verified work carries forward while its evidence remains valid. |
| Someone else will finish part of the work | Use **Work plan and reassignment…** to select unfinished items. Keep the scope, role, criteria and test links. If the work itself changes, save a new workflow version. |
| You need a break | **Pause** blocks subsequent actions. **Cancel run…** offers to stop the local check or let it finish. Existing edits, external agents and work already delivered stay in place. |
| Another window owns the run | You can inspect it read-only. The writer uses **Close this run**, then the next owner reopens it from **History**. Closing only the workflow window keeps the run loaded. |
| You reopened the project | Select the run in **History**, reenter inputs and rebind local checks and files. If a template is missing, use **Locate original version…** and choose a definition with the same ID and content version. |
| A paste, check or export has an uncertain outcome | Inspect the original terminal, report or output file. For a save error, use **Retry saving the result**. After reopening, use **Check uncertain action…** to mark it unverified. There is no automatic resend. |
| A reply moved or needs replacement | Match the same content at its new location. To replace old links, use **Compare replies… › Clear links…**, then select the original handoff and applicable replies. Files stay on disk. |
| You no longer need the history | Release active assignments. Choose **Delete progress…** and check the run ID and attempt count. Templates, project files, external handoffs and receipts remain available. |

## Choose what to share

| Material | What leaves the window |
| --- | --- |
| Reusable steps | Use **More › Export JSON…** in Templates or turn selected steps from a run into a template. Review every string and relative path in the preview. The export omits actual input values, recipients, local configurations and results. |
| A specific handoff | **Share handoff draft…** may include expanded goals, criteria and test nodes. Remove sensitive text and decide who can access the files. |
| Status of a single step | [Share over MCP](collaboration-ai.md#share-one-workflow-step) exposes only the selected summary. All MCP clients that can read the project and use the same settings can see it. Close the sharing window to revoke access. Client reports cannot approve work. |

Choose **Team folder…** and select the folder that directly contains the definitions. The list includes files ending in
`.workflow.json`, `.workflow.yml` or `.workflow.yaml`. It skips symbolic links and subfolders.
Use **Import…** for a checklist or a file with a different name.

When importing the same ID again, compare incoming changes with your edits and the common base when available. **Compare or restore…** lets you revisit an earlier version. Existing runs keep their original version. Personal templates, source summaries and run records live under `workflows` in the local settings directory. Progress records exclude input values, terminal contents and debugger values.
