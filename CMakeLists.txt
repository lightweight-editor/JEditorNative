cmake_minimum_required(VERSION 3.24)

project(JEditorNative VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(JEDITOR_BUILD_PYTHON_MODULE "Build the _core Python extension module" ON)
option(JEDITOR_BUILD_APP "Build the standalone C++ executable (development and profiling)" ON)
option(JEDITOR_BUILD_TESTS "Build the Qt Test suites" ON)

# 只用 Qt 的基本模組：不載入 QtWebEngine、QML，記憶體才壓得下來
# Only the base Qt modules: no QtWebEngine or QML, which is what keeps memory low.
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Concurrent)
# QtNetwork 只給獨立的 JEditorMcp 與 JEditorShare 程式用，編輯器本身不載入
# QtNetwork serves only the separate JEditorMcp and JEditorShare programs; the editor never loads it.
find_package(Qt6 6.5 REQUIRED COMPONENTS Network)
# WebEngine 只給獨立的 JEditorWidgets 用（自帶 JavaScript 的 Jupyter 元件）；沒裝就不建這個輔助程式
# WebEngine serves only the separate JEditorWidgets program (Jupyter widgets with their own JavaScript); without it
# the helper is simply not built.
find_package(Qt6 6.5 QUIET COMPONENTS WebEngineWidgets WebChannel)
# Multimedia 只給獨立的 JEditorMedia 用（音訊與影片）；沒裝就不建 / Multimedia serves only the separate JEditorMedia
# (audio and video); without it the player is not built.
find_package(Qt6 6.5 QUIET COMPONENTS MultimediaWidgets)

include(cmake/Dependencies.cmake)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

add_subdirectory(native)

if(JEDITOR_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_subdirectory(tests/native)
endif()
