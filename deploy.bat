@echo off
rem =====================================================
rem  Build, test, and create a self-contained dist directory.
rem  Settings (ohsnap.ini) and logs already in dist are kept.
rem  Image formats: PNG and BMP are built into Qt, qjpeg adds JPEG; the
rem  GIF and ICO plugins are left out, ohsnap never reads or writes those.
rem =====================================================
setlocal
cd /d %~dp0

call "%~dp0build.bat"
if errorlevel 1 exit /b 1

set "BUILD_DIR=%~dp0build"
set "DIST_DIR=%~dp0dist"
set "STAGE_DIR=%~dp0dist-staging"
call "%~dp0scripts\load-qt-env.bat"
if errorlevel 1 exit /b 1

"%QT_ROOT%\bin\ctest.exe" --test-dir "%BUILD_DIR%" --output-on-failure
if errorlevel 1 (
    echo [ERROR] Automated tests failed; dist was not updated.
    exit /b 1
)

if exist "%STAGE_DIR%" rmdir /s /q "%STAGE_DIR%"
mkdir "%STAGE_DIR%"
if errorlevel 1 (
    echo [ERROR] Cannot create the staging directory.
    exit /b 1
)

copy /y "%BUILD_DIR%\ohsnap.exe" "%STAGE_DIR%\ohsnap.exe" >nul
if errorlevel 1 (
    echo [ERROR] Cannot stage ohsnap.exe.
    exit /b 1
)

"%QT_ROOT%\bin\windeployqt.exe" ^
    --release ^
    --no-translations ^
    --skip-plugin-types generic,networkinformation,tls ^
    --exclude-plugins qgif,qico ^
    --no-system-d3d-compiler ^
    --no-system-dxc-compiler ^
    --compiler-runtime ^
    "%STAGE_DIR%\ohsnap.exe"
if errorlevel 1 (
    echo [ERROR] Qt deployment failed
    exit /b 1
)

if not exist "%DIST_DIR%" mkdir "%DIST_DIR%"
rem Update runtime files only. A user's saved screenshots may also be in dist.
robocopy "%STAGE_DIR%" "%DIST_DIR%" /E /R:1 /W:1 /NFL /NDL /NJH /NJS /NP /XF ohsnap.ini ohsnap.log
if %ERRORLEVEL% GEQ 8 (
    echo [ERROR] Cannot update dist. Exit ohsnap from the system tray, then run deploy.bat again.
    exit /b 1
)
rmdir /s /q "%STAGE_DIR%"

echo.
echo Deploy OK: %DIST_DIR%\ohsnap.exe
exit /b 0
