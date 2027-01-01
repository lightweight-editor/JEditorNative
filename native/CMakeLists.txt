# core：只依賴 QtCore，不碰畫面，可以單獨測試
# core: QtCore only, no widgets, testable on its own.
add_library(jeditor_core STATIC
    core/BreakpointStore.cpp
    core/DapClient.cpp
    core/DebugBridge.cpp
    core/Database.cpp
    core/database.qrc
    core/FuzzyMatch.cpp
    core/JsonRpcFraming.cpp
    core/DapInbox.cpp
    core/JavaScriptDebug.cpp
    core/javascript.qrc
    core/RpcProcess.cpp
    core/LanguageServers.cpp
    core/LspProviders.cpp
    core/ExtraLanguageServers.cpp
    core/LspClient.cpp
    core/LspManager.cpp
    core/CodeQueries.cpp
    core/LspTypes.cpp
    core/Interpreter.cpp
    core/BackgroundTasks.cpp
    core/ProjectTasks.cpp
    core/TaskStorage.cpp
    core/TaskTracker.cpp
    core/BrowserAddress.cpp
    # 系統通知的文字、節流與合併 / System notification text, rate limiting and coalescing
    core/SystemNotifications.cpp
    # IDE 內的通知記錄、合併與各群組的顯示方式 / In-IDE notification log, coalescing and per-group display
    core/Notifications.cpp
    core/Checkpoints.cpp
    core/FileIndex.cpp
    core/LaunchRequest.cpp
    core/OwnEdits.cpp
    core/Review.cpp
    core/ReviewHints.cpp
    core/SpaceChanges.cpp
    core/AgentSessions.cpp
    core/AgentLaunch.cpp
    # 各家代理的紀錄放在哪裡、怎麼讀 / Where each agent keeps its records and how they are read
    core/AgentLimitWatch.cpp
    core/AgentLimits.cpp
    core/AgentConversations.cpp
    core/AgentLogs.cpp
    core/LogState.cpp
    core/AgentStores.cpp
    core/SqliteReader.cpp
    core/AgentUsage.cpp
    core/ModelPrices.cpp
    core/PriceUpdates.cpp
    core/RunningAgents.cpp
    core/AgentHandoff.cpp
    core/AssignmentReview.cpp
    core/HandoffTeam.cpp
    core/WorkflowRun.cpp
    core/WorkflowRunFile.cpp
    core/WorkflowSession.cpp
    core/WorkflowAssignments.cpp
    core/WorkflowExchange.cpp
    core/HandoffImpact.cpp
    core/HandoffGaps.cpp
    core/HandoffPackage.cpp
    core/WorkflowSensitive.cpp
    core/HandoffReply.cpp
    core/ReplyChecklist.cpp
    core/HandoffAnchors.cpp
    core/TestConditions.cpp
    core/WorktreeOverview.cpp
    core/WorktreeComparison.cpp
    core/IntegrationDraft.cpp
    core/ReviewComments.cpp
    core/ReviewCommentFile.cpp
    core/TextSearch.cpp
    core/UsageSearch.cpp
    core/NavigationPreview.cpp
    core/Settings.cpp
    core/SettingsTransfer.cpp
    core/SettingsRepository.cpp
    core/HttpMessage.cpp
    core/McpFiles.cpp
    core/McpProtocol.cpp
    core/McpReview.cpp
    core/McpWorkflow.cpp
    core/McpCodeTools.cpp
    core/McpDiskRename.cpp
    core/ClaudeChat.cpp
    core/ClaudeModels.cpp
    core/OpenAiChat.cpp
    core/AssistantBackends.cpp
    core/WorkerPools.cpp
    # 當機報告與未存檔內容的備份 / Crash reports and backups of unsaved text
    core/CrashReport.cpp
    core/SemanticTokens.cpp
    core/WorkspaceDiagnostics.cpp
    core/CrashRecovery.cpp
    core/UpdateCheck.cpp
    core/MicroPython.cpp
    core/SharedText.cpp
    core/AgentTools.cpp
    core/NotebookWidgets.cpp
    core/LineModel.cpp
    core/PerfScript.cpp
    core/LocalModel.cpp
    core/SecureChannel.cpp
    core/ProcessStats.cpp
    core/ScratchFiles.cpp
    core/ProjectRoot.cpp
    core/ProjectScan.cpp
    core/CrowdedFolders.cpp
    core/ProjectWatcher.cpp
    core/ProjectLayout.cpp
    core/ProjectViews.cpp
    core/ProjectFileChange.cpp
    core/NavigationHistory.cpp
    core/ClosedTabs.cpp
    core/PathReference.cpp
    core/Emmet.cpp
    core/EmmetCss.cpp
    core/TextIndent.cpp
    core/RunConfig.cpp
    # Django、Flask 與 FastAPI 的執行設定與專案範本 / Django, Flask and FastAPI run configurations and templates
    core/FrameworkRun.cpp
    core/FrameworkTemplates.cpp
    core/RunAnything.cpp
    core/BeforeLaunch.cpp
    core/WorkflowCheckPlan.cpp
    core/RemoteHost.cpp
    core/ClientProcess.cpp
    core/PlainUploads.cpp
    core/RemoteJobs.cpp
    core/RemoteMirror.cpp
    # 遠端專案的執行、測試與覆蓋率 / Runs, tests and coverage of a remote project
    core/RemoteRun.cpp
    core/DevContainer.cpp
    core/DockerContainers.cpp
    core/WorkContexts.cpp
    core/Deployment.cpp
    core/Lessons.cpp
    core/IssueTasks.cpp
    core/MergeRequests.cpp
    core/PageElement.cpp
    core/PullRequests.cpp
    core/PullRequestFeedback.cpp
    core/remote.qrc
    core/ChangeLists.cpp
    core/GitCommit.cpp
    core/GitPatch.cpp
    # Shelf：具名修補檔的存取與 git apply / The Shelf: named patches and git apply
    core/GitShelf.cpp
    core/GitWorker.cpp
    core/GitWorktrees.cpp
    core/WorktreeCleanup.cpp
    core/WslAgents.cpp
    core/WorktreeFiles.cpp
    core/GitHistory.cpp
    core/GitGraph.cpp
    core/LocalHistory.cpp
    core/ConsoleInput.cpp
    core/ConsoleVariables.cpp
    core/DataView.cpp
    core/console.qrc
    core/ConsoleProcess.cpp
    core/ProcessTree.cpp
    core/ProcessList.cpp
    core/AgentLoad.cpp
    core/TestRunnerScript.cpp
    core/Notebook.cpp
    core/NotebookKernel.cpp
    core/Coverage.cpp
    core/ChartData.cpp
    core/Profiler.cpp
    core/ProfileQuery.cpp
    core/ProfileSession.cpp
    core/profile.qrc
    core/ProjectLifecycle.cpp
    core/RopeBridge.cpp
    core/RefactorPlan.cpp
    core/RefactorItems.cpp
    core/refactor.qrc
    core/CodeInspection.cpp
    core/InspectionRules.cpp
    core/inspections.qrc
    core/AnsiText.cpp
    core/EditorGuides.cpp
    core/EditorViewOptions.cpp
    core/ExternalDocs.cpp
    core/InlayHints.cpp
    core/InlineDebugValues.cpp
    core/EditorNavigation.cpp
    core/RecentLocations.cpp
    core/LspNavigation.cpp
    core/ReplaceInFiles.cpp
    core/JsonTranslator.cpp
    core/Packages.cpp
    core/PythonPackages.cpp
    # 套件需求檢查與 Sync Python Requirements / The requirements check and Sync Python Requirements
    core/Requirements.cpp
    core/RequirementsFiles.cpp
    # HTTP Client：.http 檔、環境檔、curl 參數與回應紀錄 / The HTTP Client: .http files, environments, curl and history
    core/HttpHandlers.cpp
    core/HttpRequests.cpp
    core/HttpResponses.cpp
    core/PythonInstaller.cpp
    core/TextTransforms.cpp
    core/KeymapShortcuts.cpp
    core/MinimapLayout.cpp
    core/JsonFormat.cpp
    core/JsonPath.cpp
    core/JsonPathQuery.cpp
    core/JsonPathEvaluation.cpp
    core/JsonPathFilters.cpp
    core/TextEncodings.cpp
    core/LargeFile.cpp
    core/FileSave.cpp
    core/Snippets.cpp
    core/SnippetCatalog.cpp
    core/SnippetExpansion.cpp
    core/SelectionRanges.cpp
    core/PluginRegistry.cpp
    core/PluginCommands.cpp
    core/PluginExecution.cpp
    core/PluginMarketplace.cpp
    core/PluginFiles.cpp
    core/EditorConfig.cpp
    core/EnvironmentOverrides.cpp
    core/LanguageRegistry.cpp
    plugins/plugins.qrc
    core/LspFeatures.cpp
    core/TodoScan.cpp
    core/CaseSequence.cpp
    core/SequenceTrial.cpp
    core/SequencePackage.cpp
    core/SequenceRule.cpp
    core/PytestResults.cpp
    core/PytestDebug.cpp
    core/PytestDebug.h
    core/ColorScheme.cpp
    core/AppearanceCatalog.cpp
    core/FileKinds.cpp
    core/ToolWindowLayout.cpp
    core/UiTones.cpp
    core/Comparison.cpp
    core/GitParse.cpp
    # 主工具列專案與 VCS 小工具的純邏輯 / The pure logic of the main toolbar's project and VCS widgets
    core/MainToolbarModel.cpp
    # 合併衝突：三方合併與以一邊解決 / Merge conflicts: three-way merge and taking a side
    core/MergeConflicts.cpp
    core/GitRepository.cpp
    # 互動式變基：待辦清單與不開編輯器的執行 / Interactive rebase: the todo and running it without an editor
    core/GitRebase.cpp
    core/PtyProcess.cpp
    core/TerminalKeys.cpp
    # 終端機的滑鼠回報與調整大小時的重新排行 / Terminal mouse reporting and reflow on resize
    core/TerminalMouse.cpp
    core/TerminalReflow.cpp
    core/VtScreen.cpp
)
target_include_directories(jeditor_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(jeditor_core PUBLIC JEDITOR_VERSION="${JEDITOR_FULL_VERSION}")
target_link_libraries(jeditor_core PUBLIC Qt6::Core Qt6::Concurrent)
if(WIN32)
    # 共同編輯的 AES-GCM 用 Windows CNG / Shared editing's AES-GCM uses Windows CNG.
    target_link_libraries(jeditor_core PRIVATE bcrypt)
else()
    # 其他平台用 OpenSSL 的 libcrypto（最上層 find_package）/ Elsewhere OpenSSL's libcrypto (found at the top level).
    target_link_libraries(jeditor_core PRIVATE OpenSSL::Crypto)
endif()

add_library(jeditor_run STATIC
    ui/RunJobs.cpp
    ui/DebugSession.cpp
    ui/DebugTargets.cpp
    ui/SharedDebug.cpp
    ui/McpRunTools.cpp
)
target_link_libraries(jeditor_run PUBLIC jeditor_core)

add_executable(JEditorMcp app/McpServer.cpp app/McpRelay.cpp app/HeadlessMcp.cpp app/HeadlessRun.cpp app/HeadlessCode.cpp)
target_link_libraries(JEditorMcp PRIVATE jeditor_run Qt6::Network)
if(WIN32)
    add_custom_command(TARGET JEditorMcp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Qt6::Core>" "$<TARGET_FILE:Qt6::Network>"
                "$<TARGET_FILE_DIR:JEditorMcp>"
        VERBATIM)
endif()
install(TARGETS JEditorMcp RUNTIME DESTINATION jeditor_native)
if(JEDITOR_MCP_ONLY)
    if(WIN32)
        install(FILES "$<TARGET_FILE:Qt6::Core>" "$<TARGET_FILE:Qt6::Network>" DESTINATION jeditor_native)
    else()
        set_property(TARGET JEditorMcp PROPERTY INSTALL_RPATH_USE_LINK_PATH TRUE)
    endif()
    return()
endif()

target_sources(jeditor_core PRIVATE
    core/WorkflowData.cpp
    core/WorkflowEdit.cpp
    core/WorkflowFormat.cpp
    core/WorkflowImport.cpp
    core/WorkflowLibrary.cpp
    core/WorkflowLists.cpp
    core/WorkflowMerge.cpp
    core/WorkflowSources.cpp
    core/WorkflowValidation.cpp)
target_link_libraries(jeditor_core PRIVATE workflow_yaml)
qt_add_resources(jeditor_core workflow_licenses PREFIX "/licenses/libyaml" BASE "${libyaml_SOURCE_DIR}"
    FILES "${libyaml_SOURCE_DIR}/License")

# 把 Tree-sitter 的高亮查詢嵌進程式，執行時不必找檔案
# Embed the Tree-sitter highlight query so nothing has to be found on disk at run time.
file(READ ${JEDITOR_PYTHON_HIGHLIGHTS} _grammar_query)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/syntax/queries/python_extra.scm _extra_query)
set(_query_header ${CMAKE_CURRENT_BINARY_DIR}/generated/PythonHighlightsQuery.inc)
file(WRITE ${_query_header}.tmp
    "// Generated by native/CMakeLists.txt from tree-sitter-python's highlights.scm.\n"
    "static const char kPythonHighlightsGrammar[] = R\"JEQ(${_grammar_query})JEQ\";\n"
    "static const char kPythonHighlightsExtra[] = R\"JEQ(${_extra_query})JEQ\";\n")
file(COPY_FILE ${_query_header}.tmp ${_query_header} ONLY_IF_DIFFERENT)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${JEDITOR_PYTHON_HIGHLIGHTS} ${CMAKE_CURRENT_SOURCE_DIR}/syntax/queries/python_extra.scm)

add_library(jeditor_syntax STATIC
    syntax/DocumentMirror.cpp
    syntax/EditorAnalysis.cpp
    syntax/EmbeddedCode.cpp
    syntax/LanguageInjection.cpp
    syntax/Spelling.cpp
    syntax/SyntaxTree.cpp
    syntax/PluginSyntax.cpp
    syntax/HighlightQuery.cpp
    syntax/SemanticHighlighter.cpp
    syntax/TreeSitterHighlighter.cpp
    syntax/RuleHighlighter.cpp
    syntax/RuleHighlighting.cpp
    syntax/TextMate.cpp
    syntax/TextMateImport.cpp
    syntax/TextMateLexer.cpp
    syntax/TextMateReader.cpp
    syntax/PythonScopes.cpp
    syntax/PythonClassInfo.cpp
    syntax/PythonPackage.cpp
    syntax/PythonIntentions.cpp
    syntax/PythonIntentionsLogic.cpp
    syntax/PythonIntentionsStrings.cpp
    syntax/PythonIntentionsCode.cpp
    syntax/PythonIntentionsParams.cpp
    syntax/PythonIntentionsImports.cpp
    syntax/PythonEditing.cpp
    syntax/SyntaxOutline.cpp
    syntax/SyntaxNavigation.cpp
    syntax/PythonRelations.cpp
    syntax/PythonInterfaceChanges.cpp
    syntax/PythonEndpoints.cpp
    syntax/PythonRouteFacts.cpp
    syntax/PythonDiagram.cpp
    syntax/PythonProjectIndex.cpp
    syntax/PythonProjectScan.cpp
    syntax/PythonRoutes.cpp
    syntax/PythonRouteScan.cpp
    syntax/SyntaxSelection.cpp
    # 結構化搜尋與取代的比對器 / The structural search and replace matcher
    syntax/StructuralSearch.cpp
    # pytest fixture 的索引與解析 / The pytest fixture index and resolution
    syntax/PytestFixtures.cpp
    syntax/PytestFixtureScope.cpp
)
target_include_directories(jeditor_syntax PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(jeditor_syntax PUBLIC jeditor_core Qt6::Gui tree_sitter PRIVATE tree_sitter_python)

add_library(jeditor_ui STATIC
    ui/Theme.cpp
    ui/CodeEditor.cpp
    ui/CodeVisionLayout.cpp
    ui/CodeVision.cpp
    ui/LargeFileEditor.cpp
    ui/DatabasePanel.cpp
    ui/JsonPathPanel.cpp
    ui/DatabaseSettingsPage.cpp
    ui/RemoteInterpretersPage.cpp
    ui/RemoteHostsPanel.cpp
    ui/MainWindowRemote.cpp
    ui/DebugPanel.cpp
    ui/DebugTypeSource.cpp
    ui/EditorLsp.cpp
    ui/EditorCompletion.cpp
    ui/EditorFormatting.cpp
    ui/FindBar.cpp
    ui/QuickOpenDialog.cpp
    ui/ProblemsPanel.cpp
    ui/RunPanel.cpp
    ui/ConsoleOutput.cpp
    ui/ReplaceJob.cpp
    ui/SearchPanel.cpp
    ui/StructuralSearchDialog.cpp
    ui/MainWindowStructuralSearch.cpp
    ui/TaskIndicator.cpp
    ui/TasksPanel.cpp
    ui/TaskDialogs.cpp
    # 系統匣圖示與系統通知 / The system tray icon and system notifications
    ui/TrayIcon.cpp
    # 通知中心、泡泡、Notifications 工具視窗與設定頁 / Notification centre, balloons, tool window and settings page
    ui/NotificationCenter.cpp
    ui/NotificationsPanel.cpp
    ui/LocationsPanel.cpp
    ui/UsagePanel.cpp
    ui/PytestFixtureAssist.cpp
    ui/TerminalWidget.cpp
    ui/TerminalPanel.cpp
    ui/PythonConsolePage.cpp
    ui/ConsoleVariablesPanel.cpp
    ui/DataViewPanel.cpp
    ui/EditorGit.cpp
    ui/CompareDialog.cpp
    ui/DiffView.cpp
    ui/ReviewPanel.cpp
    ui/ReviewCommentBar.cpp
    ui/ReviewHintList.cpp
    ui/MainWindowReview.cpp
    ui/MainWindowAgents.cpp
    ui/MainWindowAgentQueue.cpp
    ui/MainWindowConversations.cpp
    ui/AgentMonitor.cpp
    ui/AgentConversationsView.cpp
    ui/AgentLaunchForm.cpp
    ui/AgentPanel.cpp
    ui/AgentHandoffDialog.cpp
    ui/WorkflowLink.cpp
    ui/AgentWorkflows.cpp
    ui/WorkflowActions.cpp
    ui/WorkflowBoard.cpp
    ui/WorkflowChoices.cpp
    ui/WorkflowDelivery.cpp
    ui/WorkflowLifecycle.cpp
    ui/WorkflowShelf.cpp
    ui/WorkflowTransfer.cpp
    ui/HandoffSplit.cpp
    ui/HandoffInbox.cpp
    ui/HandoffReassign.cpp
    ui/AssignmentReviewDialog.cpp
    ui/HandoffOpinions.cpp
    ui/HandoffIntegration.cpp
    ui/HandoffImpactView.cpp
    ui/HandoffQuestions.cpp
    ui/CaseCoverage.cpp
    ui/HandoffTransfer.cpp
    ui/HandoffReplies.cpp
    ui/CaseComparison.cpp
    ui/RerunDialog.cpp
    ui/CaseSequenceDialog.cpp
    ui/SequenceRuns.cpp
    ui/SequenceHandoff.cpp
    ui/SequenceTransfer.cpp
    ui/SequenceReplies.cpp
    ui/SequenceDebug.cpp
    ui/SequenceVerification.cpp
    ui/SequenceCheckDialog.cpp
    ui/SequenceRuns.h
    ui/RerunPlan.cpp
    ui/WorktreePairs.cpp
    ui/WorktreePairs.h
    ui/AgentHandoffHistory.cpp
    ui/AgentHandoffWorkflow.cpp
    ui/WorkflowWidgets.cpp
    ui/WorkflowRows.cpp
    ui/WorkflowPicker.cpp
    ui/WorkflowEditor.cpp
    ui/WorkflowStepForm.cpp
    ui/AgentInbox.cpp
    ui/DebugHandoff.cpp
    ui/AgentHandoffTerms.cpp
    ui/AgentHandoffAcceptance.cpp
    ui/AgentLimitsView.cpp
    ui/AgentUsageView.cpp
    ui/AgentWatch.cpp
    ui/ChangeTreeModel.cpp
    ui/CommitLists.cpp
    ui/CommitPanel.cpp
    ui/ShelfPanel.cpp
    # 合併衝突的清單與三方合併視窗 / The conflict list and the three-way merge window
    ui/ConflictsDialog.cpp
    ui/MergeDialog.cpp
    ui/GitIntegration.cpp
    # Git › Rebase… 與互動式變基視窗 / Git › Rebase… and the interactive rebase window
    ui/GitRebaseFlow.cpp
    ui/GitWorktreeDialogs.cpp
    ui/IssueBrowser.cpp
    ui/WorktreeCleanupDialog.cpp
    ui/WorktreeComparisonDialog.cpp
    ui/IntegrationDraftDialog.cpp
    ui/IntegrationDraftDialog.h
    ui/InteractiveRebaseDialog.cpp
    # 主工具列的專案與 VCS 小工具、分支彈出選單 / The main toolbar's project and VCS widgets and the branch popup
    ui/MainToolbarWidgets.cpp
    ui/MainWindow.cpp
    ui/MarkdownPane.cpp
    ui/PreviewDocument.cpp
    ui/NotebookOutput.cpp
    ui/NotebookWindow.cpp
    ui/PluginSettingsPages.cpp
    ui/MainWindowCode.cpp
    ui/MainWindowEdit.cpp
    ui/MainWindowExclusions.cpp
    ui/MainWindowExternalChanges.cpp
    ui/MainWindowNavigate.cpp
    ui/MainWindowProjectLifecycle.cpp
    ui/branding.qrc
    ui/WelcomePage.cpp
    ui/NewProjectDialog.cpp
    ui/MainWindowProfile.cpp
    ui/ProfilePanel.cpp
    ui/ProfileResults.cpp
    ui/ChartPanel.cpp
    ui/ChartView.cpp
    ui/CoveragePanel.cpp
    ui/CoverageRun.cpp
    ui/ProjectSettingsPages.cpp
    ui/NavigationActions.cpp
    ui/NavigationBar.cpp
    ui/NavigationEditing.cpp
    ui/NavigationLsp.cpp
    ui/NavigationRelations.cpp
    ui/NavigationPopups.cpp
    ui/EditorKeyActions.cpp
    ui/HierarchyPanel.cpp
    ui/BookmarksPanel.cpp
    ui/EditingTools.cpp
    ui/TextActions.cpp
    ui/SnippetController.cpp
    ui/SnippetLibrary.cpp
    ui/MacroRecorder.cpp
    ui/UsageHighlighter.cpp
    ui/EditorLspHighlights.cpp
    ui/EditorLspActions.cpp
    ui/EditorLspIntentions.cpp
    ui/MainWindowIntentions.cpp
    ui/PythonTypingAssist.cpp
    ui/FoldingController.cpp
    ui/MultiCursor.cpp
    ui/SignatureHelpPopup.cpp
    ui/EditorOutline.cpp
    ui/StructurePanel.cpp
    ui/TodoPanel.cpp
    ui/EndpointsPanel.cpp
    ui/SettingsTransferDialog.cpp
    ui/DiagramPanel.cpp
    ui/DockerPanel.cpp
    ui/MainWindowNavigation.cpp
    ui/MainWindowTabs.cpp
    ui/MainWindowProject.cpp
    ui/MainWindowRun.cpp
    ui/MainWindowRunFrameworks.cpp
    # Run Anything（連按兩下 Ctrl）/ Run Anything (double Ctrl)
    ui/MainWindowRunAnything.cpp
    ui/DoubleTapFilter.cpp
    ui/RunAnythingPopup.cpp
    ui/MainWindowPython.cpp
    ui/PythonDiscovery.cpp
    # Python Packages 工具視窗與位元組碼 / The Python Packages tool window and bytecode
    ui/MainWindowPackages.cpp
    ui/PyPiClient.cpp
    ui/PackageListing.cpp
    ui/PythonPackagesPanel.cpp
    ui/RequirementsInspector.cpp
    ui/SyncRequirementsDialog.cpp
    # HTTP Client 的執行標記、環境橫幅與工具視窗 / The HTTP Client's run markers, environment banner and tool window
    ui/MainWindowHttpClient.cpp
    ui/HttpClient.cpp
    ui/HttpClientPanel.cpp
    ui/BytecodeViewer.cpp
    ui/DownloadPythonDialog.cpp
    ui/MainWindowExtras.cpp
    ui/MainWindowPlugins.cpp
    ui/PluginCommands.cpp
    ui/PluginJobs.cpp
    ui/PluginMarketplaceWidget.cpp
    ui/MainWindowTests.cpp
    ui/TestsPanel.cpp
    ui/WorkflowChecks.cpp
    ui/WorkflowChecks.h
    ui/WorkflowCheckJob.cpp
    ui/WorkflowCheckEvidence.cpp
    ui/HandoffTests.cpp
    ui/GitExtras.cpp
    ui/BreakpointDialog.cpp
    ui/PlotsPanel.cpp
    ui/PlotImages.cpp
    ui/RunConfigDialog.cpp
    ui/GitLogPanel.cpp
    ui/BreakpointsListDialog.cpp
    ui/LocalHistoryDialog.cpp
    ui/RecentChangesDialog.cpp
    ui/MainWindowTools.cpp
    ui/MainWindowScratch.cpp
    ui/MainWindowContexts.cpp
    ui/MainWindowPullRequests.cpp
    ui/MainWindowNotifications.cpp
    ui/RecoveryController.cpp
    ui/SemanticColors.cpp
    ui/UpdateChecker.cpp
    ui/PullRequestsForge.cpp
    ui/PullRequestFeedbackViews.cpp
    ui/PullRequestsPanel.cpp
    ui/MainWindowDeployment.cpp
    ui/DeploymentQueue.cpp
    ui/UploadPassword.cpp
    ui/LearnPanel.cpp
    ui/DatabaseDiagram.cpp
    ui/McpBridge.cpp
    ui/MainWindowMcpCode.cpp
    ui/MainWindowMcpTests.cpp
    ui/MainWindowMcpDebug.cpp
    ui/SharedDebugBar.cpp
    ui/MainWindowMcp.cpp
    ui/WorkflowShareDialog.cpp
    ui/MainWindowShare.cpp
    ui/MainWindowRemoteDev.cpp
    ui/RemoteInstall.cpp
    ui/DevContainerSession.cpp
    ui/MainWindowDevContainer.cpp
    ui/MainWindowAgent.cpp
    ui/MainWindowLocalCompletion.cpp
    ui/MainWindowSettingsSync.cpp
    ui/MainWindowPerf.cpp
    ui/PerfRunner.cpp
    ui/LocalModelCompletion.cpp
    ui/ImageViewer.cpp
    ui/ImageComparison.cpp
    ui/HelperProcess.cpp
    ui/MediaPlayerClient.cpp
    ui/BrowserClient.cpp
    ui/MainWindowMedia.cpp
    ui/NotebookWidgetView.cpp
    ui/WidgetHostClient.cpp
    ui/ShareSession.cpp
    ui/AssistantPanel.cpp
    ui/MicroPythonPanel.cpp
    ui/MenuLayout.cpp
    ui/MainWindowMenuLayout.cpp
    ui/MainWindowContextMenu.cpp
    ui/AiCompletion.cpp
    ui/ToolExport.cpp
    ui/MainWindowToolTabs.cpp
    ui/SettingsDialog.cpp
    ui/Breadcrumbs.cpp
    ui/EditorDecorations.cpp
    ui/EditorAssist.cpp
    ui/FragmentEditor.cpp
    ui/EditorScopes.cpp
    ui/EditorSplit.cpp
    ui/EditorViewPage.cpp
    ui/InlayHintsController.cpp
    ui/InlineDebugValuesController.cpp
    ui/InlineSuggestion.cpp
    ui/InputMethodCaret.cpp
    ui/MainWindowView.cpp
    ui/MainWindowViewModes.cpp
    ui/RunGutter.cpp
    ui/StickyLines.cpp
    ui/Minimap.cpp
    ui/LinterLsp.cpp
    ui/EditorLspRefactor.cpp
    ui/RefactorDialogs.cpp
    ui/RefactorIntegration.cpp
    ui/RefactorJobs.cpp
    ui/RefactorFiles.cpp
    ui/RefactorCleanup.cpp
    ui/RefactorGenerate.cpp
    ui/InspectionActions.cpp
    ui/MainWindowRefactor.cpp
    ui/AdaptiveStyle.cpp
    ui/ActionRow.cpp
    ui/EmptyEditor.cpp
    ui/EmptyHint.cpp
    ui/FlatPainter.cpp
    ui/MainMenuBar.cpp
    ui/TabPageRow.cpp
    ui/ToolDock.cpp
    ui/ToolWindows.cpp
    ui/FlatControls.cpp
    ui/IconPaths.cpp
    ui/Icons.cpp
    ui/WindowChrome.cpp
    ui/InterpreterPage.cpp
    i18n/i18n.qrc
    ui/ProjectView.cpp
    ui/ProjectStructurePage.cpp
    ui/AppearanceMenu.cpp
    ui/AppearancePage.cpp
    ui/MainWindowDebug.cpp
    ui/MainWindowJavaScript.cpp
    app/Application.cpp
)
target_link_libraries(jeditor_ui PUBLIC jeditor_syntax jeditor_run Qt6::Widgets)
if(WIN32)
    # SetCurrentProcessExplicitAppUserModelID：工作列圖示 / The taskbar identity.
    # dwmapi：標題列顏色與選單圓角 / dwmapi: title bar colours and rounded menus.
    target_sources(jeditor_ui PRIVATE ui/ExplorerMenu.cpp ui/ExplorerExtension.cpp ui/FileAssociations.cpp ui/OpenWithDefault.cpp)
    target_link_libraries(jeditor_ui PRIVATE shell32 dwmapi advapi32 ole32)
    if(MSVC AND CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
        add_subdirectory(explorer)
    endif()
else()
    # 找模組所在資料夾用 dladdr；glibc 2.34 以前在 libdl / moduleDirectory uses dladdr, in libdl before glibc 2.34.
    target_link_libraries(jeditor_ui PRIVATE ${CMAKE_DL_LIBS})
endif()

# Linux 與 macOS 上決定要不要把 Qt 帶進套件：系統的 Qt（/usr 底下，例如 Raspberry Pi OS 的套件；macOS 上 Homebrew
# 的 Qt）由系統負責，另外裝的 Qt（aqtinstall）要帶，套件才能搬到別台機器
# Whether Qt is bundled into the package on Linux and macOS: a system Qt (under /usr, such as Raspberry Pi OS
# packages; Homebrew's Qt on macOS) is the system's business; a separately installed Qt (aqtinstall) is bundled so
# the package can move to another machine.
if(UNIX)
    get_target_property(_qt_core_location Qt6::Core LOCATION)
    if(_qt_core_location MATCHES "^/usr/" OR (APPLE AND _qt_core_location MATCHES "^/opt/homebrew/"))
        set(_bundle_qt_default OFF)
    else()
        set(_bundle_qt_default ON)
    endif()
    option(JEDITOR_BUNDLE_QT "Copy Qt's libraries and plugins into the installed package (Linux, macOS)"
           ${_bundle_qt_default})
endif()

# 安裝後的程式先找套件的 lib/（帶進來的 Qt）；不帶 Qt 時記住建置時連結的 Qt 位置。macOS 的 @loader_path 和 Linux 的
# $ORIGIN 一樣是程式自己所在的資料夾
# Installed binaries look in the package's lib/ (the bundled Qt) first; without bundling they remember where the Qt
# they were linked against lives. On macOS @loader_path is, like $ORIGIN on Linux, the binary's own folder.
function(jeditor_set_install_rpath)
    if(UNIX)
        if(JEDITOR_BUNDLE_QT AND APPLE)
            set_target_properties(${ARGN} PROPERTIES INSTALL_RPATH "@loader_path/lib")
        elseif(JEDITOR_BUNDLE_QT)
            set_target_properties(${ARGN} PROPERTIES INSTALL_RPATH "$ORIGIN/lib")
        else()
            set_target_properties(${ARGN} PROPERTIES INSTALL_RPATH_USE_LINK_PATH TRUE)
        endif()
    endif()
endfunction()

# webview/ 與 media/ 裡的輔助程式往上一層找同一份 lib/，編輯器與輔助程式共用 Qt 的基本函式庫，不必各帶一份。
# macOS 的套件不含這些輔助程式，自己建置時用建置時的 Qt
# The helpers in webview/ and media/ look one folder up for the same lib/, so the editor and the helpers share Qt's
# base libraries instead of shipping them twice. The macOS package has no such helpers; there they use the Qt they
# were built against.
function(jeditor_set_subfolder_rpath target)
    if(UNIX)
        if(JEDITOR_BUNDLE_QT AND NOT APPLE)
            set_target_properties(${target} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
        else()
            set_target_properties(${target} PROPERTIES INSTALL_RPATH_USE_LINK_PATH TRUE)
        endif()
    endif()
endfunction()

add_executable(JEditorDocs app/DocumentServer.cpp)
target_link_libraries(JEditorDocs PRIVATE jeditor_core)
if(WIN32)
    # 讓測試和獨立啟動直接找到相符的 QtCore，不必修改全域 PATH。
    # Keep standalone stdio launches and tests independent of the user's PATH.
    add_custom_command(TARGET JEditorDocs POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Qt6::Core>" "$<TARGET_FILE_DIR:JEditorDocs>"
        VERBATIM)
endif()
install(TARGETS JEditorDocs RUNTIME DESTINATION jeditor_native)

# 共同編輯的網路端：同樣是獨立程式，只在使用者開始或加入工作階段時啟動
# The network side of shared editing: also a separate program, started only when the user hosts or joins a session.
add_executable(JEditorShare app/ShareServer.cpp)
target_link_libraries(JEditorShare PRIVATE jeditor_core Qt6::Network)
install(TARGETS JEditorShare RUNTIME DESTINATION jeditor_native)
jeditor_set_install_rpath(JEditorDocs JEditorMcp JEditorShare)
if(WIN32)
    # Linux 上 QtNetwork 由 cmake/DeployQtLinux.cmake 跟著輔助程式的相依一起帶
    # On Linux QtNetwork comes with the helpers' dependencies through cmake/DeployQtLinux.cmake.
    install(FILES "$<TARGET_FILE:Qt6::Network>" DESTINATION jeditor_native)
endif()

# 自帶 JavaScript 的 Jupyter 元件：獨立程式，WebEngine 與它的檔案放在 webview 子資料夾，編輯器不載入
# Jupyter widgets with their own JavaScript: a separate program; WebEngine and its files live in a webview subfolder
# the editor never loads.
if(TARGET Qt6::WebEngineWidgets AND TARGET Qt6::WebChannel)
    # 元件管理器的 JavaScript 依版本與 SHA-256 固定，建置時下載並嵌進程式
    # The widget manager's JavaScript is pinned by version and SHA-256, downloaded at build time and embedded.
    set(_webview_assets "${CMAKE_CURRENT_BINARY_DIR}/webview")
    file(DOWNLOAD "https://cdnjs.cloudflare.com/ajax/libs/require.js/2.3.4/require.min.js" "${_webview_assets}/require.min.js"
         EXPECTED_HASH SHA256=01ed95cffe1e3dd22ee99c88ff9646b189dbfa6d0994e98a3e3b7a5d9f492640)
    file(DOWNLOAD "https://cdn.jsdelivr.net/npm/@jupyter-widgets/html-manager@1.0.15/dist/embed-amd.js" "${_webview_assets}/embed-amd.js"
         EXPECTED_HASH SHA256=ca87dff57c70ffb2658794fde0eab0e27e5f5472a1f5df7ab2b08e1039fc4b72)
    configure_file(app/webview/widget.html "${_webview_assets}/widget.html" COPYONLY)
    configure_file(app/webview/host.js "${_webview_assets}/host.js" COPYONLY)
    add_executable(JEditorWidgets WIN32 app/WidgetHost.cpp)
    qt_add_resources(JEditorWidgets webview PREFIX "/webview" BASE "${_webview_assets}"
                     FILES "${_webview_assets}/widget.html" "${_webview_assets}/host.js" "${_webview_assets}/require.min.js"
                           "${_webview_assets}/embed-amd.js")
    target_link_libraries(JEditorWidgets PRIVATE Qt6::WebEngineWidgets Qt6::WebChannel)
    install(TARGETS JEditorWidgets RUNTIME DESTINATION jeditor_native/webview)
    # Linux 上 WebEngine 的行程、資源與 qt.conf 由 cmake/DeployQtLinux.cmake 放進 webview/
    # On Linux cmake/DeployQtLinux.cmake puts WebEngine's process, resources and qt.conf into webview/.
    jeditor_set_subfolder_rpath(JEditorWidgets)
    if(WIN32)
        get_target_property(_widgets_qmake Qt6::qmake IMPORTED_LOCATION)
        get_filename_component(_widgets_qt_bin ${_widgets_qmake} DIRECTORY)
        # NMEA 定位外掛要 QtSerialPort，元件用不到序列埠的 GPS，不帶它就不用多帶一個 DLL
        # The NMEA position plugin needs QtSerialPort; widgets never read a serial GPS, so it stays out with its DLL.
        install(CODE "
            file(REMOVE \"\${CMAKE_INSTALL_PREFIX}/jeditor_native/webview/position/qtposition_nmea.dll\")
            execute_process(
                COMMAND \"${_widgets_qt_bin}/windeployqt.exe\" --no-system-d3d-compiler --no-opengl-sw --no-compiler-runtime
                        --no-quick-import --exclude-plugins qtposition_nmea
                        --skip-plugin-types generic,iconengines,networkinformation,tls,qmltooling
                        \"\${CMAKE_INSTALL_PREFIX}/jeditor_native/webview/$<TARGET_FILE_NAME:JEditorWidgets>\"
                COMMAND_ERROR_IS_FATAL ANY)
        ")
    endif()

    # 網頁瀏覽器：和 JEditorWidgets 放在同一個資料夾，共用上面部署的 WebEngine 檔案，所以不再跑一次 windeployqt。
    # 網址列的規則只有一個只用 QtCore 的檔案，直接編進來，不連結整個 core 函式庫。
    # The web browser: beside JEditorWidgets, sharing the WebEngine files deployed above, so windeployqt does not run
    # again. The address bar's rules are one QtCore-only file compiled in directly instead of linking the whole core.
    add_executable(JEditorBrowser WIN32 app/BrowserHost.cpp app/ElementPicker.cpp core/BrowserAddress.cpp)
    qt_add_resources(JEditorBrowser browser PREFIX "/browser" BASE app/webview FILES app/webview/picker.js)
    target_include_directories(JEditorBrowser PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(JEditorBrowser PRIVATE Qt6::WebEngineWidgets)
    install(TARGETS JEditorBrowser RUNTIME DESTINATION jeditor_native/webview)
    jeditor_set_subfolder_rpath(JEditorBrowser)
endif()

# 音訊與影片播放器：獨立程式，Qt Multimedia 與 FFmpeg 放在 media 子資料夾，編輯器不載入
# The audio and video player: a separate program; Qt Multimedia and FFmpeg live in a media subfolder the editor never
# loads.
if(TARGET Qt6::MultimediaWidgets)
    add_executable(JEditorMedia WIN32 app/MediaPlayer.cpp)
    target_link_libraries(JEditorMedia PRIVATE Qt6::MultimediaWidgets)
    install(TARGETS JEditorMedia RUNTIME DESTINATION jeditor_native/media)
    jeditor_set_subfolder_rpath(JEditorMedia)
    if(WIN32)
        get_target_property(_media_qmake Qt6::qmake IMPORTED_LOCATION)
        get_filename_component(_media_qt_bin ${_media_qmake} DIRECTORY)
        install(CODE "
            execute_process(
                COMMAND \"${_media_qt_bin}/windeployqt.exe\" --no-translations --no-system-d3d-compiler --no-opengl-sw
                        --no-compiler-runtime --no-quick-import
                        --skip-plugin-types generic,iconengines,imageformats,networkinformation,tls
                        \"\${CMAKE_INSTALL_PREFIX}/jeditor_native/media/$<TARGET_FILE_NAME:JEditorMedia>\"
                COMMAND_ERROR_IS_FATAL ANY)
        ")
    endif()
endif()

if(JEDITOR_BUILD_APP)
    add_executable(jeditor_app WIN32 app/main.cpp)
    target_link_libraries(jeditor_app PRIVATE jeditor_ui)
    set_target_properties(jeditor_app PROPERTIES OUTPUT_NAME JEditorNative)
endif()

if(JEDITOR_BUILD_PYTHON_MODULE)
    # 穩定 ABI（abi3）：同一個 _core.pyd（Linux 上是 _core.abi3.so）可在 Python 3.11 ～ 3.14 載入。
    # Development.SABIModule 要 CMake 3.26 以上。
    # Stable ABI (abi3): one _core.pyd (_core.abi3.so on Linux) loads on Python 3.11 to 3.14.
    # Development.SABIModule needs CMake 3.26 or later.
    find_package(Python 3.11 REQUIRED COMPONENTS Interpreter Development.SABIModule)
    Python_add_library(_core MODULE USE_SABI 3.11 WITH_SOABI python/module.cpp)
    target_link_libraries(_core PRIVATE jeditor_ui)
    add_dependencies(_core JEditorDocs JEditorMcp JEditorShare)
    install(TARGETS _core LIBRARY DESTINATION jeditor_native RUNTIME DESTINATION jeditor_native)
    jeditor_set_install_rpath(_core)
    # 把 Qt 的 DLL 與平台外掛放到模組旁邊，讓套件自給自足。用不到的外掛（網路、TLS、SVG 圖示、PDF）不帶。圖片格式外掛
    # （JPEG、GIF、WebP、TIFF、SVG…，SVG 會帶上 Qt6Svg）要帶給圖片檢視，只在開到那種圖時才載入。
    # 樣式外掛要帶：Windows 11 樣式在裡面（約 0.2 MB）。
    # Put Qt's DLLs and platform plugins next to the module so the package is self-contained. Plugins the editor never
    # loads (network, TLS, SVG icons, PDF) are left out. The image format plugins (JPEG, GIF, WebP, TIFF, SVG…, SVG
    # bringing Qt6Svg) ship for the image viewer and load only when such an image is opened. The styles plugin ships: it holds the Windows 11 style (about 0.2 MB).
    if(WIN32)
        get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
        get_filename_component(_qt_bin ${_qmake} DIRECTORY)
        install(CODE "
            file(REMOVE_RECURSE \"\${CMAKE_INSTALL_PREFIX}/jeditor_native/qt_plugins\")
            execute_process(
                COMMAND \"${_qt_bin}/windeployqt.exe\" --no-translations --no-system-d3d-compiler
                        --no-opengl-sw --no-compiler-runtime --no-quick-import
                        --skip-plugin-types generic,iconengines,networkinformation,tls --exclude-plugins qpdf
                        --plugindir \"\${CMAKE_INSTALL_PREFIX}/jeditor_native/qt_plugins\"
                        --dir \"\${CMAKE_INSTALL_PREFIX}/jeditor_native\"
                        \"\${CMAKE_INSTALL_PREFIX}/jeditor_native/$<TARGET_FILE_NAME:_core>\"
                COMMAND_ERROR_IS_FATAL ANY)
        ")
    elseif(JEDITOR_BUNDLE_QT)
        # Linux 與 macOS 上的對應做法：Qt 的函式庫放 lib/、外掛放 qt_plugins/，系統函式庫不帶
        # The Linux and macOS counterpart: Qt's libraries go to lib/ and its plugins to qt_plugins/; system libraries
        # stay out.
        if(DEFINED QT6_INSTALL_PREFIX AND DEFINED QT6_INSTALL_PLUGINS)
            set(_qt_plugin_dir "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
        else()
            get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
            get_filename_component(_qt_plugin_dir "${_qmake}/../../plugins" ABSOLUTE)
        endif()
        if(APPLE)
            # macOS：Qt 的 framework 放 lib/、外掛放 qt_plugins/；安裝時改過 rpath 的程式要重新簽章
            # macOS: Qt's frameworks go to lib/ and its plugins to qt_plugins/; binaries whose rpath the install
            # changed are signed again.
            set(_installed "\${CMAKE_INSTALL_PREFIX}/jeditor_native")
            install(CODE "
                set(JE_PACKAGE_DIR \"${_installed}\")
                set(JE_BINARIES \"${_installed}/$<TARGET_FILE_NAME:_core>;${_installed}/$<TARGET_FILE_NAME:JEditorDocs>;${_installed}/$<TARGET_FILE_NAME:JEditorMcp>;${_installed}/$<TARGET_FILE_NAME:JEditorShare>\")
                set(JE_QT_CORE \"$<TARGET_FILE:Qt6::Core>\")
                set(JE_QT_PLUGIN_DIR \"${_qt_plugin_dir}\")
                include(\"${PROJECT_SOURCE_DIR}/cmake/DeployQtMacOS.cmake\")
            ")
        else()
            set(_linux_helpers "$<TARGET_FILE:JEditorDocs>;$<TARGET_FILE:JEditorMcp>;$<TARGET_FILE:JEditorShare>")
            foreach(_helper IN ITEMS JEditorWidgets JEditorBrowser JEditorMedia)
                if(TARGET ${_helper})
                    list(APPEND _linux_helpers "$<TARGET_FILE:${_helper}>")
                endif()
            endforeach()
            install(CODE "
                set(JE_PACKAGE_DIR \"\${CMAKE_INSTALL_PREFIX}/jeditor_native\")
                set(JE_LIBRARIES \"$<TARGET_FILE:_core>\")
                set(JE_EXECUTABLES \"${_linux_helpers}\")
                set(JE_WITH_WEBENGINE \"$<TARGET_EXISTS:JEditorWidgets>\")
                set(JE_WITH_MULTIMEDIA \"$<TARGET_EXISTS:JEditorMedia>\")
                set(JE_QT_LIB_DIR \"$<TARGET_FILE_DIR:Qt6::Core>\")
                set(JE_QT_PLUGIN_DIR \"${_qt_plugin_dir}\")
                include(\"${PROJECT_SOURCE_DIR}/cmake/DeployQtLinux.cmake\")
            ")
        endif()
    endif()
endif()
