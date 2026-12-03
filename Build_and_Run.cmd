@echo off
setlocal DisableDelayedExpansion
cd /d "%~dp0"
title Video Recovery Toolkit - Native C++ build and run
set "CMAKE_EXE=cmake.exe"
where cmake.exe >nul 2>&1
if not errorlevel 1 goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto missing
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`) do set "CMAKE_EXE=%%I"
if "%CMAKE_EXE%"=="cmake.exe" goto missing
:build
"%CMAKE_EXE%" -S "%CD%" -B "%CD%\build-native" -A x64
if errorlevel 1 goto failed
"%CMAKE_EXE%" --build "%CD%\build-native" --config Release --parallel
if errorlevel 1 goto failed
if not exist "%CD%\build-native\Release\VideoRecoveryToolkit.exe" goto failed
 echo Built native Windows application. No Python runtime required.
 echo If FFmpeg or Untrunc is missing, run Setup_Media_Tools.cmd.
start "" "%CD%\build-native\Release\VideoRecoveryToolkit.exe"
exit /b 0
:missing
echo CMake and Visual Studio C++ Build Tools are required for this source preview.
echo Install Desktop development with C++ (MSVC, Windows SDK, CMake), then run again.
echo https://visualstudio.microsoft.com/downloads/
echo https://cmake.org/download/
echo For immediate use without compiling: legacy\VideoRecoveryToolkit_v1.2.0_OneClick_EN.cmd
pause
exit /b 1
:failed
echo Build failed. Review the compiler output above. No source media have been changed.
pause
exit /b 1
