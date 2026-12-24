cmake_minimum_required(VERSION 3.24)

project(JEditorNative VERSION 0.1.0 LANGUAGES C CXX)

# 正式版的 CI 以 JEDITOR_BUILD_NUMBER 給建置編號，版本就和發行標籤一致（例如 0.1.0.73），也才會檢查更新
# A release build in CI passes its number in JEDITOR_BUILD_NUMBER, so the version equals the release tag (0.1.0.73, say)
# and the editor looks for updates.
set(JEDITOR_FULL_VERSION "${PROJECT_VERSION}")
if("$ENV{JEDITOR_BUILD_NUMBER}" MATCHES "^[0-9]+$")
    string(APPEND JEDITOR_FULL_VERSION ".$ENV{JEDITOR_BUILD_NUMBER}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
# 靜態函式庫最後會連進 Python 模組（Linux 上是共享物件），所以一律編成位置無關的程式碼；Windows 上沒有作用
# The static libraries end up inside the Python module (a shared object on Linux), so all code is position
# independent; this has no effect on Windows.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(JEDITOR_BUILD_PYTHON_MODULE "Build the _core Python extension module" ON)
option(JEDITOR_BUILD_APP "Build the standalone C++ executable (development and profiling)" ON)
option(JEDITOR_BUILD_TESTS "Build the Qt Test suites" ON)
option(JEDITOR_WARNINGS_AS_ERRORS "Treat compiler warnings as errors with GCC and Clang" OFF)
option(JEDITOR_SANITIZE "Build with AddressSanitizer to find memory errors; for testing, never for a release" OFF)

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

# Windows 的共同編輯加密用 CNG；其他平台用 OpenSSL 的 libcrypto（AES-256-GCM 與 ECDH）。在最上層找，
# 子目錄裡的測試連結 jeditor_core 時才看得到這個匯入目標
# Shared editing's encryption uses CNG on Windows and OpenSSL's libcrypto (AES-256-GCM and ECDH) elsewhere. It is
# found at the top level so the tests in other directories that link jeditor_core can see the imported target.
if(APPLE)
    # macOS 沒有系統的 OpenSSL 標頭：沒指定 OPENSSL_ROOT_DIR 時用 Homebrew 的 openssl@3。靜態連結 libcrypto，
    # 程式包裡就不必再帶一個 dylib、也不必改寫它的安裝路徑
    # macOS has no system OpenSSL headers: without OPENSSL_ROOT_DIR, Homebrew's openssl@3 is used. libcrypto is
    # linked statically, so the application carries no extra dylib whose install name would need rewriting.
    if(NOT OPENSSL_ROOT_DIR AND NOT DEFINED ENV{OPENSSL_ROOT_DIR})
        find_program(JEDITOR_BREW brew PATHS /opt/homebrew/bin /usr/local/bin)
        if(JEDITOR_BREW)
            execute_process(COMMAND "${JEDITOR_BREW}" --prefix openssl@3
                            OUTPUT_VARIABLE _openssl_prefix OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        endif()
        if(_openssl_prefix AND IS_DIRECTORY "${_openssl_prefix}")
            set(OPENSSL_ROOT_DIR "${_openssl_prefix}")
        endif()
    endif()
    set(OPENSSL_USE_STATIC_LIBS TRUE)
endif()
if(NOT WIN32)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
endif()

# 記憶體錯誤檢查：放在第三方程式碼之前，讓 Tree-sitter 等也一起檢查。最佳化降到 -O1，回報的呼叫堆疊才看得懂
# Memory error checking. It comes before the third-party code so Tree-sitter and the rest are checked too. -O1 keeps the
# reported call stacks readable.
if(JEDITOR_SANITIZE)
    if(MSVC)
        # Qt 的靜態進入點沒有容器標註，混用會連結失敗 / Qt's static entry point has no container annotations, and mixing the
        # two does not link.
        add_compile_options(/fsanitize=address /Zi)
        add_compile_definitions(_DISABLE_STRING_ANNOTATION _DISABLE_VECTOR_ANNOTATION)
        add_link_options(/DEBUG /INCREMENTAL:NO)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g1 -O1)
        add_link_options(-fsanitize=address)
    endif()
endif()

include(cmake/Dependencies.cmake)

if(MSVC)
    # /MP：同一個專案的檔案同時編譯；沒有它時 Visual Studio 一次只編一個 / /MP compiles a project's files in parallel;
    # without it Visual Studio compiles them one at a time.
    add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus /MP)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    # 和 MSVC 的 /W4 一樣不容許警告；-Wno-psabi 關掉 ARM 上 GCC 對舊版呼叫慣例的提示，那不是程式的問題
    # The same no-warnings policy as /W4 under MSVC; -Wno-psabi silences GCC's notes on ARM about an old calling
    # convention change, which say nothing about this code.
    add_compile_options(-Wall -Wextra $<$<COMPILE_LANG_AND_ID:CXX,GNU>:-Wno-psabi>)
    if(JEDITOR_WARNINGS_AS_ERRORS)
        add_compile_options(-Werror)
    endif()
endif()

add_subdirectory(native)

if(JEDITOR_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_subdirectory(tests/native)
endif()
