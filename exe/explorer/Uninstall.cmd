@echo off
setlocal
echo JEditor Native - Windows 11 x64 Explorer extension
echo The classic menu remains available until you disable it in Settings - General.
"%SystemRoot%\System32\choice.exe" /C YN /M "Remove the extension for the current account"
if not "%errorlevel%"=="1" exit /b 1
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command "$ErrorActionPreference = 'Stop'; Get-AppxPackage -Name JEditorNative.Explorer.Test | Remove-AppxPackage"
if errorlevel 1 (
    echo Removal failed.
    pause
    exit /b 1
)
echo Extension removed for the current account.
pause
exit /b 0
