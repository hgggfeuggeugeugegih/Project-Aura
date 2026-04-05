@echo off
title Aura OG - Server
color 0A
echo.
echo  ╔══════════════════════════════════════╗
echo  ║   AURA OG FORTNITE - SERVER SETUP   ║
echo  ╚══════════════════════════════════════╝
echo.

:: ── Check Node.js ────────────────────────────────────────────────────────────
where node >nul 2>&1
if %errorlevel% neq 0 (
    echo  [ERROR] Node.js is not installed.
    echo.
    echo  Download it from: https://nodejs.org
    echo  Install the LTS version, then re-run this script.
    echo.
    pause
    exit /b 1
)

for /f "tokens=*" %%v in ('node -v') do set NODE_VER=%%v
echo  [OK] Node.js %NODE_VER% found
echo.

:: ── Install dependencies ──────────────────────────────────────────────────────
echo  Installing dependencies...
pushd OGLauncher\server
call npm install --silent
if %errorlevel% neq 0 (
    echo  [ERROR] npm install failed.
    popd
    pause
    exit /b 1
)
popd
echo  [OK] Dependencies ready
echo.

:: ── Copy AuraLauncher.exe into dist/ for download endpoint ───────────────────
if exist "OGLauncher\AuraLauncher.exe" (
    if not exist "OGLauncher\server\dist" mkdir "OGLauncher\server\dist"
    copy /y "OGLauncher\AuraLauncher.exe" "OGLauncher\server\dist\AuraLauncher.exe" >nul
    echo  [OK] AuraLauncher.exe copied to server/dist/ for download endpoint
) else (
    echo  [WARN] OGLauncher\AuraLauncher.exe not found.
    echo         Build it first with build.bat, then re-run this script.
    echo         The /download endpoint will return 404 until the exe is present.
)
echo.

:: ── Detect local IP ───────────────────────────────────────────────────────────
for /f "tokens=2 delims=:" %%a in ('ipconfig ^| findstr /i "IPv4"') do (
    set LOCAL_IP=%%a
    goto :got_ip
)
:got_ip
set LOCAL_IP=%LOCAL_IP: =%

:: ── Pick port (default 3000, override with PORT env var) ─────────────────────
if "%PORT%"=="" set PORT=3000

echo  ════════════════════════════════════════
echo   Server starting on port %PORT%
echo  ════════════════════════════════════════
echo.
echo   Dashboard:   http://localhost:%PORT%
echo   Local LAN:   http://%LOCAL_IP%:%PORT%
echo.
echo   API endpoints:
echo     GET  /players
echo     GET  /friends
echo     GET  /updates
echo     GET  /version
echo     POST /bot
echo     GET  /download/AuraLauncher.exe
echo.
echo   Press Ctrl+C to stop the server.
echo  ════════════════════════════════════════
echo.

:: ── Open dashboard in browser after 2s ───────────────────────────────────────
start /b cmd /c "timeout /t 2 >nul && start http://localhost:%PORT%"

:: ── Start server ─────────────────────────────────────────────────────────────
pushd OGLauncher\server
node server.js
popd

echo.
echo  Server stopped.
pause
