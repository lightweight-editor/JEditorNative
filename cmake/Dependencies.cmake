# 第三方原始碼以版本與 SHA-256 釘住，升級時兩個一起改
# Third-party sources are pinned by version and SHA-256; change both when upgrading.
include(FetchContent)

set(JEDITOR_TREE_SITTER_VERSION 0.27.3)
set(JEDITOR_TREE_SITTER_PYTHON_VERSION 0.25.0)

FetchContent_Declare(tree_sitter
    URL https://github.com/tree-sitter/tree-sitter/archive/refs/tags/v${JEDITOR_TREE_SITTER_VERSION}.tar.gz
    URL_HASH SHA256=4aa0c32f52ea3088a26e96caded6c663ff8f10069a0e11011f15f320c0e0e0d7
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR no-cmake-build
)
FetchContent_Declare(tree_sitter_python
    URL https://github.com/tree-sitter/tree-sitter-python/archive/refs/tags/v${JEDITOR_TREE_SITTER_PYTHON_VERSION}.tar.gz
    URL_HASH SHA256=4609a3665a620e117acf795ff01b9e965880f81745f287a16336f4ca86cf270c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    # 只要原始碼：指向不存在的子目錄，就不會跑它們自己的建置腳本
    # Only the sources are wanted: a missing subdirectory keeps their own build scripts from running.
    SOURCE_SUBDIR no-cmake-build
)
FetchContent_MakeAvailable(tree_sitter tree_sitter_python)

add_library(tree_sitter STATIC ${tree_sitter_SOURCE_DIR}/lib/src/lib.c)
target_include_directories(tree_sitter
    PUBLIC ${tree_sitter_SOURCE_DIR}/lib/include
    PRIVATE ${tree_sitter_SOURCE_DIR}/lib/src ${tree_sitter_SOURCE_DIR}/lib/src/wasm)
set_target_properties(tree_sitter PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
# 第三方程式碼的警告不是我們能修的，關掉讓建置保持沒有警告
# Warnings in third-party code are not ours to fix; they are silenced so the build stays warning-free.
if(MSVC)
    target_compile_options(tree_sitter PRIVATE /W0)
else()
    target_compile_options(tree_sitter PRIVATE -w)
endif()

add_library(tree_sitter_python STATIC
    ${tree_sitter_python_SOURCE_DIR}/src/parser.c
    ${tree_sitter_python_SOURCE_DIR}/src/scanner.c)
target_include_directories(tree_sitter_python PRIVATE ${tree_sitter_python_SOURCE_DIR}/src)
set_target_properties(tree_sitter_python PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(tree_sitter_python PRIVATE /W0)
else()
    target_compile_options(tree_sitter_python PRIVATE -w)
endif()

set(JEDITOR_PYTHON_HIGHLIGHTS ${tree_sitter_python_SOURCE_DIR}/queries/highlights.scm)

# 工作流程只讀取 YAML 事件，不需要寫入器或動態函式庫。
# Workflows read YAML events without an emitter or an extra runtime library.
set(JEDITOR_LIBYAML_VERSION 0.2.5)
FetchContent_Declare(libyaml
    URL https://pyyaml.org/download/libyaml/yaml-${JEDITOR_LIBYAML_VERSION}.tar.gz
    URL_HASH SHA256=c642ae9b75fee120b2d96c712538bd2cf283228d2337df2cf2988e3c02678ef4
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR no-cmake-build
)
FetchContent_MakeAvailable(libyaml)
add_library(workflow_yaml STATIC
    ${libyaml_SOURCE_DIR}/src/api.c
    ${libyaml_SOURCE_DIR}/src/reader.c
    ${libyaml_SOURCE_DIR}/src/scanner.c
    ${libyaml_SOURCE_DIR}/src/parser.c)
set_target_properties(workflow_yaml PROPERTIES AUTOMOC OFF C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_include_directories(workflow_yaml SYSTEM PUBLIC ${libyaml_SOURCE_DIR}/include)
target_compile_definitions(workflow_yaml PUBLIC YAML_DECLARE_STATIC
    PRIVATE YAML_VERSION_STRING="${JEDITOR_LIBYAML_VERSION}" YAML_VERSION_MAJOR=0 YAML_VERSION_MINOR=2 YAML_VERSION_PATCH=5)
if(MSVC)
    target_compile_options(workflow_yaml PRIVATE /W0)
else()
    target_compile_options(workflow_yaml PRIVATE -w)
endif()
