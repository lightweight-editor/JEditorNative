# PyCharm feature map

This page is for people who know PyCharm. It says what exists here, what works differently and what is missing.

It is based on the source of PyCharm Community (`JetBrains/intellij-community`, commit `a07a8c3`) and on the list of commands
that the editor writes itself with `JEDITOR_DUMP_ACTIONS`.

## At a glance

| Area | In PyCharm | Here |
| --- | --- | --- |
| [Default shortcuts](#default-keymap-action-by-action) | 398 | All except one, which opens a .NET window. In a few places the same keys do something related but different. |
| [Python inspections](pycharm-inspections.md) | 114 | Live errors from the language server, 25 built-in checks, and a picker for 100 Ruff and 38 Pyright rules |
| Intentions (`Alt+Enter`) | 41 | 39, plus type annotations and import aliases |
| Refactorings | All of PyCharm's Python refactorings | The same list, with [limits](#refactoring) |
| Run configurations | Python, tests, docs, tox, shell scripts | The same, plus Django, Flask and FastAPI |
| Debugger | debugpy or pydevd | debugpy. Force Step Into and Force Step Over behave like the plain commands. |

## What works differently

| In PyCharm | Here |
| --- | --- |
| `Ctrl+Y` deletes a line | It redoes. Delete Line has no shortcut until you give it one. |
| The IDE indexes the project with its own analysis | A language server analyses it: ty, or the one you choose |
| Settings Sync uses a JetBrains account | **File › Manage IDE Settings › Settings Repository…** uses your own Git repository |
| Full Line completion uses JetBrains' model | [Line completion](collaboration-ai.md#line-completion) uses an assistant, your own code, or a model you run |
| Gateway shows a remote IDE | [Remote Development](remote.md#remote-development) mirrors the files and runs the language server on the host |
| Dev Containers open a remote IDE | [Dev Containers](remote.md#dev-containers) keep the editor here and run Python in the container |
| The remote interpreter runs everything | In a [remote project](remote.md#run-test-and-debug), runs, tests, coverage and debugging happen on the host; profiling is local |
| Web frameworks, databases, the HTTP client, Docker and JavaScript debugging need the paid features | Built in, in a simpler form; see [Tools](tools.md) |

## Limits worth knowing

### Refactoring

- Rename uses the language server. Most other refactorings use rope, and are applied only if no file changed since the preview.
- Pull Members Up and Push Members Down move ordinary Python methods between classes that can be found by name.
- Type Migration changes explicit annotations and the uses it can resolve directly.
- Converting a package to a module needs a package with one file and absolute imports.

### Navigation

- Method navigation follows explicit imports and aliases. It cannot see classes that are created or changed while the
  program runs.
- Finding the test of a function, and back, goes by the names of files and symbols.
- The **Usages** window works out reads, writes and imports from the text around a usage, so treat them as hints.
- **Endpoints** reads the source only. Routers that are created or mounted in a loop or returned by a function keep the URL
  written in their own file, and extra `@action` methods of Django REST framework view sets are not listed.
- Diagrams match base classes by name and cover up to 500 files and 300 classes.

### Sizes

| What | Limit |
| --- | --- |
| A file with completion, errors, navigation, folding and colours | 1 MiB |
| A file with spelling and injected languages | 128 KiB |
| A file that opens | 50 MiB |
| Usages in one search | 20,000 |
| Selecting single changes in a commit | 2 MiB and 2,000 changes per file |
| Comparing files | 1 MiB and 30,000 lines |
| Comparing folders | 50,000 files |
| Coverage report | 8 MiB |
| Emmet abbreviation | 256 characters and 100 elements |

## Plugins

Most of what PyCharm ships as plugins is built in: Git, GitHub, the terminal, Markdown, JSON, YAML, TOML, HTML, CSS, `.editorconfig`,
TODO, coverage, profiling, notebooks, database tools, Docker, the HTTP client, JSONPath, charts, diagrams, JavaScript debugging,
tasks, remote hosts, deployment, Code With Me, the AI assistant and the MCP server.

The [marketplace](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins) has the rest, for example Java, Kotlin, Scala,
Groovy, Vue, Angular, React, ESLint, Prettier, Tailwind CSS, Mermaid, Swagger, Mercurial, Subversion and Perforce.

## Not available

- Anything that needs JetBrains' servers or files: the JetBrains account, JetBrains' own completion model and the Gateway client.
- Deployment over FTP, or over SFTP to a server without Python.
- JavaScript in the HTTP client's response handlers, beyond keeping values for later requests.

## Default keymap, action by action

A ✓ with a shortcut names the command that has the same keys here. "Handled inside the editor, list or popup" means that the keys
work there, although no menu shows them.

| PyCharm action | Default keys | JEditor Native |
| --- | --- | --- |
| Copy (`$Copy`) | Ctrl+C / Ctrl+Ins | ✓ handled inside the editor, list or popup |
| Cut (`$Cut`) | Ctrl+X / Shift+Del | ✓ handled inside the editor, list or popup |
| Delete (`$Delete`) | Del | ✓ handled inside the editor, list or popup |
| Paste (`$Paste`) | Ctrl+V / Shift+Ins | ✓ handled inside the editor, list or popup |
| Redo (`$Redo`) | Ctrl+Shift+Z / Alt+Shift+Backspace | ✓ Ctrl+Shift+Z: Redo |
| Select All (`$SelectAll`) | Ctrl+A | ✓ handled inside the editor, list or popup |
| Undo (`$Undo`) | Ctrl+Z / Alt+Backspace | ✓ Ctrl+Z: Undo |
| ActivateBookmarksToolWindow (`ActivateBookmarksToolWindow`) | Alt+2 | ✓ Alt+2: Bookmarks |
| ActivateCommitToolWindow (`ActivateCommitToolWindow`) | Alt+0 | ✓ Alt+0: Commit Tool Window |
| ActivateDebugToolWindow (`ActivateDebugToolWindow`) | Alt+5 | ✓ Alt+5: Debug |
| Find (`ActivateFindToolWindow`) | Alt+3 | ✓ Alt+3: Find |
| ActivateNuGetToolWindow (`ActivateNuGetToolWindow`) | Alt+Shift+7 | — .NET only |
| ActivateProblemsViewToolWindow (`ActivateProblemsViewToolWindow`) | Alt+6 | ✓ Alt+6: Problems |
| ActivateProjectToolWindow (`ActivateProjectToolWindow`) | Alt+1 | ✓ Alt+1: Project |
| Run (`ActivateRunToolWindow`) | Alt+4 | ✓ Alt+4: Run |
| ActivateServicesToolWindow (`ActivateServicesToolWindow`) | Alt+8 | ✓ Services for runs and tests |
| ActivateStructureToolWindow (`ActivateStructureToolWindow`) | Alt+7 | ✓ Alt+7: Structure |
| ActivateTerminalToolWindow (`ActivateTerminalToolWindow`) | Alt+F12 | ✓ Alt+F12: Terminal |
| ActivateUnitTestsToolWindow (`ActivateUnitTestsToolWindow`) | Alt+Shift+8 | ✓ Alt+Shift+8: Tests |
| ActivateVersionControlToolWindow (`ActivateVersionControlToolWindow`) | Alt+9 | ✓ Alt+9: Git Log |
| Auto-Indent Lines (`AutoIndentLines`) | Ctrl+Alt+I | ✓ Ctrl+Alt+I: Auto-Indent Lines |
| Back (`Back`) | Ctrl+Alt+Left | ✓ Ctrl+Alt+Left: Back |
| Jump Outside Current Bracket/Quote (`BraceOrQuoteOut`) | Tab | ✓ handled inside the editor, list or popup |
| Call Hierarchy (`CallHierarchy`) | Ctrl+Alt+H | ✓ Ctrl+Alt+H: Call Hierarchy |
| Change Signature… (`ChangeSignature`) | Ctrl+F6 | ✓ Ctrl+F6: Change Signature… |
| Type Migration… (`ChangeTypeSignature`) | Ctrl+Shift+F6 | ✓ Migrate explicit Python type annotations with a preview. |
| Directory (`ChangesView.GroupBy.Directory`) | Ctrl+Alt+P | ✓ Ctrl+Alt+P in the Commit window groups the files by directory. |
| Module (`ChangesView.GroupBy.Module`) | Ctrl+Alt+M | ✓ Ctrl+Alt+M in the Commit window groups the files by module. |
| Move to Another Changelist… (`ChangesView.Move`) | Alt+Shift+M | ✓ Alt+Shift+M in Commit moves the selected changes. |
| Edit Changelist… (`ChangesView.Rename`) | F2 / Shift+F6 | ✓ F2 or Shift+F6 in Commit renames a changelist. |
| Rollback… (`ChangesView.Revert`) | Ctrl+Alt+Z | ✓ Ctrl+Alt+Z in the Commit window rolls back the selected files. |
| Set Active Changelist (`ChangesView.SetDefault`) | Ctrl+Space | ✓ Ctrl+Space in Commit makes the selected changelist active. |
| Show Commit Options (`ChangesView.ShowCommitOptions`) | Ctrl+O | ✓ Ctrl+O in the Commit window shows the commit options. |
| Debug… (`ChooseDebugConfiguration`) | Alt+Shift+F9 | ✓ Alt+Shift+F9: Debug… |
| Run… (`ChooseRunConfiguration`) | Alt+Shift+F10 | ✓ Alt+Shift+F10: Run… |
| Second Basic Completion (`ClassNameCompletion`) | Ctrl+Alt+Space | ✓ Ctrl+Alt+Space: Second Basic Completion |
| Close Active Tab (`CloseActiveTab`) | Ctrl+Shift+F4 | ✓ Ctrl+Shift+F4: Close Active Tab |
| Close Tab (`CloseContent`) | Ctrl+F4 | ✓ Ctrl+F4: Close Tab |
| Close Got It Tooltip (`CloseGotItTooltip`) | Esc | ✓ handled inside the editor, list or popup |
| Basic (`CodeCompletion`) | Ctrl+Space | ✓ handled inside the editor, list or popup |
| Go to Next Toolbar Menu (`CodeFloatingToolbar.GotoNextMenu`) | Tab | ✓ handled inside the editor, list or popup |
| Go to Previous Toolbar Menu (`CodeFloatingToolbar.GotoPrevMenu`) | Shift+Tab | ✓ handled inside the editor, list or popup |
| Inspect Code with Editor Settings (`CodeInspection.OnEditor`) | Alt+Shift+I | ✓ Alt+Shift+I: Inspect Code… |
| Collapse All (`CollapseAll`) | Ctrl+- / Ctrl+- | ✓ Ctrl+-: Collapse |
| Collapse All (`CollapseAllRegions`) | Ctrl+Shift+- / Ctrl+Shift+- | ✓ Ctrl+Shift+-: Collapse All |
| Fold Code Block (`CollapseBlock`) | Ctrl+Shift+. | ✓ Ctrl+Shift+.: Fold Code Block |
| Collapse Component (`CollapseExpandableComponent`) | Shift+Return / Ctrl+- / Ctrl+- | ✓ Ctrl+-: Collapse |
| Collapse (`CollapseRegion`) | Ctrl+- / Ctrl+- | ✓ Ctrl+-: Collapse |
| Collapse Recursively (`CollapseRegionRecursively`) | Ctrl+Alt+- / Ctrl+Alt+- | ✓ Ctrl+Alt+-: Collapse Recursively |
| Fold Selection / Remove Region (`CollapseSelection`) | Ctrl+. | ✓ Ctrl+.: Fold Selection |
| Collapse Tree Node (`CollapseTreeNode`) | - | ✓ handled inside the editor, list or popup |
| Comment with Block Comment (`CommentByBlockComment`) | Ctrl+Shift+/ / Ctrl+Shift+/ | ✓ Ctrl+Shift+/: Comment with Block Comment |
| Comment with Line Comment (`CommentByLineComment`) | Ctrl+/ / Ctrl+/ | ✓ Ctrl+/: Comment with Line Comment |
| Compare with Same Repository Version (`Compare.SameVersion`) | Ctrl+D | ✓ Ctrl+D: Duplicate Line or Selection |
| Compare Files (`CompareTwoFiles`) | Ctrl+D | ✓ Ctrl+D: Duplicate Line or Selection |
| Rebuild (`Compile`) | Ctrl+Shift+F9 | ✓ Ctrl+Shift+F9: Debug Current File |
| Build Project (`CompileDirty`) | Ctrl+F9 | ✓ Compiles .py and .pyw files in the project interpreter after Save All and reuses unchanged bytecode. |
| Execute Current Statement in Console (`Console.Execute`) | Return | ✓ handled inside the editor, list or popup |
| Execute Current Statement in Multiline Console (`Console.Execute.Multiline`) | Ctrl+Return | ✓ handled inside the editor, list or popup |
| Browse Query History (`Console.History.Browse`) | Ctrl+Alt+E | ✓ handled inside the editor, list or popup |
| Open Console (`Console.Open`) | Ctrl+Shift+F10 | ✓ Ctrl+Shift+F10: Run Current File |
| Context Help (`ContextHelp`) | F1 | ✓ F1: Context Help |
| Copy… (`CopyElement`) | F5 | ✓ handled inside the editor, list or popup |
| Copy Paths (`CopyPaths`) | Ctrl+Shift+C | ✓ Ctrl+Shift+C: Copy Absolute Path |
| Copy Reference (`CopyReference`) | Ctrl+Alt+Shift+C | ✓ Ctrl+Alt+Shift+C: Copy Path/Reference… |
| Debug (`Debug`) | Shift+F9 | ✓ Shift+F9: Debug Selected Configuration |
| Accept Left Side (`Diff.ApplyLeftSide`) | Ctrl+Alt+R | ✓ Stage the left hunk in an editable working diff. Apply to Editor commits the draft with one undo. |
| Accept Right Side (`Diff.ApplyRightSide`) | Ctrl+Alt+A | ✓ Ctrl+Alt+A: Add File to VCS |
| Select Opposite Diff Pane (`Diff.FocusOppositePane`) | Ctrl+Shift+Tab | ✓ Focus the opposite comparison pane |
| Compare Next File (`Diff.NextChange`) | Alt+Shift+Right | ✓ Alt+Shift+Right: Next Editor Tab |
| Compare Previous File (`Diff.PrevChange`) | Alt+Shift+Left | ✓ Alt+Shift+Left: Previous Editor Tab |
| Show Diff (`Diff.ShowDiff`) | Ctrl+D | ✓ Ctrl+D: Duplicate Line or Selection |
| Show Diff Settings Popup… (`Diff.ShowSettingsPopup`) | Ctrl+Shift+D | ✓ Open diff settings |
| Synchronize Selected (`DirDiffMenu.SynchronizeDiff`) | Return | ✓ Preview selected folder copies, then confirm |
| Synchronize All (`DirDiffMenu.SynchronizeDiff.All`) | Ctrl+Return | ✓ Preview all folder copies, then confirm |
| Dump Lookup Element Weights to Log (`DumpLookupElementWeights`) | Ctrl+Alt+Shift+W | ✓ Ctrl+Alt+Shift+W: Dump Lookup Element Weights to Log |
| DuplicatesForm.SendToLeft (`DuplicatesForm.SendToLeft`) | Ctrl+1 | ✓ Ctrl+1: Go to Bookmark 1 |
| DuplicatesForm.SendToRight (`DuplicatesForm.SendToRight`) | Ctrl+2 | ✓ Ctrl+2: Go to Bookmark 2 |
| Edit Breakpoint (`EditBreakpoint`) | Ctrl+Shift+F8 | ✓ Ctrl+Shift+F8: View Breakpoints… |
| Jump to Source (`EditSource`) | F4 | ✓ F4: Jump to Source |
| Open Tab in New Window (`EditSourceInNewWindow`) | Shift+F4 | ✓ Shift+F4: Open in New Window |
| Add Carets to Ends of Selected Lines (`EditorAddCaretPerSelectedLine`) | Alt+Shift+G | ✓ Alt+Shift+G: Add Carets to Ends of Selected Lines |
| Backspace (`EditorBackSpace`) | Backspace / Shift+Backspace | ✓ handled inside the editor, list or popup |
| Choose Lookup Item (`EditorChooseLookupItem`) | Return | ✓ handled inside the editor, list or popup |
| Choose Lookup Item and Insert Dot (`EditorChooseLookupItemDot`) | Ctrl+. | ✓ Ctrl+.: Fold Selection |
| Choose Lookup Item Replace (`EditorChooseLookupItemReplace`) | Tab | ✓ handled inside the editor, list or popup |
| Move Caret to Code Block End (`EditorCodeBlockEnd`) | Ctrl+] | ✓ Ctrl+]: Move Caret to Code Block End |
| Move Caret to Code Block End with Selection (`EditorCodeBlockEndWithSelection`) | Ctrl+Shift+] | ✓ Ctrl+Shift+]: Code Block End with Selection |
| Move Caret to Code Block Start (`EditorCodeBlockStart`) | Ctrl+[ | ✓ Ctrl+[: Move Caret to Code Block Start |
| Move Caret to Code Block Start with Selection (`EditorCodeBlockStartWithSelection`) | Ctrl+Shift+[ | ✓ Ctrl+Shift+[: Code Block Start with Selection |
| Complete Current Statement (`EditorCompleteStatement`) | Ctrl+Shift+Return | ✓ Ctrl+Shift+Return: Complete Current Statement |
| Context Info (`EditorContextInfo`) | Alt+Q | ✓ Alt+Q: Context Info |
| Decrease Font Size in All Editors (`EditorDecreaseFontSizeGlobal`) | Alt+Shift+, | ✓ Alt+Shift+,: Zoom Out |
| Delete Line (`EditorDeleteLine`) | Ctrl+Y | ✓ Ctrl+Y: Redo |
| Delete to Word End (`EditorDeleteToWordEnd`) | Ctrl+Del | ✓ handled inside the editor, list or popup |
| Delete to Word Start (`EditorDeleteToWordStart`) | Ctrl+Backspace | ✓ handled inside the editor, list or popup |
| Down (`EditorDown`) | Down | ✓ handled inside the editor, list or popup |
| Down with Selection (`EditorDownWithSelection`) | Shift+Down | ✓ handled inside the editor, list or popup |
| Duplicate Line or Selection (`EditorDuplicate`) | Ctrl+D | ✓ Ctrl+D: Duplicate Line or Selection |
| Enter (`EditorEnter`) | Return | ✓ handled inside the editor, list or popup |
| Escape (`EditorEscape`) | Esc | ✓ handled inside the editor, list or popup |
| Focus Gutter (Accessibility) (`EditorFocusGutter`) | Alt+Shift+6 | ✓ handled inside the editor, list or popup |
| Increase Font Size in All Editors (`EditorIncreaseFontSizeGlobal`) | Alt+Shift+. | ✓ Alt+Shift+.: Zoom In |
| Indent Selection (`EditorIndentSelection`) | Tab | ✓ handled inside the editor, list or popup |
| Join Lines (`EditorJoinLines`) | Ctrl+Shift+J | ✓ Ctrl+Shift+J: Join Lines |
| Left (`EditorLeft`) | Left | ✓ handled inside the editor, list or popup |
| Left with Selection (`EditorLeftWithSelection`) | Shift+Left | ✓ handled inside the editor, list or popup |
| Move Caret to Line End (`EditorLineEnd`) | End | ✓ handled inside the editor, list or popup |
| Move Caret to Line End with Selection (`EditorLineEndWithSelection`) | Shift+End | ✓ handled inside the editor, list or popup |
| Move Caret to Line Start (`EditorLineStart`) | Home | ✓ handled inside the editor, list or popup |
| Move Caret to Line Start with Selection (`EditorLineStartWithSelection`) | Shift+Home | ✓ handled inside the editor, list or popup |
| Lookup Down (`EditorLookupDown`) | Ctrl+Down | ✓ handled inside the editor, list or popup |
| Lookup Up (`EditorLookupUp`) | Ctrl+Up | ✓ handled inside the editor, list or popup |
| Move Caret to Matching Brace (`EditorMatchBrace`) | Ctrl+Shift+M | ✓ Ctrl+Shift+M: Move Caret to Matching Brace |
| Move Caret to Page Bottom (`EditorMoveToPageBottom`) | Ctrl+PgDown | ✓ handled inside the editor, list or popup |
| Move Caret to Page Bottom with Selection (`EditorMoveToPageBottomWithSelection`) | Ctrl+Shift+PgDown | ✓ handled inside the editor, list or popup |
| Move Caret to Page Top (`EditorMoveToPageTop`) | Ctrl+PgUp | ✓ handled inside the editor, list or popup |
| Move Caret to Page Top with Selection (`EditorMoveToPageTopWithSelection`) | Ctrl+Shift+PgUp | ✓ handled inside the editor, list or popup |
| Move Caret to Next Word (`EditorNextWord`) | Ctrl+Right | ✓ handled inside the editor, list or popup |
| Move Caret to Next Word with Selection (`EditorNextWordWithSelection`) | Ctrl+Shift+Right | ✓ handled inside the editor, list or popup |
| Page Down (`EditorPageDown`) | PgDown | ✓ handled inside the editor, list or popup |
| Page Down with Selection (`EditorPageDownWithSelection`) | Shift+PgDown | ✓ handled inside the editor, list or popup |
| Page Up (`EditorPageUp`) | PgUp | ✓ handled inside the editor, list or popup |
| Page Up with Selection (`EditorPageUpWithSelection`) | Shift+PgUp | ✓ handled inside the editor, list or popup |
| Paste as Plain Text (`EditorPasteSimple`) | Ctrl+Alt+Shift+V | ✓ Ctrl+Alt+Shift+V: Paste as Plain Text |
| Move Caret to Previous Word (`EditorPreviousWord`) | Ctrl+Left | ✓ handled inside the editor, list or popup |
| Move Caret to Previous Word with Selection (`EditorPreviousWordWithSelection`) | Ctrl+Shift+Left | ✓ handled inside the editor, list or popup |
| Right (`EditorRight`) | Right | ✓ handled inside the editor, list or popup |
| Right with Selection (`EditorRightWithSelection`) | Shift+Right | ✓ handled inside the editor, list or popup |
| Scroll Down (`EditorScrollDown`) | Ctrl+Down | ✓ handled inside the editor, list or popup |
| Scroll to Center (`EditorScrollToCenter`) | Ctrl+M | ✓ handled inside the editor, list or popup |
| Scroll Up (`EditorScrollUp`) | Ctrl+Up | ✓ handled inside the editor, list or popup |
| Extend Selection (`EditorSelectWord`) | Ctrl+W | ✓ Ctrl+W: Extend Selection |
| Show Gutter Icon Tooltip (Accessibility) (`EditorShowGutterIconTooltip`) | Alt+Shift+6 | ✓ handled inside the editor, list or popup |
| Split Line (`EditorSplitLine`) | Ctrl+Return | ✓ handled inside the editor, list or popup |
| Start New Line (`EditorStartNewLine`) | Shift+Return | ✓ handled inside the editor, list or popup |
| Start New Line Before Current (`EditorStartNewLineBefore`) | Ctrl+Alt+Return | ✓ handled inside the editor, list or popup |
| Tab (`EditorTab`) | Tab | ✓ handled inside the editor, list or popup |
| Move Caret to Text End (`EditorTextEnd`) | Ctrl+End | ✓ handled inside the editor, list or popup |
| Move Caret to Text End with Selection (`EditorTextEndWithSelection`) | Ctrl+Shift+End | ✓ handled inside the editor, list or popup |
| Move Caret to Text Start (`EditorTextStart`) | Ctrl+Home | ✓ handled inside the editor, list or popup |
| Move Caret to Text Start with Selection (`EditorTextStartWithSelection`) | Ctrl+Shift+Home | ✓ handled inside the editor, list or popup |
| Toggle Case (`EditorToggleCase`) | Ctrl+Shift+U | ✓ Ctrl+Shift+U: Toggle Case |
| Column Selection Mode (`EditorToggleColumnMode`) | Alt+Shift+Ins | ✓ Alt+Shift+Ins: Column Selection Mode |
| Toggle Insert/Overwrite (`EditorToggleInsertState`) | Ins | ✓ handled inside the editor, list or popup |
| Shrink Selection (`EditorUnSelectWord`) | Ctrl+Shift+W | ✓ Ctrl+Shift+W: Shrink Selection |
| Unindent Line or Selection (`EditorUnindentSelection`) | Shift+Tab | ✓ handled inside the editor, list or popup |
| Up (`EditorUp`) | Up | ✓ handled inside the editor, list or popup |
| Up with Selection (`EditorUpWithSelection`) | Shift+Up | ✓ handled inside the editor, list or popup |
| Evaluate Expression… (`EvaluateExpression`) | Alt+F8 | ✓ Alt+F8: Evaluate Expression… |
| Expand All (`ExpandAll`) | Ctrl++ / Ctrl+= | ✓ Ctrl+=: Expand |
| Expand All (`ExpandAllRegions`) | Ctrl+Shift++ / Ctrl+Shift+= | ✓ Ctrl+Shift++: Expand All |
| 1 (`ExpandAllToLevel1`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup |
| 2 (`ExpandAllToLevel2`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup |
| 3 (`ExpandAllToLevel3`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup |
| 4 (`ExpandAllToLevel4`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup |
| 5 (`ExpandAllToLevel5`) | Ctrl+Shift+* / Ctrl+Shift+* | ✓ handled inside the editor, list or popup |
| Expand Component (`ExpandExpandableComponent`) | Shift+Return / Ctrl++ / Ctrl+= | ✓ Ctrl+=: Expand |
| Expand Live Template by Tab (`ExpandLiveTemplateByTab`) | Tab | ✓ handled inside the editor, list or popup |
| Expand (`ExpandRegion`) | Ctrl++ / Ctrl+= | ✓ Ctrl+=: Expand |
| Expand Recursively (`ExpandRegionRecursively`) | Ctrl+Alt++ / Ctrl+Alt+= | ✓ Ctrl+Alt+=: Expand Recursively |
| 1 (`ExpandToLevel1`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup |
| 2 (`ExpandToLevel2`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup |
| 3 (`ExpandToLevel3`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup |
| 4 (`ExpandToLevel4`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup |
| 5 (`ExpandToLevel5`) | Ctrl+* / Ctrl+* | ✓ handled inside the editor, list or popup |
| Expand Tree Node (`ExpandTreeNode`) | + | ✓ handled inside the editor, list or popup |
| Export to Text File (`ExportToTextFile`) | Alt+O | ✓ Alt+O: Export to Text File… |
| Type Info (`ExpressionTypeInfo`) | Ctrl+Shift+P | ✓ Ctrl+Shift+P: Type Info |
| External Documentation (`ExternalJavaDoc`) | Shift+F1 | ✓ Shift+F1: External Documentation |
| Extract Method… (`ExtractMethod`) | Ctrl+Alt+M | ✓ Ctrl+Alt+M: Extract Method… |
| Parent Directory (`FileChooser.GoToParent`) | Backspace | ✓ handled inside the editor, list or popup |
| Root Directory (`FileChooser.GoToRoot`) | Ctrl+\ | ✓ handled inside the editor, list or popup |
| Desktop Directory (`FileChooser.GotoDesktop`) | Ctrl+D | ✓ Ctrl+D: Duplicate Line or Selection |
| Home Directory (`FileChooser.GotoHome`) | Ctrl+1 | ✓ Ctrl+1: Go to Bookmark 1 |
| Module Directory (`FileChooser.GotoModule`) | Ctrl+3 | ✓ Ctrl+3: Go to Bookmark 3 |
| Project Directory (`FileChooser.GotoProject`) | Ctrl+2 | ✓ Ctrl+2: Go to Bookmark 2 |
| New Directory… (`FileChooser.NewFolder`) | Alt+Ins / Ctrl+N | ✓ Alt+Ins: Generate…; Ctrl+N: Go to Class… |
| Show/Hide Path Input Field (`FileChooser.TogglePathBar`) | Ctrl+P | ✓ Ctrl+P: Parameter Info |
| File Structure (`FileStructurePopup`) | Ctrl+F12 | ✓ Ctrl+F12: File Structure… |
| Find… (`Find`) | Ctrl+F / Alt+F3 | ✓ Ctrl+F: Find… |
| Find in Files… (`FindInPath`) | Ctrl+Shift+F | ✓ Ctrl+Shift+F: Find in Files… |
| Find Next / Move to Next Occurrence (`FindNext`) | F3 / Ctrl+L | ✓ F3: Find Next |
| Previous Occurrence of the Word at Caret (`FindPrevWordAtCaret`) | Ctrl+Shift+F3 | ✓ Ctrl+Shift+F3: Previous Occurrence of the Word at Caret |
| Find Previous / Move to Previous Occurrence (`FindPrevious`) | Shift+F3 / Ctrl+Shift+L | ✓ Shift+F3: Find Previous |
| Find Usages (`FindUsages`) | Alt+F7 | ✓ Alt+F7: Find Usages |
| Find Usages in File (`FindUsagesInFile`) | Ctrl+F7 | ✓ Ctrl+F7: Find Usages in File |
| Next Occurrence of the Word at Caret (`FindWordAtCaret`) | Ctrl+F3 | ✓ Ctrl+F3: Next Occurrence of the Word at Caret |
| Focus Editor (`FocusEditor`) | Esc | ✓ handled inside the editor, list or popup |
| Force Refresh (`ForceRefresh`) | Ctrl+Shift+F5 | ✓ Rebuild project indexes and refresh Git status without replacing unsaved buffers |
| Force Run to Cursor (`ForceRunToCursor`) | Ctrl+Alt+F9 | ✓ Ctrl+Alt+F9: Force Run to Cursor |
| Force Step Into (`ForceStepInto`) | Alt+Shift+F7 | ✓ Alt+Shift+F7: Force Step Into |
| Force Step Over (`ForceStepOver`) | Alt+Shift+F8 | ✓ Alt+Shift+F8: Force Step Over |
| Forward (`Forward`) | Ctrl+Alt+Right | ✓ Ctrl+Alt+Right: Forward |
| Fully Expand Tree Node (`FullyExpandTreeNode`) | * | ✓ handled inside the editor, list or popup |
| Generate… (`Generate`) | Alt+Ins | ✓ Alt+Ins: Generate… |
| Git.CreateNewBranch (`Git.CreateNewBranch`) | Ctrl+Alt+N | ✓ Ctrl+Alt+N in the branch list creates a branch. |
| Git.New.Branch.In.Log (`Git.New.Branch.In.Log`) | Ctrl+Alt+N | ✓ Ctrl+Alt+N in Git Log branches from the selected revision. |
| Git.Rename.Local.Branch (`Git.Rename.Local.Branch`) | F2 / Shift+F6 | ✓ F2 or Shift+F6 in the branch list renames a local branch. |
| Git.Reword.Commit (`Git.Reword.Commit`) | F2 / Shift+F6 | ✓ F2 or Shift+F6 in Git Log can reword HEAD. Earlier history is unchanged. |
| Find Action… (`GotoAction`) | Ctrl+Shift+A | ✓ Ctrl+Shift+A: Find Action… |
| GotoBookmark0 (`GotoBookmark0`) | Ctrl+0 | ✓ Ctrl+0: Go to Bookmark 0 |
| GotoBookmark1 (`GotoBookmark1`) | Ctrl+1 | ✓ Ctrl+1: Go to Bookmark 1 |
| GotoBookmark2 (`GotoBookmark2`) | Ctrl+2 | ✓ Ctrl+2: Go to Bookmark 2 |
| GotoBookmark3 (`GotoBookmark3`) | Ctrl+3 | ✓ Ctrl+3: Go to Bookmark 3 |
| GotoBookmark4 (`GotoBookmark4`) | Ctrl+4 | ✓ Ctrl+4: Go to Bookmark 4 |
| GotoBookmark5 (`GotoBookmark5`) | Ctrl+5 | ✓ Ctrl+5: Go to Bookmark 5 |
| GotoBookmark6 (`GotoBookmark6`) | Ctrl+6 | ✓ Ctrl+6: Go to Bookmark 6 |
| GotoBookmark7 (`GotoBookmark7`) | Ctrl+7 | ✓ Ctrl+7: Go to Bookmark 7 |
| GotoBookmark8 (`GotoBookmark8`) | Ctrl+8 | ✓ Ctrl+8: Go to Bookmark 8 |
| GotoBookmark9 (`GotoBookmark9`) | Ctrl+9 | ✓ Ctrl+9: Go to Bookmark 9 |
| Go to Class… (`GotoClass`) | Ctrl+N | ✓ Ctrl+N: Go to Class… |
| Custom Folding… (`GotoCustomRegion`) | Ctrl+Alt+. | ✓ Ctrl+Alt+.: Custom Folding Region… |
| Go to Declaration or Usages (`GotoDeclaration`) | Ctrl+B | ✓ Ctrl+B: Go to Declaration |
| Go to File… (`GotoFile`) | Ctrl+Shift+N | ✓ Ctrl+Shift+N: Go to File… |
| Go to Implementation(s) (`GotoImplementation`) | Ctrl+Alt+B | ✓ Ctrl+Alt+B: Go to Implementation(s) |
| Go to Line:Column… (`GotoLine`) | Ctrl+G | ✓ Ctrl+G: Go to Line… |
| Next Highlighted Error (`GotoNextError`) | F2 | ✓ F2: Next Highlighted Error |
| Previous Highlighted Error (`GotoPreviousError`) | Shift+F2 | ✓ Shift+F2: Previous Highlighted Error |
| Related Symbol… (`GotoRelated`) | Ctrl+Alt+Home | ✓ Ctrl+Alt+Home lists Python test and stub matches, base methods and overrides. |
| Go to Super Method (`GotoSuperMethod`) | Ctrl+U | ✓ Ctrl+U: Go to Super Method |
| Go to Symbol… (`GotoSymbol`) | Ctrl+Alt+Shift+N | ✓ Ctrl+Alt+Shift+N: Go to Symbol… |
| Go to Test (`GotoTest`) | Ctrl+Shift+T | ✓ Ctrl+Shift+T: New Terminal Tab |
| Go to Type Declaration (`GotoTypeDeclaration`) | Ctrl+Shift+B | ✓ Ctrl+Shift+B: Go to Type Declaration |
| Hide Active Tool Window (`HideActiveWindow`) | Shift+Esc | ✓ Shift+Esc: Hide Tool Panel |
| Hide All Tool Windows (`HideAllWindows`) | Ctrl+Shift+F12 | ✓ Ctrl+Shift+F12: Hide All Tool Windows |
| Highlight Usages in File (`HighlightUsagesInFile`) | Ctrl+Shift+F7 | ✓ Ctrl+Shift+F7: Highlight Usages in File |
| Cyclic Expand Word (Backward) (`HippieBackwardCompletion`) | Alt+Shift+/ | ✓ Alt+Shift+/: Cyclic Expand Word (Backward) |
| Cyclic Expand Word (`HippieCompletion`) | Alt+/ | ✓ Alt+/: Cyclic Expand Word |
| Implement Methods… (`ImplementMethods`) | Ctrl+I | ✓ Ctrl+I: Implement Methods… |
| Inline… (`Inline`) | Ctrl+Alt+N | ✓ Ctrl+Alt+N: Inline… |
| Insert Live Template… (`InsertLiveTemplate`) | Ctrl+J | ✓ Ctrl+J: Insert Live Template… |
| Introduce Constant… (`IntroduceConstant`) | Ctrl+Alt+C | ✓ Ctrl+Alt+C: Introduce Constant… |
| Introduce Field… (`IntroduceField`) | Ctrl+Alt+F | ✓ Ctrl+Alt+F: Introduce Field… |
| Introduce Parameter… (`IntroduceParameter`) | Ctrl+Alt+P | ✓ Ctrl+Alt+P: Introduce Parameter… |
| Introduce Variable… (`IntroduceVariable`) | Ctrl+Alt+V | ✓ Ctrl+Alt+V: Introduce Variable… |
| Last Edit Location (`JumpToLastChange`) | Ctrl+Shift+Backspace | ✓ Ctrl+Shift+Backspace: Last Edit Location |
| Jump to Last Tool Window (`JumpToLastWindow`) | F12 | ✓ F12: Jump to Last Tool Window |
| Show Collapsed Main Menu (`MainMenuButton.ShowMenu`) | Alt+\ | ✓ Show Main Menu |
| MaximizeToolWindow (`MaximizeToolWindow`) | Ctrl+Shift+' | ✓ Ctrl+Shift+': Maximize Tool Window |
| Next Method (`MethodDown`) | Alt+Down | ✓ Alt+Down: Next Method |
| Method Hierarchy (`MethodHierarchy`) | Ctrl+Shift+H | ✓ Ctrl+Shift+H explores Python base methods and overrides. |
| Next Method Overload (`MethodOverloadSwitchDown`) | Ctrl+Down | ✓ handled inside the editor, list or popup |
| Previous Method Overload (`MethodOverloadSwitchUp`) | Ctrl+Up | ✓ handled inside the editor, list or popup |
| Previous Method (`MethodUp`) | Alt+Up | ✓ Alt+Up: Previous Method |
| Move… (`Move`) | F6 | ✓ F6: Move… |
| Move Element Left (`MoveElementLeft`) | Ctrl+Alt+Shift+Left | ✓ Ctrl+Alt+Shift+Left: Move Element Left |
| Move Element Right (`MoveElementRight`) | Ctrl+Alt+Shift+Right | ✓ Ctrl+Alt+Shift+Right: Move Element Right |
| Move Line Down (`MoveLineDown`) | Alt+Shift+Down | ✓ Alt+Shift+Down: Move Line Down |
| Move Line Up (`MoveLineUp`) | Alt+Shift+Up | ✓ Alt+Shift+Up: Move Line Up |
| Move Statement Down (`MoveStatementDown`) | Ctrl+Shift+Down | ✓ Ctrl+Shift+Down: Move Statement Down |
| Move Statement Up (`MoveStatementUp`) | Ctrl+Shift+Up | ✓ Ctrl+Shift+Up: Move Statement Up |
| Open as Editor Tab (`MoveToolWindowTabToEditorAction`) | Alt+Shift+Return | ✓ Toggle the current bottom tool between the dock and the editor area. |
| New… (`NewElement`) | Alt+Ins | ✓ Alt+Ins: Generate… |
| New in This Directory… (`NewElementSamePlace`) | Ctrl+Alt+Ins | ✓ Ctrl+Alt+Ins: New in This Directory… |
| Scratch File (`NewScratchFile`) | Ctrl+Alt+Shift+Ins | ✓ Ctrl+Alt+Shift+Ins: New Scratch File… |
| Next Difference (`NextDiff`) | F7 | ✓ F7: Step Into |
| Select Next Tab in Multi-Editor File (`NextEditorTab`) | Alt+Shift+Right | ✓ Alt+Shift+Right: Next Editor Tab |
| Next Occurrence (`NextOccurence`) | Ctrl+Alt+Down | ✓ Ctrl+Alt+Down: Next Occurrence in Results |
| Next Parameter (`NextParameter`) | Tab | ✓ handled inside the editor, list or popup |
| Next Project Window (`NextProjectWindow`) | Ctrl+Alt+] | ✓ Ctrl+Alt+]: Next Project Window |
| Select Next Tab (`NextTab`) | Alt+Right | ✓ Alt+Right: Next Tab |
| Next Template Variable or Finish In-Place Refactoring (`NextTemplateVariable`) | Tab / Return | ✓ handled inside the editor, list or popup |
| Open in Right Split (`OpenInRightSplit`) | Shift+Return | ✓ handled inside the editor, list or popup |
| Optimize Imports (`OptimizeImports`) | Ctrl+Alt+O | ✓ Ctrl+Alt+O: Optimize Imports |
| Override Methods… (`OverrideMethods`) | Ctrl+O | ✓ Ctrl+O: Override Methods… |
| Parameter Info (`ParameterInfo`) | Ctrl+P | ✓ Ctrl+P: Parameter Info |
| Paste from History… (`PasteMultiple`) | Ctrl+Shift+V / Ctrl+Shift+Ins | ✓ Ctrl+Shift+V: Paste from History… |
| Configure Current File Analysis… (`PopupHector`) | Ctrl+Alt+Shift+H | ✓ Choose local rules, save the per-file profile and inspect |
| Prev Parameter (`PrevParameter`) | Shift+Tab | ✓ handled inside the editor, list or popup |
| Previous Difference (`PreviousDiff`) | Shift+F7 | ✓ Shift+F7: Smart Step Into |
| Select Previous Tab in Multi-Editor File (`PreviousEditorTab`) | Alt+Shift+Left | ✓ Alt+Shift+Left: Previous Editor Tab |
| Previous Occurrence (`PreviousOccurence`) | Ctrl+Alt+Up | ✓ Ctrl+Alt+Up: Previous Occurrence in Results |
| Previous Project Window (`PreviousProjectWindow`) | Ctrl+Alt+[ | ✓ Ctrl+Alt+[: Previous Project Window |
| Select Previous Tab (`PreviousTab`) | Alt+Left | ✓ Alt+Left: Previous Tab |
| Previous Template Variable (`PreviousTemplateVariable`) | Shift+Tab | ✓ handled inside the editor, list or popup |
| Show Quick Actions Popup (`QuickActionPopup`) | Ctrl+Alt+Return | ✓ Show available actions for the current bottom tool or a lifted tool tab. In code, insert a line above. |
| Quick Switch Scheme… (`QuickChangeScheme`) | Ctrl+\` | ✓ Ctrl+\`: Quick Switch Scheme… |
| QuickEvaluateExpression (`QuickEvaluateExpression`) | Ctrl+Alt+F8 | ✓ Ctrl+Alt+F8: Quick Evaluate Expression |
| Quick Definition (`QuickImplementations`) | Ctrl+Shift+I | ✓ Ctrl+Shift+I: Quick Definition |
| Quick Documentation (`QuickJavaDoc`) | Ctrl+Q | ✓ Ctrl+Q: Quick Documentation |
| Recent Files (`RecentFiles`) | Ctrl+E | ✓ Ctrl+E: Recent Files… |
| Recent Locations (`RecentLocations`) | Ctrl+Shift+E | ✓ Ctrl+Shift+E: Recent Locations… |
| Reformat Code (`ReformatCode`) | Ctrl+Alt+L | ✓ Ctrl+Alt+L: Reformat Code |
| Refresh (`Refresh`) | Ctrl+F5 | ✓ Ctrl+F5: Rerun |
| Rename… (`RenameElement`) | Shift+F6 | ✓ Shift+F6: Rename… |
| Replace… (`Replace`) | Ctrl+R | ✓ Ctrl+R: Replace… |
| Replace in Files… (`ReplaceInPath`) | Ctrl+Shift+R | ✓ Ctrl+Shift+R: Replace in Files… |
| Rerun (`Rerun`) | Ctrl+F5 | ✓ Ctrl+F5: Rerun |
| Rerun Tests (`RerunTests`) | Alt+Shift+R | ✓ Alt+Shift+R: Rerun Tests |
| Reset IDE Scale (`ResetIdeScaleAction`) | Alt+Shift+0 | ✓ Alt+Shift+0: Reset IDE Zoom |
| Stretch to Bottom (`ResizeToolWindowDown`) | Ctrl+Alt+Shift+Down | ✓ Ctrl+Alt+Shift+Down: Next Change |
| Stretch to Left (`ResizeToolWindowLeft`) | Ctrl+Alt+Shift+Left | ✓ Ctrl+Alt+Shift+Left: Move Element Left |
| Stretch to Right (`ResizeToolWindowRight`) | Ctrl+Alt+Shift+Right | ✓ Ctrl+Alt+Shift+Right: Move Element Right |
| Stretch to Top (`ResizeToolWindowUp`) | Ctrl+Alt+Shift+Up | ✓ Ctrl+Alt+Shift+Up: Previous Change |
| Restore Current Layout (`RestoreDefaultLayout`) | Shift+F12 | ✓ Shift+F12: Restore Default Layout |
| Resume Program (`Resume`) | F9 | ✓ F9: Resume Program |
| Run (`Run`) | Shift+F10 | ✓ Shift+F10: Run Selected Configuration |
| RunClass (`RunClass`) | Ctrl+Shift+F10 | ✓ Ctrl+Shift+F10: Run Current File |
| RunInspection (`RunInspection`) | Ctrl+Alt+Shift+I | ✓ Select an inspection by name or code, then run it on the current file or project |
| Run to Cursor (`RunToCursor`) | Alt+F9 | ✓ Alt+F9: Run to Cursor |
| Safe Delete… (`SafeDelete`) | Alt+Del | ✓ Alt+Del: Safe Delete… |
| Save All (`SaveAll`) | Ctrl+S | ✓ Ctrl+S: Save |
| Save As… (`SaveAs`) | Ctrl+Shift+S | ✓ Ctrl+Shift+S: Save All |
| Complete Command (`SearchEverywhere.CompleteCommand`) | Tab | ✓ handled inside the editor, list or popup |
| Next Group Element (`SearchEverywhere.NavigateToNextGroup`) | PgDown / Ctrl+Down | ✓ handled inside the editor, list or popup |
| Prev Group Element (`SearchEverywhere.NavigateToPrevGroup`) | PgUp / Ctrl+Up | ✓ handled inside the editor, list or popup |
| Next Tab (`SearchEverywhere.NextTab`) | Tab | ✓ handled inside the editor, list or popup |
| Prev Tab (`SearchEverywhere.PrevTab`) | Shift+Tab | ✓ handled inside the editor, list or popup |
| Select Item (`SearchEverywhere.SelectItem`) | Enter | ✓ handled inside the editor, list or popup |
| Select All Occurrences (`SelectAllOccurrences`) | Ctrl+Alt+Shift+J | ✓ Ctrl+Alt+Shift+J: Select All Occurrences |
| Select In… (`SelectIn`) | Alt+F1 | ✓ Alt+F1: Select In… |
| Add Selection for Next Occurrence (`SelectNextOccurrence`) | Alt+J | ✓ Alt+J: Add Selection for Next Occurrence |
| Show Options Popup for In-place Refactoring (`SelectVirtualTemplateElement`) | Alt+Shift+O | ✓ Open options for an in-progress Python extraction. |
| Send EOF (`SendEOF`) | Ctrl+D | ✓ Ctrl+D: Duplicate Line or Selection |
| Group Services by Type (`ServiceView.GroupByContributor`) | Ctrl+Alt+T | ✓ Ctrl+Alt+T: Surround With… |
| Show Services Tree (`ServiceView.ShowServices`) | Ctrl+Shift+T | ✓ Ctrl+Shift+T: New Terminal Tab |
| Unshelve… (`ShelveChanges.UnshelveWithDialog`) | Ctrl+Shift+U | ✓ Ctrl+Shift+U: Toggle Case |
| Rename… (`ShelvedChanges.Rename`) | F2 / Shift+F6 | ✓ F2: Next Highlighted Error; Shift+F6: Rename… |
| Show Bookmarks… (`ShowBookmarks`) | Shift+F11 | ✓ Shift+F11: Show Bookmarks… |
| Show List of Tabs (`ShowContent`) | Alt+Down | ✓ Alt+Down: Next Method |
| Error Description (`ShowErrorDescription`) | Ctrl+F1 | ✓ Ctrl+F1: Error Description |
| Show Execution Point (`ShowExecutionPoint`) | Alt+F10 | ✓ Alt+F10: Show Execution Point |
| File Path (`ShowFilePath`) | Ctrl+Alt+F12 | ✓ Ctrl+Alt+F12: File Path… |
| ShowFilterPopup (`ShowFilterPopup`) | Ctrl+Alt+F | ✓ Ctrl+Alt+F: Introduce Field… |
| Show Context Actions (`ShowIntentionActions`) | Alt+Return | ✓ Alt+Return: Show Intention Actions |
| ShowNavBar (`ShowNavBar`) | Alt+Home | ✓ Navigate directories and the open file's syntax outline with ← →, Backspace and Enter. |
| Show Context Menu (`ShowPopupMenu`) | CONTEXT_MENU | ✓ handled inside the editor, list or popup |
| Project Structure… (`ShowProjectStructureSettings`) | Ctrl+Alt+Shift+S | ✓ Ctrl+Alt+Shift+S: Project Structure… |
| Reformat File… (`ShowReformatFileDialog`) | Ctrl+Alt+Shift+L | ✓ Ctrl+Alt+Shift+L: Reformat File… |
| Show Search History (`ShowSearchHistory`) | Alt+down | ✓ handled inside the editor, list or popup |
| ShowSettings (`ShowSettings`) | Ctrl+Alt+S | ✓ Ctrl+Alt+S: Settings… |
| Find Usages Settings… (`ShowSettingsAndFindUsages`) | Ctrl+Alt+Shift+F7 | ✓ Choose project, open files, current file or all files and optionally include declarations |
| Go to Mnemonic… (`ShowTypeBookmarks`) | Ctrl+Shift+F11 | ✓ Ctrl+Shift+F11: Go to Mnemonic… |
| Show Usages (`ShowUsages`) | Ctrl+Alt+F7 | ✓ Ctrl+Alt+F7: Show Usages… |
| Smart Step Into (`SmartStepInto`) | Shift+F7 | ✓ Shift+F7: Smart Step Into |
| Type-Matching (`SmartTypeCompletion`) | Ctrl+Shift+Space | ✓ Ctrl+Shift+Space: Type-Matching Completion |
| Step Into (`StepInto`) | F7 | ✓ F7: Step Into |
| Step Out (`StepOut`) | Shift+F8 | ✓ Shift+F8: Step Out |
| Step Over (`StepOver`) | F8 | ✓ F8: Step Over |
| Stop (`Stop`) | Ctrl+F2 | ✓ Ctrl+F2: Stop |
| Stop Background Processes… (`StopBackgroundProcesses`) | Ctrl+Shift+F2 | ✓ Ctrl+Shift+F2: Stop Background Processes… |
| Surround With… (`SurroundWith`) | Ctrl+Alt+T | ✓ Ctrl+Alt+T: Surround With… |
| Surround with Live Template… (`SurroundWithLiveTemplate`) | Ctrl+Alt+J | ✓ Ctrl+Alt+J: Surround with Live Template… |
| Show Code Coverage Data (`SwitchCoverage`) | Ctrl+Alt+F6 | ✓ Ctrl+Alt+F6: Show Code Coverage Data |
| SwitchHeaderSource (`SwitchHeaderSource`) | F10 | ✓ Switch Header/Source |
| Switcher (`Switcher`) | Ctrl+Tab / Ctrl+Shift+Tab | ✓ Ctrl+Tab: Switcher |
| Iterate Recent Files (`SwitcherIterateItems`) | Ctrl+E | ✓ Ctrl+E: Recent Files… |
| Toggle Changed Only Files (`SwitcherRecentEditedChangedToggleCheckBox`) | Ctrl+E | ✓ Ctrl+E: Recent Files… |
| Reload All from Disk (`Synchronize`) | Ctrl+Alt+Y | ✓ Ctrl+Alt+Y: Reload All from Disk |
| Text… (`TextSearchAction`) | Ctrl+Alt+Shift+E | ✓ Ctrl+Alt+Shift+E: Search Text in Project… |
| TodoViewGroupByFlattenPackage (`TodoViewGroupByFlattenPackage`) | Ctrl+Alt+C | ✓ Ctrl+Alt+C: Introduce Constant… |
| TodoViewGroupByShowModules (`TodoViewGroupByShowModules`) | Ctrl+Alt+M | ✓ Ctrl+Alt+M: Extract Method… |
| TodoViewGroupByShowPackages (`TodoViewGroupByShowPackages`) | Ctrl+Alt+P | ✓ Ctrl+Alt+P: Introduce Parameter… |
| Toggle Bookmark (`ToggleBookmark`) | F11 | ✓ F11: Toggle Bookmark |
| ToggleBookmark0 (`ToggleBookmark0`) | Ctrl+Shift+0 | ✓ Ctrl+Shift+0: Toggle Bookmark 0 |
| ToggleBookmark1 (`ToggleBookmark1`) | Ctrl+Shift+1 | ✓ Ctrl+Shift+1: Toggle Bookmark 1 |
| ToggleBookmark2 (`ToggleBookmark2`) | Ctrl+Shift+2 | ✓ Ctrl+Shift+2: Toggle Bookmark 2 |
| ToggleBookmark3 (`ToggleBookmark3`) | Ctrl+Shift+3 | ✓ Ctrl+Shift+3: Toggle Bookmark 3 |
| ToggleBookmark4 (`ToggleBookmark4`) | Ctrl+Shift+4 | ✓ Ctrl+Shift+4: Toggle Bookmark 4 |
| ToggleBookmark5 (`ToggleBookmark5`) | Ctrl+Shift+5 | ✓ Ctrl+Shift+5: Toggle Bookmark 5 |
| ToggleBookmark6 (`ToggleBookmark6`) | Ctrl+Shift+6 | ✓ Ctrl+Shift+6: Toggle Bookmark 6 |
| ToggleBookmark7 (`ToggleBookmark7`) | Ctrl+Shift+7 | ✓ Ctrl+Shift+7: Toggle Bookmark 7 |
| ToggleBookmark8 (`ToggleBookmark8`) | Ctrl+Shift+8 | ✓ Ctrl+Shift+8: Toggle Bookmark 8 |
| ToggleBookmark9 (`ToggleBookmark9`) | Ctrl+Shift+9 | ✓ Ctrl+Shift+9: Toggle Bookmark 9 |
| Toggle Bookmark Mnemonic… (`ToggleBookmarkWithMnemonic`) | Ctrl+F11 | ✓ Ctrl+F11: Toggle Bookmark with Mnemonic… |
| Search in Selection Only (`ToggleFindInSelection`) | Ctrl+Alt+E | ✓ handled inside the editor, list or popup |
| Toggle Line Breakpoint (`ToggleLineBreakpoint`) | Ctrl+F8 | ✓ Ctrl+F8: Toggle Line Breakpoint |
| Toggle Rendered View (`ToggleRenderedDocPresentation`) | Ctrl+Alt+Q | ✓ Toggle Markdown Preview (Markdown only) |
| Toggle Temporary Line Breakpoint (`ToggleTemporaryLineBreakpoint`) | Ctrl+Alt+Shift+F8 | ✓ Ctrl+Alt+Shift+F8: Toggle Temporary Line Breakpoint |
| Type Hierarchy (`TypeHierarchy`) | Ctrl+H | ✓ Ctrl+H: Type Hierarchy |
| Unselect Occurrence (`UnselectPreviousOccurrence`) | Alt+Shift+J | ✓ Alt+Shift+J: Unselect Occurrence |
| Unwrap/Remove… (`Unwrap`) | Ctrl+Shift+Del | ✓ Ctrl+Shift+Del: Unwrap/Remove… |
| UsageFiltering.Imports (`UsageFiltering.Imports`) | Ctrl+I | ✓ Usages tree toggles import rows |
| UsageFiltering.ReadAccess (`UsageFiltering.ReadAccess`) | Ctrl+R | ✓ Usages tree toggles reads |
| UsageFiltering.WriteAccess (`UsageFiltering.WriteAccess`) | Ctrl+W | ✓ Usages tree toggles writes |
| UsageGrouping.DirectoryStructure (`UsageGrouping.DirectoryStructure`) | Ctrl+Alt+D | ✓ Usages tree groups by folders |
| UsageGrouping.FileStructure (`UsageGrouping.FileStructure`) | Ctrl+Alt+F | ✓ Usages tree groups Python references by enclosing class and function |
| UsageGrouping.FlattenModules (`UsageGrouping.FlattenModules`) | Ctrl+Alt+O | ✓ Usages tree flattens module directories |
| UsageGrouping.Module (`UsageGrouping.Module`) | Ctrl+Alt+M | ✓ Usages tree groups by top-level directory |
| UsageGrouping.UsageType (`UsageGrouping.UsageType`) | Ctrl+Alt+T | ✓ Usages tree groups by access category |
| Include (`UsageView.Include`) | Ins | ✓ Reinclude an excluded result in the Usages tree |
| Move Lines to Another Changelist… (`Vcs.MoveChangedLinesToChangelist`) | Alt+Shift+M | ✓ Alt+Shift+M moves the hunk at the caret or hunks covered by the selection. |
| VCS Operations Popup… (`Vcs.QuickListPopupAction`) | Alt+\` | ✓ Alt+\`: VCS Operations Popup… |
| Rollback Lines (`Vcs.RollbackChangedLines`) | Ctrl+Alt+Z | ✓ Ctrl+Alt+Z: Rollback Lines at Caret |
| Commit Message History (`Vcs.ShowMessageHistory`) | Ctrl+M | ✓ handled inside the editor, list or popup |
| Amend Commit (`Vcs.ToggleAmendCommitMode`) | Alt+M | ✓ handled inside the editor, list or popup |
| Show All Affected Files (`VcsHistory.ShowAllAffected`) | Alt+Shift+A | ✓ Alt+Shift+A in Git Log shows the files affected by the selected revision. |
| Next Change (`VcsShowNextChangeMarker`) | Ctrl+Alt+Shift+Down | ✓ Ctrl+Alt+Shift+Down: Next Change |
| Previous Change (`VcsShowPrevChangeMarker`) | Ctrl+Alt+Shift+Up | ✓ Ctrl+Alt+Shift+Up: Previous Change |
| View Breakpoints… (`ViewBreakpoints`) | Ctrl+Shift+F8 | ✓ Ctrl+Shift+F8: View Breakpoints… |
| Show Source (`ViewSource`) | Ctrl+Return | ✓ handled inside the editor, list or popup |
| XDebugger.AttachToProcess (`XDebugger.AttachToProcess`) | Ctrl+Alt+F5 | ✓ Ctrl+Alt+F5: Attach to Process… |
| XDebugger.JumpToTypeSource (`XDebugger.JumpToTypeSource`) | Shift+F4 | ✓ Shift+F4 in the Debug window jumps to the type's source. |
| XDebugger.NewWatch (`XDebugger.NewWatch`) | Ins | ✓ handled inside the editor, list or popup |
| XDebugger.SetValue (`XDebugger.SetValue`) | F2 | ✓ F2 in the Debug window sets the value of a variable. |
| Zoom In IDE (`ZoomInIdeAction`) | Alt+Shift+= | ✓ Alt+Shift+=: Zoom In IDE |
| Zoom Out IDE (`ZoomOutIdeAction`) | Alt+Shift+- | ✓ Alt+Shift+-: Zoom Out IDE |
