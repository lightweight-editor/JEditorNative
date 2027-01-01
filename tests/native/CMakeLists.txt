# 每個測試檔是一支 Qt Test 程式，以 CTest 執行；畫面相關的用 offscreen 平台
# Each test file is one Qt Test program run by CTest; anything touching the GUI uses the offscreen platform.

# 整合測試用專案 .venv 的 Python 與工具，沒有就跳過。放在最前面：下面第一次設定時就要用到。
# Windows 的虛擬環境放在 Scripts，Linux 放在 bin。另一個工作目錄（例如 git worktree）沒有自己的 .venv 時，
# 可指向別處。
# Integration tests use the project .venv's Python and tools and skip without them. Defined first because the tests
# below use them on the very first configure. A Windows virtual environment keeps them in Scripts, a Linux one in
# bin. A checkout without its own .venv (a git worktree, say) can point elsewhere.
if(WIN32)
    set(_venv_scripts "${CMAKE_SOURCE_DIR}/.venv/Scripts")
    set(_venv_python "${_venv_scripts}/python.exe")
else()
    set(_venv_scripts "${CMAKE_SOURCE_DIR}/.venv/bin")
    set(_venv_python "${_venv_scripts}/python")
endif()
set(JEDITOR_TEST_VENV_SCRIPTS "${_venv_scripts}" CACHE PATH "Folder with the language server used by test_lsp_integration")
set(JEDITOR_TEST_PYTHON "${_venv_python}" CACHE FILEPATH "Python (with debugpy, rope, coverage) used by the integration tests")

# AddressSanitizer 的執行階段和編譯器放在一起，不在 PATH 上；複製到測試旁邊才啟動得了
# AddressSanitizer's runtime sits beside the compiler and is not on PATH, so it is copied next to the tests.
if(JEDITOR_SANITIZE AND MSVC)
    get_filename_component(_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(COPY "${_compiler_dir}/clang_rt.asan_dynamic-x86_64.dll" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/Release")
endif()

function(jeditor_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ${ARGN} Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin ${_qmake} DIRECTORY)
    # 測試一律用建置資料夾裡的設定檔，絕不寫入使用者的設定；每個測試各有一份，平行執行時才不會互相改到
    # Tests always use a settings file in the build folder and never write the user's own. Each test has its own, so
    # tests running in parallel do not change each other's.
    # PATH 用前置的方式修改：直接寫進 ENVIRONMENT 時，PATH 裡的分號會把清單切斷，測試就找不到 git 等程式
    # PATH is prepended to: written into ENVIRONMENT, the semicolons inside PATH split the list and
    # the tests could no longer find programs such as git.
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/${name}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
    if(WIN32)
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_FORCE_STDERR_LOGGING=set:1")
    endif()
endfunction()

jeditor_add_test(test_mcp_headless jeditor_core Qt6::Network)
target_compile_definitions(test_mcp_headless PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_mcp_headless JEditorMcp)
set_property(TEST test_mcp_headless APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_property(TEST test_mcp_headless APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JEDITOR_TEST_VENV_SCRIPTS}")
set_tests_properties(test_mcp_headless PROPERTIES TIMEOUT 240)
jeditor_add_test(test_mcp_workflow jeditor_core)
target_compile_definitions(test_mcp_workflow PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_mcp_workflow JEditorMcp)
if(JEDITOR_MCP_ONLY)
    return()
endif()

jeditor_add_test(test_fuzzy_match jeditor_core)
jeditor_add_test(test_crash_recovery jeditor_ui)
jeditor_add_test(test_update_check jeditor_ui)
set_property(TEST test_update_check APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_tool_window_layout jeditor_core)
jeditor_add_test(test_ui_tones jeditor_core)
jeditor_add_test(test_json_rpc_framing jeditor_core)
jeditor_add_test(test_json_path jeditor_core)
jeditor_add_test(test_json_path_ui jeditor_ui)
jeditor_add_test(test_lsp_types jeditor_core)
jeditor_add_test(test_lsp_catalog jeditor_core)
jeditor_add_test(test_lsp_providers jeditor_ui)
target_compile_definitions(test_lsp_providers PRIVATE JEDITOR_LSP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/lsp_provider_fixture.py")
set_property(TEST test_lsp_providers APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_tests_properties(test_lsp_providers PROPERTIES TIMEOUT 90)
jeditor_add_test(test_language_servers jeditor_core)
jeditor_add_test(test_language_servers_multi jeditor_core)
jeditor_add_test(test_text_search jeditor_core)
jeditor_add_test(test_file_index jeditor_core)
jeditor_add_test(test_external_changes jeditor_core)
jeditor_add_test(test_project_layout jeditor_core)
jeditor_add_test(test_project_files jeditor_core)
jeditor_add_test(test_process_stats jeditor_core)
jeditor_add_test(test_background_tasks jeditor_ui)
jeditor_add_test(test_project_tasks jeditor_core)
jeditor_add_test(test_tasks_panel jeditor_ui)
jeditor_add_test(test_system_notifications jeditor_core)
jeditor_add_test(test_usage_search jeditor_ui)
jeditor_add_test(test_navigation jeditor_core)
jeditor_add_test(test_text_indent jeditor_core)
jeditor_add_test(test_run_config jeditor_core)
jeditor_add_test(test_workflow_check_plan jeditor_core)
set_property(TEST test_workflow_check_plan APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_framework_run_configs jeditor_core)
# 停止時連子程序一起結束，用真的直譯器 / Stop ends the child processes too, with a real interpreter.
jeditor_add_test(test_process_tree jeditor_core)
set_tests_properties(test_process_tree PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_run_anything jeditor_core)
jeditor_add_test(test_remote_host jeditor_core)
jeditor_add_test(test_remote_jobs jeditor_core)
jeditor_add_test(test_remote_mirror jeditor_core)
jeditor_add_test(test_remote_run jeditor_ui)
set_tests_properties(test_remote_run PROPERTIES TIMEOUT 300)
target_compile_definitions(test_remote_run PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
jeditor_add_test(test_dev_container jeditor_ui)
set_tests_properties(test_dev_container PROPERTIES TIMEOUT 300)
jeditor_add_test(test_git_graph jeditor_core)
jeditor_add_test(test_console_input jeditor_core)
jeditor_add_test(test_ansi_text jeditor_core)
jeditor_add_test(test_environment_overrides jeditor_core)
jeditor_add_test(test_editor_visuals jeditor_syntax)
jeditor_add_test(test_editor_analysis jeditor_syntax)
jeditor_add_test(test_embedded_code jeditor_syntax)
jeditor_add_test(test_editor_assist jeditor_ui)
jeditor_add_test(test_code_vision jeditor_ui)
jeditor_add_test(test_editor_navigation jeditor_core)
jeditor_add_test(test_lsp_navigation jeditor_core)
jeditor_add_test(test_syntax_navigation jeditor_syntax)
jeditor_add_test(test_endpoints jeditor_ui)
jeditor_add_test(test_python_packages jeditor_ui)
set_tests_properties(test_python_packages PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_python_packages")
jeditor_add_test(test_settings_transfer jeditor_ui)
jeditor_add_test(test_class_diagram jeditor_ui)
jeditor_add_test(test_work_contexts jeditor_ui)
target_compile_definitions(test_work_contexts PRIVATE JEDITOR_TRACKER_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tracker_fixture.py")
set_tests_properties(test_work_contexts PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_work_contexts")
jeditor_add_test(test_deployment jeditor_ui)
set_property(TEST test_deployment APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
target_compile_definitions(test_deployment PRIVATE JEDITOR_FTP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/ftp_fixture.py")
jeditor_add_test(test_learn jeditor_ui)
jeditor_add_test(test_assistant jeditor_ui)
jeditor_add_test(test_shared_text jeditor_core)
jeditor_add_test(test_secure_channel jeditor_core)
jeditor_add_test(test_line_model jeditor_core)
jeditor_add_test(test_perf_script jeditor_ui)
jeditor_add_test(test_image_viewer jeditor_ui)
jeditor_add_test(test_browser jeditor_ui)
# 真的網頁上的挑選工具。只在 Windows 跑：Linux 的 CI 主機不允許 WebEngine 的沙箱
# The picker on a real page. On Windows only, because Linux CI hosts forbid WebEngine's sandbox.
if(WIN32 AND TARGET Qt6::WebEngineWidgets AND NOT JEDITOR_SANITIZE)
    jeditor_add_test(test_element_picker Qt6::WebEngineWidgets)
    target_sources(test_element_picker PRIVATE "${CMAKE_SOURCE_DIR}/native/app/ElementPicker.cpp")
    target_include_directories(test_element_picker PRIVATE "${CMAKE_SOURCE_DIR}/native")
    qt_add_resources(test_element_picker browser PREFIX "/browser" BASE "${CMAKE_SOURCE_DIR}/native/app/webview"
                     FILES "${CMAKE_SOURCE_DIR}/native/app/webview/picker.js")
    set_tests_properties(test_element_picker PROPERTIES TIMEOUT 300)
endif()
jeditor_add_test(test_share_session jeditor_ui)
add_dependencies(test_share_session JEditorShare)
add_custom_command(TARGET test_share_session POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:JEditorShare>" "$<TARGET_FILE_DIR:test_share_session>"
    VERBATIM)
set_tests_properties(test_assistant PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_assistant")
jeditor_add_test(test_mcp jeditor_ui Qt6::Network)
target_compile_definitions(test_mcp PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
# 主視窗在自己的程式旁找輔助程式 / The main window looks for the helper beside its own program.
add_custom_target(test_mcp_helper
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:test_mcp>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:JEditorMcp>" "$<TARGET_FILE_DIR:test_mcp>"
    DEPENDS JEditorMcp
    VERBATIM)
add_dependencies(test_mcp test_mcp_helper)
jeditor_add_test(test_workflow_share_dialog jeditor_ui)
target_compile_definitions(test_workflow_share_dialog PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_workflow_share_dialog test_mcp_helper)
add_dependencies(test_remote_run test_mcp_helper)
jeditor_add_test(test_mcp_code jeditor_ui)
target_compile_definitions(test_mcp_code PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_mcp_code test_mcp_helper)
jeditor_add_test(test_debug_failures jeditor_ui)
set_property(TEST test_debug_failures APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_tests_properties(test_debug_failures PROPERTIES TIMEOUT 180)
jeditor_add_test(test_mcp_run jeditor_ui)
target_compile_definitions(test_mcp_run PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_mcp_run test_mcp_helper)
set_property(TEST test_mcp_run APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_tests_properties(test_mcp_run PROPERTIES TIMEOUT 180)
jeditor_add_test(test_python_relations jeditor_syntax)
jeditor_add_test(test_python_interface_changes jeditor_ui)
jeditor_add_test(test_python_project jeditor_syntax)
jeditor_add_test(test_python_routes jeditor_syntax)
jeditor_add_test(test_project_views jeditor_core)
jeditor_add_test(test_navigation_actions jeditor_ui)
jeditor_add_test(test_editor_tabs jeditor_ui)
jeditor_add_test(test_json_translator jeditor_core)
jeditor_add_test(test_plugin_commands jeditor_core)
jeditor_add_test(test_editor_config jeditor_core)
jeditor_add_test(test_large_file jeditor_core)
jeditor_add_test(test_plugin_marketplace jeditor_core)
jeditor_add_test(test_packages jeditor_core)
jeditor_add_test(test_requirements jeditor_core)
# .http 檔的解析、變數、環境檔、curl 參數與回應紀錄；不連網路 / .http parsing, variables, environments, curl arguments
# and the history; no network.
jeditor_add_test(test_http_requests jeditor_ui)
# 需求檔的橫幅、診斷與 Sync Python Requirements，用真的直譯器 / The requirements banner, diagnostics and Sync Python
# Requirements, against a real interpreter.
jeditor_add_test(test_requirements_inspector jeditor_ui)
set_tests_properties(test_requirements_inspector PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_requirements_inspector")
jeditor_add_test(test_python_installer jeditor_core)
# 下載 Python 的對話框與直譯器搜尋；不安裝任何東西 / The Download Python dialog and interpreter discovery; nothing is installed.
jeditor_add_test(test_download_python jeditor_ui)
jeditor_add_test(test_text_tools jeditor_core)
jeditor_add_test(test_editing_tools jeditor_ui)
jeditor_add_test(test_completion_ui jeditor_ui)
add_dependencies(test_completion_ui JEditorDocs)
target_compile_definitions(test_completion_ui PRIVATE JEDITOR_TEST_DOCS="$<TARGET_FILE:JEditorDocs>"
    JEDITOR_LSP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/lsp_fixture.py")
set_property(TEST test_completion_ui APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_semantic_colors jeditor_ui)
target_compile_definitions(test_semantic_colors PRIVATE JEDITOR_LSP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/lsp_fixture.py")
set_property(TEST test_semantic_colors APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_input_method_caret jeditor_ui)
jeditor_add_test(test_closing_editors jeditor_ui)
target_compile_definitions(test_closing_editors PRIVATE JEDITOR_LSP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/lsp_fixture.py")
set_property(TEST test_closing_editors APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_tests_properties(test_closing_editors PROPERTIES TIMEOUT 180)
jeditor_add_test(test_lsp_features jeditor_core)
jeditor_add_test(test_editor_intelligence jeditor_ui)
jeditor_add_test(test_color_scheme jeditor_core)
jeditor_add_test(test_theme jeditor_ui)
jeditor_add_test(test_tool_windows jeditor_ui)
jeditor_add_test(test_workspace jeditor_ui)
jeditor_add_test(test_menu_layout jeditor_ui)
jeditor_add_test(test_settings_dialog jeditor_ui)
if(WIN32)
    jeditor_add_test(test_explorer_menu jeditor_ui advapi32)
endif()
jeditor_add_test(test_minimap jeditor_ui)
jeditor_add_test(test_run_jobs jeditor_ui)
jeditor_add_test(test_plots jeditor_ui)
set_tests_properties(test_plots PROPERTIES TIMEOUT 75)
jeditor_add_test(test_tool_export jeditor_ui)
jeditor_add_test(test_remote_hosts_ui jeditor_ui)
set_tests_properties(test_remote_hosts_ui PROPERTIES TIMEOUT 90)
jeditor_add_test(test_project_structure jeditor_ui)
add_dependencies(test_project_structure JEditorDocs)
target_compile_definitions(test_project_structure PRIVATE JEDITOR_TEST_DOCS="$<TARGET_FILE:JEditorDocs>")
set_tests_properties(test_project_structure PROPERTIES TIMEOUT 60)
jeditor_add_test(test_comparison jeditor_core)
jeditor_add_test(test_diff_view jeditor_ui)
jeditor_add_test(test_markdown_preview jeditor_ui)
jeditor_add_test(test_notebook jeditor_ui)
set_tests_properties(test_notebook PROPERTIES TIMEOUT 120)
jeditor_add_test(test_git_parse jeditor_core)
jeditor_add_test(test_git_repository jeditor_core)
jeditor_add_test(test_checkpoints jeditor_core)
jeditor_add_test(test_own_edits jeditor_ui)
jeditor_add_test(test_review jeditor_ui)
jeditor_add_test(test_review_view jeditor_ui)
jeditor_add_test(test_review_hints jeditor_core)
jeditor_add_test(test_agent_sessions jeditor_core)
target_compile_definitions(test_agent_sessions PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_agent_sessions JEditorMcp)
jeditor_add_test(test_review_window jeditor_ui)
set_property(TEST test_review_window APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_property(TEST test_review_window APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JEDITOR_TEST_VENV_SCRIPTS}")
set_tests_properties(test_review_window PROPERTIES TIMEOUT 180)
jeditor_add_test(test_launch_request jeditor_core)
jeditor_add_test(test_git_rebase jeditor_ui)
jeditor_add_test(test_change_lists jeditor_core)
jeditor_add_test(test_git_commit jeditor_core)
jeditor_add_test(test_shelf jeditor_core)
jeditor_add_test(test_recent_changes jeditor_core)
jeditor_add_test(test_changelists jeditor_ui)
jeditor_add_test(test_git_extras jeditor_core)
jeditor_add_test(test_main_toolbar jeditor_core)
jeditor_add_test(test_merge_conflicts jeditor_ui)
jeditor_add_test(test_case_sequence jeditor_core)
jeditor_add_test(test_sequence_package jeditor_core)
jeditor_add_test(test_sequence_rule jeditor_core)
set_property(TEST test_case_sequence APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_pytest_results jeditor_core)
jeditor_add_test(test_vt_screen jeditor_core)
jeditor_add_test(test_terminal_mouse jeditor_core)
jeditor_add_test(test_terminal_reflow jeditor_core)
# 每個平台都登記；只在 Windows 才有意義的案例（ConPTY 細節）在測試裡用 QSKIP 跳過
# Registered on every platform; cases that only make sense on Windows (ConPTY details) QSKIP inside the tests.
jeditor_add_test(test_pty_process jeditor_core)
jeditor_add_test(test_terminal_widget jeditor_ui)
jeditor_add_test(test_syntax jeditor_syntax)
jeditor_add_test(test_python_intentions jeditor_syntax)
jeditor_add_test(test_structural_search jeditor_syntax)
jeditor_add_test(test_pytest_fixtures jeditor_ui)
jeditor_add_test(test_python_assist jeditor_ui)
jeditor_add_test(test_plugins jeditor_syntax)
jeditor_add_test(test_textmate jeditor_syntax)
jeditor_add_test(test_textmate_editor jeditor_ui)
jeditor_add_test(test_textmate_import jeditor_ui)

# 測試自己的 DLL 只提供靜態測試文法，記錄它在哪條執行緒首次被呼叫。
# A private fixture exports the test grammar and records the thread that loaded it.
set(_grammar_profile "${CMAKE_CURRENT_BINARY_DIR}/grammar-profile/$<CONFIG>")
set(_grammar_plugin "${_grammar_profile}/plugins/worker")
add_library(je_test_grammar MODULE plugin_grammar_fixture.cpp)
target_link_libraries(je_test_grammar PRIVATE Qt6::Core tree_sitter_python)
set_target_properties(je_test_grammar PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${_grammar_plugin}" RUNTIME_OUTPUT_DIRECTORY "${_grammar_plugin}")
file(GENERATE OUTPUT "${_grammar_plugin}/plugin.json" CONTENT [=[
{"id":"worker","name":"Grammar fixture","languages":[
  {"id":"worker","extensions":["worker"],
   "treeSitter":{"library":"$<TARGET_FILE_NAME:je_test_grammar>","symbol":"tree_sitter_worker_fixture","highlights":"ok.scm"},
   "highlight":{"rules":[{"match":"[0-9]+","style":"number"}]}},
  {"id":"noquery","extensions":["noquery"],
   "treeSitter":{"library":"$<TARGET_FILE_NAME:je_test_grammar>","symbol":"tree_sitter_worker_fixture","highlights":"missing.scm"},
   "highlight":{"rules":[{"match":"[0-9]+","style":"number"}]}}
]}
]=])
file(GENERATE OUTPUT "${_grammar_plugin}/ok.scm" CONTENT "(identifier) @function\n(integer) @number\n")
jeditor_add_test(test_plugin_syntax jeditor_ui)
add_dependencies(test_plugin_syntax je_test_grammar)
set_tests_properties(test_plugin_syntax PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_CONFIG_DIR=${_grammar_profile}")

jeditor_add_test(test_code_editor jeditor_ui)
# 需要真正的語言伺服器；專案 .venv 裡有就用，否則跳過
# Needs a real language server: the project's .venv is used when it has one; otherwise skipped.
jeditor_add_test(test_lsp_integration jeditor_core)
get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin ${_qmake} DIRECTORY)
jeditor_add_test(test_editor_formatting jeditor_ui)
set_tests_properties(test_lsp_integration test_editor_formatting test_semantic_colors test_external_changes PROPERTIES
    TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JEDITOR_TEST_VENV_SCRIPTS};PATH=path_list_prepend:${_qt_bin}")

jeditor_add_test(test_dap_client jeditor_core)
jeditor_add_test(test_debug_panel jeditor_ui)
jeditor_add_test(test_inline_debug_values jeditor_ui)
jeditor_add_test(test_rpc_process jeditor_core)
jeditor_add_test(test_breakpoints jeditor_core)
set_tests_properties(test_remote_jobs PROPERTIES
    TIMEOUT 90
    ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/remote-config")
jeditor_add_test(test_chart_data jeditor_core)
jeditor_add_test(test_charts jeditor_ui)
jeditor_add_test(test_profiler jeditor_core)
jeditor_add_test(test_profile_session jeditor_core)
jeditor_add_test(test_profile_panel jeditor_ui)
jeditor_add_test(test_profile_actions jeditor_ui)
set_tests_properties(test_profile_panel test_profile_actions PROPERTIES
    TIMEOUT 90
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/profile-config")
set_tests_properties(test_profiler test_profile_session PROPERTIES
    TIMEOUT 90
    ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_database jeditor_ui)
set_tests_properties(test_database PROPERTIES
    TIMEOUT 90
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/database-config")
jeditor_add_test(test_docker jeditor_ui)
set_tests_properties(test_docker PROPERTIES
    TIMEOUT 90
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_docker"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_git_worktrees jeditor_ui)
set_tests_properties(test_git_worktrees PROPERTIES TIMEOUT 600)
jeditor_add_test(test_worktree_cleanup jeditor_ui)
set_tests_properties(test_worktree_cleanup PROPERTIES
    TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_worktree_cleanup"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_pull_request_feedback jeditor_core)
jeditor_add_test(test_pull_requests jeditor_ui)
set_tests_properties(test_pull_requests PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_pull_requests"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_micropython jeditor_ui)
set_tests_properties(test_micropython PROPERTIES
    TIMEOUT 90
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_micropython"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
# Python Console 的變數橋接：協定、上限與真正直譯器裡的摘要 / The Python Console variables bridge: protocol,
# limits and snapshots from a real interpreter.
jeditor_add_test(test_console_variables jeditor_ui)
set_tests_properties(test_console_variables PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_console_variables"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
# 資料檢視：協定、格式、分頁載入的表格，以及主控台與除錯器運算式的資料視窗 / The Data View: protocol, formats,
# the paged table, and data windows from the console and the debugger expression.
jeditor_add_test(test_data_view jeditor_ui)
set_tests_properties(test_data_view PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_data_view"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_sequence_workflow jeditor_ui)
jeditor_add_test(test_workflow_checks jeditor_ui)
target_compile_definitions(test_workflow_checks PRIVATE JEDITOR_REHEARSAL_SCRIPT="${CMAKE_SOURCE_DIR}/exe/agent_rehearsal.py")
set_tests_properties(test_workflow_checks PROPERTIES TIMEOUT 240)
set_property(TEST test_workflow_checks APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
set_tests_properties(test_sequence_workflow PROPERTIES TIMEOUT 180)
set_property(TEST test_sequence_workflow APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_tools_integration jeditor_ui)
set_tests_properties(test_tools_integration PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_tools_integration"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_debug_integration jeditor_ui)
set_tests_properties(test_debug_integration PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_debug_integration"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_inline_suggestion jeditor_ui)
jeditor_add_test(test_debug_processes jeditor_ui)
set_tests_properties(test_debug_processes PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_debug_processes"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
jeditor_add_test(test_javascript_debug jeditor_ui)
target_compile_definitions(test_javascript_debug PRIVATE JEDITOR_CHROME_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/chrome_fixture.py")
set_tests_properties(test_javascript_debug PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/javascript-debug-config")
# 內嵌 unittest／doctest 執行器與 Git Log 分支線對真正的 Python 與 git 的整合測試
# Integration tests of the embedded unittest/doctest runner and the Git Log lanes against real Python and git.
jeditor_add_test(test_tools_extras jeditor_core)
set_tests_properties(test_tools_extras PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")

jeditor_add_test(test_refactor jeditor_syntax)
jeditor_add_test(test_refactor_ui jeditor_ui)
set_tests_properties(test_refactor_ui PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/refactor-config")
jeditor_add_test(test_inspections jeditor_ui)
set_tests_properties(test_inspections PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/inspection-config")
# 需要裝了 rope 的 Python；預設用專案的 .venv，沒有就跳過
# Needs a Python with rope: the project's .venv by default; skipped without one.
jeditor_add_test(test_refactor_integration jeditor_core)
set_tests_properties(test_refactor_integration PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
# 需要 ruff（專案的 .venv 或 PATH），沒有就跳過 / Needs ruff (the project's .venv or PATH); skipped without it.
jeditor_add_test(test_linter_integration jeditor_ui)
set_tests_properties(test_linter_integration PROPERTIES
    TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JEDITOR_TEST_VENV_SCRIPTS};PATH=path_list_prepend:${_qt_bin}")

jeditor_add_test(test_project_lifecycle jeditor_core)
# 需要裝了 coverage 的 Python；預設用專案的 .venv，沒有就跳過。也實際建立一個虛擬環境
# Needs a Python with coverage: the project's .venv by default; skipped without one. Also creates a real venv.
jeditor_add_test(test_coverage_integration jeditor_core)
set_tests_properties(test_coverage_integration PROPERTIES
    TIMEOUT 300
    ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_coverage_integration"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")
# 分割檢視、視覺輔助與嵌入提示；嵌入提示要真正的 basedpyright（專案 .venv），沒有就跳過
# Split views, visual aids and inlay hints; the inlay hints need the real basedpyright (the project's .venv), skipped without it.
jeditor_add_test(test_editor_view_ui jeditor_ui)
set_tests_properties(test_editor_view_ui PROPERTIES
    TIMEOUT 180
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JEDITOR_TEST_VENV_SCRIPTS};PATH=path_list_prepend:${_qt_bin}")

# 外掛指令真的執行一支程式（專案 .venv 的 Python），以及 EditorConfig 在編輯器裡的效果
# A plugin command really runs a program (the project .venv's Python), and EditorConfig inside an editor.
jeditor_add_test(test_plugin_jobs jeditor_ui)
jeditor_add_test(test_plugin_runner jeditor_ui)
set_tests_properties(test_plugin_runner PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")

# 執行前的工作：存檔格式、PyCharm 匯入、循環，以及用專案 .venv 的 Python 真的跑一串（沒有就略過）
# Before-launch tasks: persistence, PyCharm import, cycles, and a real chain run with the project .venv's Python (skipped without it).
jeditor_add_test(test_before_launch jeditor_core)
set_tests_properties(test_before_launch PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON};JEDITOR_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-config/test_before_launch"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin}")

# View › Appearance 的模式：專注、簡報、禪與全螢幕 / The View › Appearance modes: Distraction Free, Presentation, Zen and Full Screen.
jeditor_add_test(test_view_modes jeditor_ui)

# Notifications：合併、群組的顯示方式、未讀數與泡泡的上限 / Notifications: coalescing, group displays, unread counts and the balloon limit.
jeditor_add_test(test_notifications jeditor_ui)
jeditor_add_test(test_agent_usage jeditor_core)
jeditor_add_test(test_model_prices jeditor_core)
jeditor_add_test(test_price_updates jeditor_core)
set_property(TEST test_price_updates APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
target_compile_definitions(test_agent_usage PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
add_dependencies(test_agent_usage JEditorMcp)
jeditor_add_test(test_agent_logs jeditor_core)
jeditor_add_test(test_agent_conversations jeditor_core)
jeditor_add_test(test_agent_handoff jeditor_core)
jeditor_add_test(test_workflow_run jeditor_core)
jeditor_add_test(test_workflow_library jeditor_core)
jeditor_add_test(test_workflow_session jeditor_core)
jeditor_add_test(test_assignment_review jeditor_core)
jeditor_add_test(test_handoff_impact jeditor_core)
jeditor_add_test(test_integration_draft jeditor_core)
jeditor_add_test(test_handoff_package jeditor_core)
jeditor_add_test(test_workflow_sensitive jeditor_core)
jeditor_add_test(test_workflow_format jeditor_core)
target_compile_definitions(test_workflow_format PRIVATE JEDITOR_WORKFLOW_EXAMPLES="${CMAKE_SOURCE_DIR}/plans/agent-workflows")
jeditor_add_test(test_workflow_import jeditor_core)
target_compile_definitions(test_workflow_import PRIVATE JEDITOR_WORKFLOW_EXAMPLES="${CMAKE_SOURCE_DIR}/plans/agent-workflows")
jeditor_add_test(test_workflow_editor jeditor_ui)
target_compile_definitions(test_workflow_editor PRIVATE JEDITOR_WORKFLOW_EXAMPLES="${CMAKE_SOURCE_DIR}/plans/agent-workflows")
set_tests_properties(test_workflow_editor PROPERTIES TIMEOUT 120)
jeditor_add_test(test_handoff_reply jeditor_core)
jeditor_add_test(test_agent_launch jeditor_core)
jeditor_add_test(test_agents jeditor_ui)
target_compile_definitions(test_agents PRIVATE JEDITOR_MCP_HELPER="$<TARGET_FILE:JEditorMcp>")
target_compile_definitions(test_agents PRIVATE JEDITOR_FAKE_AGENT="$<TARGET_FILE:fake_agent>")
add_dependencies(test_agents JEditorMcp fake_agent)
set_property(TEST test_agents APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_running_agents jeditor_core)
set_property(TEST test_running_agents APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_agent_limits jeditor_core)
set_property(TEST test_agent_limits APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_workflow_refund jeditor_ui)
target_compile_definitions(test_workflow_refund PRIVATE
    JEDITOR_WORKFLOW_EXAMPLES="${CMAKE_SOURCE_DIR}/plans/agent-workflows"
    JEDITOR_REHEARSAL_SCRIPT="${CMAKE_SOURCE_DIR}/exe/agent_rehearsal.py")
set_tests_properties(test_workflow_refund PROPERTIES TIMEOUT 300)
set_property(TEST test_workflow_refund APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_agent_workflows jeditor_ui)
set_tests_properties(test_agent_workflows PROPERTIES TIMEOUT 220)
set_property(TEST test_agent_workflows APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")
jeditor_add_test(test_agent_panel jeditor_ui)
add_executable(fake_agent fake_agent.cpp)
target_compile_features(fake_agent PRIVATE cxx_std_20)
target_compile_definitions(test_agent_panel PRIVATE JEDITOR_FAKE_AGENT="$<TARGET_FILE:fake_agent>")
# 狀態列測試會連接同目錄的輔助程式。 / The status line test connects the helper beside its own executable.
add_dependencies(test_agent_panel fake_agent test_mcp_helper)
set_property(TEST test_agent_panel APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")

jeditor_add_test(test_agent_rehearsal jeditor_ui)
target_compile_definitions(test_agent_rehearsal PRIVATE JEDITOR_REHEARSAL_SCRIPT="${CMAKE_SOURCE_DIR}/exe/agent_rehearsal.py")
set_tests_properties(test_agent_rehearsal PROPERTIES TIMEOUT 180)
set_property(TEST test_agent_rehearsal APPEND PROPERTY ENVIRONMENT "JEDITOR_TEST_PYTHON=${JEDITOR_TEST_PYTHON}")

# 代理的紀錄可能有好幾 GB，也是開發者自己的，而主視窗一打開就會讀。上面有些測試會整個換掉環境，所以最後才加
# The agents' logs can be gigabytes and are the developer's own, and the main window reads them as soon as it opens. Some tests above
# replace their environment as a whole, so this comes last.
get_property(_all_tests DIRECTORY PROPERTY TESTS)
foreach(_test IN LISTS _all_tests)
    set_property(TEST ${_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "JEDITOR_AGENT_HOME=set:${CMAKE_CURRENT_BINARY_DIR}/test-config/${_test}/home"
        "CLAUDE_CONFIG_DIR=set:${CMAKE_CURRENT_BINARY_DIR}/test-config/${_test}/claude"
        "CODEX_HOME=set:${CMAKE_CURRENT_BINARY_DIR}/test-config/${_test}/codex")
endforeach()
