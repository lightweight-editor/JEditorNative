@echo off
setlocal
set "MSIX=%~dp0JEditorExplorer.msix"
if not exist "%MSIX%" (
    echo Missing JEditorExplorer.msix. Extract the entire ZIP first.
    goto failed
)
echo JEditor Native - Windows 11 x64 Explorer extension
echo This unsigned test package requires administrator rights and may affect other accounts.
echo Only install it on a test PC from a source you trust.
"%SystemRoot%\System32\choice.exe" /C YN /M "Install the extension"
if not "%errorlevel%"=="1" exit /b 1
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$ErrorActionPreference = 'Stop'; if ([Environment]::OSVersion.Version.Build -lt 22000) { throw 'Windows 11 is required.' }; Add-AppxPackage -Path $env:MSIX -AllowUnsigned"
if errorlevel 1 goto failed
echo Installed. Enable the File Explorer menu in JEditor Native under Settings - General.
pause
exit /b 0

:failed
echo Installation failed. Run Install.cmd as administrator under your own account.
pause
exit /b 1
