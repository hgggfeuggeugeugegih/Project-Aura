@echo off
title Aura Launcher - Auto Updater
echo.
echo  ================================
echo   AURA LAUNCHER - AUTO UPDATER
echo  ================================
echo.

set LAUNCHER_EXE=AuraLauncher.exe
set UPDATE_URL=https://auralauncher-aura.up.railway.app/download/AuraLauncher.exe
set VERSION_URL=https://auralauncher-aura.up.railway.app/version
set LOCAL_VERSION_FILE=version.txt
set TEMP_EXE=AuraLauncher_new.exe

:: Read local version
set LOCAL_VER=0.0.0
if exist "%LOCAL_VERSION_FILE%" set /p LOCAL_VER=<"%LOCAL_VERSION_FILE%"

echo  Current version: %LOCAL_VER%
echo  Checking for updates...
echo.

:: Fetch remote version using PowerShell
for /f "delims=" %%i in ('powershell -NoProfile -Command "try { (Invoke-WebRequest -Uri '%VERSION_URL%' -UseBasicParsing -TimeoutSec 5).Content.Trim() } catch { '0.0.0' }"') do set REMOTE_VER=%%i

echo  Latest version:  %REMOTE_VER%
echo.

if "%LOCAL_VER%"=="%REMOTE_VER%" (
    echo  [OK] You are up to date.
    echo.
    goto LAUNCH
)

echo  [UPDATE] New version available: %REMOTE_VER%
echo  Downloading update...
echo.

powershell -NoProfile -Command "Invoke-WebRequest -Uri '%UPDATE_URL%' -OutFile '%TEMP_EXE%' -UseBasicParsing"

if not exist "%TEMP_EXE%" (
    echo  [ERROR] Download failed. Launching current version.
    goto LAUNCH
)

:: Kill running launcher if open
taskkill /f /im "%LAUNCHER_EXE%" >nul 2>&1
timeout /t 1 >nul

:: Replace exe
move /y "%TEMP_EXE%" "%LAUNCHER_EXE%" >nul

:: Save new version
echo %REMOTE_VER%>"%LOCAL_VERSION_FILE%"

echo  [OK] Updated to version %REMOTE_VER%
echo.

:LAUNCH
echo  Starting Aura Launcher...
start "" "%LAUNCHER_EXE%"
exit
