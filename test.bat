@echo off
rem =====================================================
rem  Build and run the unit tests (tests\test_core.cpp)
rem =====================================================
setlocal
cd /d %~dp0

call "%~dp0build.bat"
if errorlevel 1 exit /b 1

call "%~dp0scripts\load-qt-env.bat"
if errorlevel 1 exit /b 1

"%QT_ROOT%\bin\ctest.exe" --test-dir "%~dp0build" --output-on-failure
