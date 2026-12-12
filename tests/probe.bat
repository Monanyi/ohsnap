@echo off
rem =====================================================
rem  Build, then run the UI probe (tests\probe_ui.cpp): memory, handles and CPU
rem  of pins and scrolling captures, measured with real but invisible windows.
rem =====================================================
setlocal
cd /d %~dp0..

call "%~dp0..\build.bat"
if errorlevel 1 exit /b 1
call "%~dp0..\scripts\load-qt-env.bat"
if errorlevel 1 exit /b 1

"%~dp0..\build\ohsnap_ui_probe.exe" -o "%~dp0..\build\probe.txt,txt" %*
set "RESULT=%ERRORLEVEL%"
type "%~dp0..\build\probe.txt"
exit /b %RESULT%
