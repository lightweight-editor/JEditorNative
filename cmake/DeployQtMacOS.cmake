# 在 macOS 上把 Qt 的 framework 與用得到的外掛複製到套件裡，作用等同 Windows 的 windeployqt 與 Linux 的
# DeployQtLinux.cmake（macdeployqt 只處理 .app，處理不了 Python 模組的資料夾）。
# 由 native/CMakeLists.txt 的安裝步驟 include，呼叫前要設好：
#   JE_PACKAGE_DIR    套件資料夾（src/jeditor_native）
#   JE_BINARIES       已安裝的 Python 模組與輔助程式（安裝時 rpath 已改成 @loader_path/lib）
#   JE_QT_CORE        Qt 的 QtCore framework 執行檔，用來找 Qt 的 lib 資料夾；只有那裡的 framework 會被帶上
#   JE_QT_PLUGIN_DIR  Qt 的 plugins 資料夾
# 版面：framework 放 lib/，外掛放 qt_plugins/<種類>/。Qt 官方套件的外掛自帶 @loader_path/../../lib，從
# qt_plugins/<種類>/ 往上兩層剛好是同一個 lib/。改過的檔案以 ad-hoc 簽章重新簽，Apple 晶片只執行簽過章的程式碼。
#
# Copies Qt's frameworks and the plugins the editor uses into the package on macOS, the counterpart of windeployqt
# on Windows and DeployQtLinux.cmake on Linux (macdeployqt handles only .app bundles, not a Python module's folder).
# Included by the install step in native/CMakeLists.txt, which sets first:
#   JE_PACKAGE_DIR    the package folder (src/jeditor_native)
#   JE_BINARIES       the installed Python module and helpers (the install already changed their rpath to
#                     @loader_path/lib)
#   JE_QT_CORE        Qt's QtCore framework binary, which locates Qt's lib folder; only frameworks from it are bundled
#   JE_QT_PLUGIN_DIR  Qt's plugins folder
# Layout: frameworks go to lib/ and plugins to qt_plugins/<type>/. Plugins from Qt's official packages carry
# @loader_path/../../lib, which from qt_plugins/<type>/ is that same lib/. Changed files get an ad-hoc signature
# again: Apple silicon runs only signed code.

# 和 Windows、Linux 帶的外掛對應：Cocoa 平台、圖片格式與樣式；不帶網路、TLS、圖示引擎與 generic，也不帶測試用的
# offscreen、minimal 平台與 PDF
# Matches what ships on Windows and Linux: the Cocoa platform, image formats and styles; no network, TLS, icon engine
# or generic plugins, and neither the offscreen and minimal test platforms nor PDF.
set(_plugin_types platforms imageformats styles)
set(_plugin_exclude "libq(offscreen|minimal|pdf)\\.dylib$")
set(_plugin_rpath "@loader_path/../../lib")

find_program(_otool otool REQUIRED)
find_program(_codesign codesign REQUIRED)

string(REGEX REPLACE "/QtCore\\.framework/.*$" "" _qt_lib_dir "${JE_QT_CORE}")
file(REAL_PATH "${_qt_lib_dir}" _qt_lib_dir)
if(NOT IS_DIRECTORY "${_qt_lib_dir}/QtCore.framework")
    message(FATAL_ERROR "No QtCore.framework in ${_qt_lib_dir}; is JEDITOR_BUNDLE_QT on for a Homebrew Qt?")
endif()
file(REMOVE_RECURSE "${JE_PACKAGE_DIR}/lib" "${JE_PACKAGE_DIR}/qt_plugins")

# install(CODE) 在腳本模式執行，沒有專案的政策設定；IN_LIST 等新語法要用 list(FIND) 代替
# install(CODE) runs in script mode without the project's policies, so list(FIND) stands in for IN_LIST.

# otool -l 的 LC_RPATH 清單 / The LC_RPATH entries that otool -l lists.
function(_je_rpaths binary result)
    execute_process(COMMAND "${_otool}" -l "${binary}" OUTPUT_VARIABLE _listing COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "path [^\n]+ \\(offset" _found "${_listing}")
    list(TRANSFORM _found REPLACE "^path (.+) \\(offset$" "\\1")
    set(${result} "${_found}" PARENT_SCOPE)
endfunction()

set(_scan ${JE_BINARIES})
foreach(_type IN LISTS _plugin_types)
    file(GLOB _found "${JE_QT_PLUGIN_DIR}/${_type}/*.dylib")
    list(FILTER _found EXCLUDE REGEX "${_plugin_exclude}")
    foreach(_plugin IN LISTS _found)
        file(COPY "${_plugin}" DESTINATION "${JE_PACKAGE_DIR}/qt_plugins/${_type}")
        list(APPEND _scan "${_plugin}")
        # 外掛靠自己的 rpath 找 lib/；不一樣時要提醒，否則只會在別台機器上載入失敗
        # A plugin finds lib/ through its own rpath; a different one is reported, or it would only fail on another
        # machine.
        _je_rpaths("${_plugin}" _rpaths)
        list(FIND _rpaths "${_plugin_rpath}" _rpath_index)
        if(_rpath_index LESS 0)
            message(WARNING "${_plugin} has the rpaths '${_rpaths}', not '${_plugin_rpath}'")
        endif()
    endforeach()
endforeach()

# 從模組、輔助程式與外掛出發，沿著 otool -L 找出所有用到的 Qt framework（framework 之間也互相依賴）
# Starting from the module, the helpers and the plugins, follow otool -L to every Qt framework in use (frameworks
# depend on each other too).
set(_frameworks "")
set(_foreign "")
while(_scan)
    list(POP_FRONT _scan _binary)
    execute_process(COMMAND "${_otool}" -L "${_binary}" OUTPUT_VARIABLE _listing COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "@rpath/Qt[A-Za-z0-9]+\\.framework/" _uses "${_listing}")
    foreach(_use IN LISTS _uses)
        string(REGEX REPLACE "^@rpath/(Qt[A-Za-z0-9]+)\\.framework/$" "\\1" _name "${_use}")
        list(FIND _frameworks "${_name}" _known)
        if(_known LESS 0)
            list(APPEND _frameworks "${_name}")
            list(APPEND _scan "${_qt_lib_dir}/${_name}.framework/Versions/A/${_name}")
        endif()
    endforeach()
    # 系統以外的絕對路徑（例如 Homebrew）不會被帶上，換一台機器就載入不了 / Absolute paths outside the system (Homebrew,
    # say) are not bundled and would not load on another machine.
    string(REGEX MATCHALL "\n[ \t]+/[^ \t\n]+" _absolute "${_listing}")
    foreach(_path IN LISTS _absolute)
        string(STRIP "${_path}" _path)
        list(FIND _foreign "${_path}" _known)
        if(NOT _path MATCHES "^/(usr/lib|System)/" AND _known LESS 0)
            list(APPEND _foreign "${_path}")
        endif()
    endforeach()
endwhile()
list(FIND _frameworks "QtCore" _core_index)
if(_core_index LESS 0)
    message(FATAL_ERROR "No Qt framework was found through otool -L; were the binaries installed first?")
endif()
if(_foreign)
    message(WARNING "Not bundled, needed at run time from outside the system: ${_foreign}")
endif()

# framework 內部的符號連結（Versions/Current 等）照樣複製；標頭檔與除錯版不帶
# The framework's internal symbolic links (Versions/Current and so on) are copied as links; headers and debug builds
# stay out.
foreach(_name IN LISTS _frameworks)
    file(COPY "${_qt_lib_dir}/${_name}.framework" DESTINATION "${JE_PACKAGE_DIR}/lib"
         PATTERN "Headers" EXCLUDE
         PATTERN "*.prl" EXCLUDE
         PATTERN "*_debug" EXCLUDE
         PATTERN "*.dSYM" EXCLUDE)
    # 拿掉標頭檔後原本的簽章不再相符 / Without the headers the original signature no longer matches.
    execute_process(COMMAND "${_codesign}" --force --sign - "${JE_PACKAGE_DIR}/lib/${_name}.framework"
                    RESULT_VARIABLE _signed OUTPUT_QUIET ERROR_VARIABLE _sign_error)
    if(NOT _signed EQUAL 0)
        message(WARNING "Could not sign ${_name}.framework again: ${_sign_error}")
    endif()
endforeach()

# install_name_tool 改過 rpath 的程式要重新簽章，否則 Apple 晶片上一執行就被終止
# Binaries whose rpath install_name_tool changed are signed again, or Apple silicon kills them on start.
foreach(_binary IN LISTS JE_BINARIES)
    execute_process(COMMAND "${_codesign}" --force --sign - "${_binary}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()

list(LENGTH _frameworks _bundled)
message(STATUS "Bundled ${_bundled} Qt frameworks (${_frameworks}) and ${JE_PACKAGE_DIR}/qt_plugins")
