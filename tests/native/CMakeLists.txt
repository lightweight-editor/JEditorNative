# 每個測試檔是一支 Qt Test 程式，以 CTest 執行；畫面相關的用 offscreen 平台
# Each test file is one Qt Test program run by CTest; anything touching the GUI uses the offscreen platform.
function(jeditor_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ${ARGN} Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin ${_qmake} DIRECTORY)
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${_qt_bin}\;$ENV{PATH}")
endfunction()

jeditor_add_test(test_fuzzy_match jeditor_core)
jeditor_add_test(test_json_rpc_framing jeditor_core)
jeditor_add_test(test_lsp_types jeditor_core)
jeditor_add_test(test_language_servers jeditor_core)
jeditor_add_test(test_text_search jeditor_core)
jeditor_add_test(test_file_index jeditor_core)
jeditor_add_test(test_git_parse jeditor_core)
jeditor_add_test(test_git_repository jeditor_core)
jeditor_add_test(test_syntax jeditor_syntax)
jeditor_add_test(test_code_editor jeditor_ui)
# 需要真正的語言伺服器；專案 .venv 裡有就用，否則跳過
# Needs a real language server: the project's .venv is used when it has one; otherwise skipped.
jeditor_add_test(test_lsp_integration jeditor_core)
get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin ${_qmake} DIRECTORY)
set_tests_properties(test_lsp_integration PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "PATH=${_qt_bin}\;${CMAKE_SOURCE_DIR}/.venv/Scripts\;$ENV{PATH}")
