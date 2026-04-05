@echo off
echo Building OG Fortnite Launcher...

where cl >nul 2>&1
if %errorlevel% neq 0 (
    echo MSVC not found. Trying to find Visual Studio...
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath 2^>nul`) do (
        call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    )
)

where cl >nul 2>&1
if %errorlevel% neq 0 (
    echo.
    echo ERROR: MSVC compiler not found.
    echo Please run this from a Visual Studio Developer Command Prompt.
    echo Or install Visual Studio with C++ Desktop workload.
    pause
    exit /b 1
)

cl /nologo /W3 /O2 /EHsc ^
    launcher.cpp ^
    /Fe:OGLauncher.exe ^
    /link ^
    gdiplus.lib ^
    msimg32.lib ^
    user32.lib ^
    gdi32.lib ^
    /SUBSYSTEM:WINDOWS ^
    /ENTRY:WinMainCRTStartup

if %errorlevel% equ 0 (
    echo.
    echo Build successful! Run OGLauncher.exe
) else (
    echo.
    echo Build failed.
)
pause
 