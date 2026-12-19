# 在 Linux 上把 Qt 的共享函式庫與用得到的外掛複製到套件裡，作用等同 Windows 的 windeployqt。
# 由 native/CMakeLists.txt 的安裝步驟 include，呼叫前要設好：
#   JE_PACKAGE_DIR    套件資料夾（src/jeditor_native）
#   JE_LIBRARIES      建置資料夾裡的 Python 模組（建置用的 RPATH 指向 Qt，才解析得到相依）
#   JE_EXECUTABLES    建置資料夾裡的輔助程式
#   JE_QT_LIB_DIR     Qt 的 lib 資料夾；只有這裡面的函式庫會被帶上，系統函式庫一律不帶
#   JE_QT_PLUGIN_DIR  Qt 的 plugins 資料夾
# 版面：函式庫放 lib/，外掛放 qt_plugins/<種類>/。模組與輔助程式的 RPATH 是 $ORIGIN/lib；Qt 官方套件的外掛自帶
# $ORIGIN/../../lib，從 qt_plugins/<種類>/ 往上兩層剛好是同一個 lib/。
#
# Copies Qt's shared libraries and the plugins the editor uses into the package on Linux, the counterpart of
# windeployqt on Windows. Included by the install step in native/CMakeLists.txt, which sets first:
#   JE_PACKAGE_DIR    the package folder (src/jeditor_native)
#   JE_LIBRARIES      the Python module in the build folder (its build RPATH points at Qt, so its dependencies resolve)
#   JE_EXECUTABLES    the helper programs in the build folder
#   JE_QT_LIB_DIR     Qt's lib folder; only libraries from it are bundled, never system libraries
#   JE_QT_PLUGIN_DIR  Qt's plugins folder
# Layout: libraries go to lib/ and plugins to qt_plugins/<type>/. The module and helpers have the RPATH $ORIGIN/lib;
# plugins from Qt's official packages carry $ORIGIN/../../lib, which from qt_plugins/<type>/ is that same lib/.

# 和 Windows 帶的外掛對應：平台（X11 與 Wayland）、輸入法、桌面主題、圖片格式與樣式；不帶網路、TLS、圖示引擎與
# generic，也不帶測試用的 offscreen 等平台與 PDF
# Matches what ships on Windows: the platforms (X11 and Wayland), input methods, desktop themes, image formats and
# styles; no network, TLS, icon engine or generic plugins, and neither the offscreen and other test platforms nor PDF.
set(_plugin_types
    platforms xcbglintegrations platforminputcontexts platformthemes imageformats styles
    wayland-decoration-client wayland-graphics-integration-client wayland-shell-integration)
set(_plugin_exclude "libq(offscreen|minimal|minimalegl|vnc|linuxfb|eglfs|vkkhrdisplay|pdf)\\.so$")
set(_plugin_rpath "$ORIGIN/../../lib")

file(REAL_PATH "${JE_QT_LIB_DIR}" _qt_lib_dir)
file(REMOVE_RECURSE "${JE_PACKAGE_DIR}/lib" "${JE_PACKAGE_DIR}/qt_plugins")

set(_plugins "")
foreach(_type IN LISTS _plugin_types)
    file(GLOB _found "${JE_QT_PLUGIN_DIR}/${_type}/*.so")
    list(FILTER _found EXCLUDE REGEX "${_plugin_exclude}")
    foreach(_plugin IN LISTS _found)
        file(COPY "${_plugin}" DESTINATION "${JE_PACKAGE_DIR}/qt_plugins/${_type}")
        list(APPEND _plugins "${_plugin}")
        # 外掛靠自己的 RUNPATH 找 lib/；不一樣時要提醒，否則只會在別台機器上載入失敗
        # A plugin finds lib/ through its own RUNPATH; a different one is reported, or it would only fail on
        # another machine.
        file(READ_ELF "${_plugin}" RUNPATH _runpath RPATH _rpath CAPTURE_ERROR _elf_error)
        if(NOT _elf_error AND NOT "${_runpath}${_rpath}" STREQUAL _plugin_rpath)
            message(WARNING "${_plugin} has the run path '${_runpath}${_rpath}', not '${_plugin_rpath}'")
        endif()
    endforeach()
endforeach()

file(GET_RUNTIME_DEPENDENCIES
    LIBRARIES ${JE_LIBRARIES} ${_plugins}
    EXECUTABLES ${JE_EXECUTABLES}
    DIRECTORIES "${_qt_lib_dir}"
    RESOLVED_DEPENDENCIES_VAR _resolved
    UNRESOLVED_DEPENDENCIES_VAR _unresolved
    CONFLICTING_DEPENDENCIES_PREFIX _conflicting)

set(_bundled 0)
foreach(_dependency IN LISTS _resolved)
    file(REAL_PATH "${_dependency}" _real)
    cmake_path(GET _real PARENT_PATH _folder)
    if(_folder STREQUAL _qt_lib_dir)
        # 連同 libQt6Core.so.6 → libQt6Core.so.6.x.y 的符號連結一起複製 / Copied with its symlink chain.
        file(COPY "${_dependency}" DESTINATION "${JE_PACKAGE_DIR}/lib" FOLLOW_SYMLINK_CHAIN)
        math(EXPR _bundled "${_bundled} + 1")
    endif()
endforeach()
if(_bundled EQUAL 0)
    message(FATAL_ERROR "No Qt library was found in ${_qt_lib_dir}; is JEDITOR_BUNDLE_QT on for a system Qt?")
endif()
# 系統函式庫（libc、libxcb…）本來就不帶，解析不到的只是提示 / System libraries (libc, libxcb…) are never bundled;
# unresolved ones are only reported.
if(_unresolved)
    message(STATUS "Not bundled (resolved by the system at run time): ${_unresolved}")
endif()
message(STATUS "Bundled ${_bundled} Qt libraries and ${JE_PACKAGE_DIR}/qt_plugins")
