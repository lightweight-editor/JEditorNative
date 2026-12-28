set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE)

add_library(JEditorExplorer MODULE EXCLUDE_FROM_ALL ExplorerCommand.cpp)
target_link_libraries(JEditorExplorer PRIVATE advapi32 shlwapi ole32 runtimeobject)
add_executable(JEditorExplorerCheck EXCLUDE_FROM_ALL CheckCommand.cpp)
target_link_libraries(JEditorExplorerCheck PRIVATE ole32 shell32)

file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/files.txt" CONTENT
"[Files]
\"${CMAKE_CURRENT_SOURCE_DIR}/AppxManifest.xml\" \"AppxManifest.xml\"
\"${CMAKE_CURRENT_SOURCE_DIR}/../ui/appicon/app-128.png\" \"Logo.png\"
\"$<TARGET_FILE:JEditorExplorer>\" \"JEditorExplorer.dll\"
\"$<TARGET_FILE:JEditorExplorerCheck>\" \"JEditorExplorerCheck.exe\"
")
set(sdk_bin "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]/bin")
find_program(MAKEAPPX makeappx HINTS "${sdk_bin}/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
add_custom_target(explorer_msix
    COMMAND "${MAKEAPPX}" pack /o /f "$<CONFIG>/files.txt" /p "$<CONFIG>/JEditorExplorer.msix"
    DEPENDS JEditorExplorer JEditorExplorerCheck
    VERBATIM
)
