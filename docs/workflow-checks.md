---
title: Workflow checks
nav_order: 14.3
---

# Verify a workflow on this computer

[繁體中文](zh-TW/workflow-checks.md) · [Agent workflows](agent-workflows.md) · [Import sources](workflow-import.md)

Select a check in the workflow window. A slot such as `refund-tests` lets several steps use the same local configuration. An imported slot starts empty, even if the project has a configuration with a matching name.

1. Choose a [run configuration](run-debug-test.md#run-configurations). Use **Edit configurations…** to create or change one. For a `local` step you can also select **Local program** and enter the executable, arguments and working directory separately.
2. Choose the check action and select **Preview**. Review the numbered commands, including every before-launch task, the working directories, arguments and environment variable names. The preview hides environment values and masks common credential options. Keep secrets out of names and arguments. Local programs can write files, print sensitive data and use the network.
3. Save any edits, then select **Confirm and run**. Each run needs a new preview and confirmation. The editor saves the attempt before starting any command. A failed prerequisite stops the chain.
4. Review the result and saved version. For tests, choose a session number and **Open report** to return to the Tests panel or the recorded trial.

| Step mode | What counts |
| --- | --- |
| `local` | Every command exits with code 0. The saved version stays the same. This proves only the local command succeeded. |
| `full` | A complete local test configuration finishes with code 0 and a nonempty report. Every case passes. A filtered rerun, skipped case or imported report cannot satisfy this check. |
| `ordered` | A local pytest report identifies the requested cases. The target fails in the original order before the fix. The same order and full configuration then pass on the current version. Review changed tests, fixtures and counterexamples. |

Use a local project. Keep scripts, environment files and working directories inside it. For a full run choose a test directory, file or the default discovery scope. Remove case selectors such as `-k` or `file.py::test_x`. A remote configuration, shell command, ambiguous task name or before-launch cycle blocks execution.

The saved version follows the project checkpoint. The editor also compares the executable, directly referenced scripts, local Python module entry points, environment files and matched pytest files. Keep other dependencies under version control. A check cannot establish the state of an external service or every installed library.

## Reproduce the refund failure

Use the [three-worktree exercise](collaboration-ai.md#practice-with-three-worktrees) and the [refund workflow](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/refund.workflow.yaml). Open the original `integration` project. Select `reproduce` and bind `refund-tests` to local pytest with `test_order.py` as its target. Preview and confirm each action below.

1. **Match nodes with a full local run** collects a report before the handoff. A failure is expected. The editor finds each requested node in this report. It preserves duplicate occurrences and the target position.
2. **Run target alone** and **Run target first** are optional comparisons. Both should pass in this exercise.
3. **Record failure before the fix** runs `test_currency` followed by `test_refund[demo-17]`. Verify the recorded failure is at the refund step. Keep the Tests tab and the [trial](run-debug-test.md#reproduce-a-failure-in-order) available.
4. Complete the handoffs and integration review. Save the changes to `billing.py` and `test_order.py`. Choose **Rerun the original order**, then **Run full configuration**. Expect two passing cases in the ordered trial and three in the full configuration. If you kept the optional `test_local`, the full run has four cases.
5. Read the changes to the test file and inspect any counterexample. Choose **Confirm review**. The workflow can now check the evidence during final acceptance. A person still makes the acceptance decision.

## Resume or repeat a check

- Pausing prevents the next command from starting. **Cancel** stops this check. It cannot undo filesystem changes already made by a command.
- If you change the slot, review the dependent steps again. An edit to the configuration, before-launch tasks or script requires a new preview. After a change to the ordered configuration, match the local nodes again.
- A newer failure in the same order requires another ordered trial and full run. Removing the failed trial does not restore an older pass.
- If the same local command fails in another Tests tab, open the counterexample and run the full configuration again from this step. Closing that tab or obtaining an independent pass cannot clear the failure.
- A changed or unavailable report, an unsaved editor or a project switch blocks verification. Reopen the project, reselect local bindings and collect fresh evidence as needed. A saved attempt or report number alone cannot prove the current version passed.
