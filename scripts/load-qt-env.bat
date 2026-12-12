@echo off
rem Load the Qt/MinGW environment without changing the global Windows PATH.
rem
rem Resolution order:
rem   1. Existing QT_ROOT and MINGW_ROOT environment variables
rem   2. A qt-env.bat specified by OHSNAP_QT_ENV
rem   3. The shared toolchain used by this workspace

if defined QT_ROOT if defined MINGW_ROOT goto verify

if defined OHSNAP_QT_ENV (
    if not exist "%OHSNAP_QT_ENV%" (
        echo [ERROR] OHSNAP_QT_ENV does not exist:
        echo         %OHSNAP_QT_ENV%
        exit /b 1
    )
    call "%OHSNAP_QT_ENV%"
    if errorlevel 1 exit /b 1
    goto verify
)

set "DEFAULT_QT_ENV=%~dp0..\..\_toolchains\Qt-6.11.1-MinGW13\qt-env.bat"
if exist "%DEFAULT_QT_ENV%" (
    call "%DEFAULT_QT_ENV%"
    if errorlevel 1 exit /b 1
    goto verify
)

echo [ERROR] A compatible Qt 6 and MinGW environment was not found.
echo.
echo Set QT_ROOT and MINGW_ROOT before running this script, or point
echo OHSNAP_QT_ENV to a local qt-env.bat file. Example:
echo.
echo   set "OHSNAP_QT_ENV=path\to\qt-env.bat"
echo   build.bat
exit /b 1

:verify
if not exist "%QT_ROOT%\bin\Qt6Core.dll" (
    echo [ERROR] QT_ROOT is not a compatible Qt installation:
    echo         %QT_ROOT%
    exit /b 1
)

if not exist "%MINGW_ROOT%\bin\g++.exe" (
    echo [ERROR] MINGW_ROOT is not a compatible MinGW installation:
    echo         %MINGW_ROOT%
    exit /b 1
)

rem Explicit QT_ROOT/MINGW_ROOT must also prepare runtime DLL lookup.
set "PATH=%MINGW_ROOT%\bin;%QT_ROOT%\bin;%PATH%"
exit /b 0
