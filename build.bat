@echo off
setlocal EnableDelayedExpansion

echo ============================================
echo  ScreenCast Build ^& Installer
echo ============================================
echo.

:: ---- Paths — edit these if yours differ ----
set QT_DIR=C:\Qt\6.8.0\msvc2022_64
set FFMPEG_DIR=C:\ffmpeg
:: --------------------------------------------

set BUILD_DIR=%~dp0build

echo [1/4] Configuring CMake...
cmake -B "%BUILD_DIR%" ^
      -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH="%QT_DIR%" ^
      -DFFMPEG_DIR="%FFMPEG_DIR%"
if errorlevel 1 ( echo CMake configure FAILED & pause & exit /b 1 )

echo.
echo [2/4] Building Release...
cmake --build "%BUILD_DIR%" --config Release --parallel
if errorlevel 1 ( echo Build FAILED & pause & exit /b 1 )

echo.
echo [3/4] Running windeployqt...
"%QT_DIR%\bin\windeployqt.exe" ^
    --release ^
    --no-translations ^
    --no-opengl-sw ^
    "%BUILD_DIR%\Release\ScreenMirror.exe"
if errorlevel 1 ( echo windeployqt FAILED & pause & exit /b 1 )

echo.
echo [4/4] Building NSIS installer...
where makensis >nul 2>&1
if errorlevel 1 (
    echo WARNING: makensis not found in PATH.
    echo Install NSIS from https://nsis.sourceforge.io and re-run this script.
    echo Skipping installer step.
) else (
    makensis "%~dp0installer.nsi"
    if errorlevel 1 ( echo NSIS build FAILED & pause & exit /b 1 )
    echo.
    echo Installer created: ScreenCast-1.1.0-Setup.exe
)

echo.
echo ============================================
echo  Done!
echo ============================================
pause
