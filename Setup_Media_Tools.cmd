@echo off
setlocal
powershell.exe -NoLogo -NoProfile -File "%~dp0Setup_Media_Tools.ps1"
set "TOOLKIT_RESULT=%ERRORLEVEL%"
if not "%TOOLKIT_RESULT%"=="0" (
    echo Media tool setup failed. See the Downloaded PowerShell helpers section of README.md.
    echo To build and open the app, use Build_and_Run.cmd.
)
pause
exit /b %TOOLKIT_RESULT%
