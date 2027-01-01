---
title: Import a workflow
nav_order: 14.2
---

# Bring your own workflow

[繁體中文](zh-TW/workflow-import.md) · [Work with agents](agent-workflows.md) · [Workflow format](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/format.md)

Use the workflow library in **Agents** to import a file or start a blank draft. In an existing draft,
choose **Add sources…** to combine selected items with your work. Opening a project never searches for
these files. Importing and previewing do not run programs, contact agents or change project files.

## Try a complete workflow

1. Choose **Open files…** and open [review.workflow.json](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/review.workflow.json).
2. Select a row to see the original line, its destination and any conversion notes. Choose
   **Select available items**, check the draft, then **Continue to editor**. The review step depends on
   no earlier step. The test step waits for that review.
3. In **Inputs**, check the label for `focus`. It declares what to ask for at the start of a run.
   Keep actual answers out of the template.
4. Choose **Review definition**. Check the proposed stages, any missing paths, the local configuration
   slots and the JSON. Choose **Use definition** to return the draft to the library. **Cancel** abandons
   the entire edit.

To see two independent handoffs followed by integration and ordered tests, open
[refund.workflow.yaml](https://github.com/lightweight-editor/JEditorNative/blob/dev/plans/agent-workflows/refund.workflow.yaml). The preview shows work that could
proceed together. You still select each recipient, local configuration and action.

## Select only what belongs in the draft

Use **Open files…** for one or several local files. **Paste text…** opens a separate text field.
Specify the type for a command line, an unusual filename or a list whose structure is ambiguous.
The source menu switches files without resetting your selections. Filter by section, array field,
status or text. Press Space on an item to include or exclude it. In a narrow window, the list moves
to its own tab.

| Source | What you can take |
| --- | --- |
| Portable JSON or YAML | Steps, declared inputs, roles, scopes, criteria, dependencies and check requirements. A file declaring `format` must satisfy `jeditor-workflow/1`. Unknown fields or versions stop import. |
| Markdown | Headings and list entries become manual steps. An existing check mark has no effect on a new run. |
| Other JSON or YAML | Choose text rows or a field such as `tasks[].title`. Commands and conditions require a separate decision. |
| `SKILL.md`, `AGENTS.md` and project instructions | Check the source folder and section. Select individual clauses or a whole visible group. Append text to a goal or add a criterion on a handoff. Front matter, links, fenced code and tool lists stay in the source. |
| Scripts and **CLI command** | Name the purpose of a local check. A script can use its filename. A pasted command needs a separate description. No program, arguments or environment are imported. |
| CI | Static names under `jobs.<id>.steps` become local check requests. Static job `needs` refer to selected checks from those prerequisite jobs. CI step order alone adds no dependency. Review conditions, matrices, runners, actions, permissions, commands and artifacts separately. |
| **JUnit XML report** | Select a check as the destination. Local notes record the original step position and counts of cases, failures and skips. Case names, output and test results stay out of the definition. Run the local check for evidence. |

**Needs a decision** marks items that require interpretation. Rewrite one as a manual step or leave
it out and confirm the omissions. Compare possible duplicate or conflicting instructions yourself.
The wording checks can only flag some common patterns. **Reference only** items cannot become steps.
Changing a selection or its mapping clears the previous confirmation.

## Combine a checklist, instructions and tests

Paste this as Markdown and select the two list items.

```markdown
- [x] Check the scope of the documentation change
- [ ] Review all three README files
```

Set their IDs to `scope` and `review`. Set the second item's **Use as** to **Review · read only**.
Leave **Chain list items in the order selected** on to make `review` depend on `scope`.
Add a project instruction with **Add criterion** and choose `review` as its destination.
From [linux.yml](https://github.com/lightweight-editor/JEditorNative/blob/dev/.github/workflows/linux.yml), select **Python tests**. Paste an existing
translation check separately as **CLI command** and describe its purpose.

Review the local substitutions, then open the editor. Set the workflow ID and name. On the review
step enter one project path per line. Set each of the two checks to wait for `review` and choose
**Full test run** for the Python tests. Only the two explicitly selected list items were chained.
The two checks can now start independently after review.

## Edit a workflow or combine branches

- Move a step with **Move up**, **Move down** or Alt+Up and Alt+Down in the list. The order controls
  presentation. Only the listed prerequisites block progress. Rename a step to update its references.
- **Duplicate** copies its requirements. **Split** inserts a new follow-up step and redirects dependent
  steps to it. Review affected steps before deleting a prerequisite.
- Use project-relative paths such as `src/` and `!src/config.py`. A trailing slash marks a directory.
  An initial `!` protects a path. Quote protected paths in YAML. Links and paths outside the project
  are rejected. A missing path can describe planned work.
- Only goals and criteria may reference a declared `{{input.id}}`. Renaming an input updates its
  references. Changing or removing a declaration cannot leave unresolved references in a saved definition.
- A common slot ID shares a local configuration. Ordered checks take one full pytest node per line.
  Preserve repeated nodes and select the target by its position, starting at 1.
- Add another workflow to expand it into ordinary steps. Use an **Optional ID prefix** to distinguish
  its steps, inputs and slots. Conflicting IDs require a decision. To select a branch, include just the
  applicable steps and their prerequisites. To deliberately change the requirements, choose
  **Drop prerequisites excluded from this import** and review every missing link. No expression or
  reusable workflow executes during import.

## Review before sharing

A changed source invalidates the previous preview. Choose **Undo imports** to restore the draft
from before the first import, then reselect the files. This also discards later edits.
Review the exported JSON for private text. Credential detection is a precaution and cannot find every
secret. Source paths, actual inputs, reports, permissions, recipients and program bindings are excluded.
The SHA-256 value identifies content. It does not establish authorship.

A batch can contain 16 UTF-8 sources of up to 256 KiB each, 1 MiB in total. A single leading BOM is
allowed. JSON and YAML have a 16-level nesting limit and reject duplicate keys. YAML accepts a single
document without custom tags, directives, anchors, aliases or merge keys. A definition can occupy
256 KiB and include 16 inputs, 64 steps and 16 prerequisites per step. Each handoff accepts 32 paths
and 32 criteria. Each ordered check accepts 50 nodes. Split oversized inputs into smaller workflows.
