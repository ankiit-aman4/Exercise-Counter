@echo off
echo ============================================================
echo          Exercise Counter - Build Script (MSVC)
echo ============================================================
echo.

:: Check if cl.exe is available
where cl >nul 2>nul
if %ERRORLEVEL% NEQ 0 (
    echo  ERROR: MSVC compiler ^(cl.exe^) not found in PATH.
    echo.
    echo  Please run this script from one of the following:
    echo    - "Developer Command Prompt for Visual Studio"
    echo    - "x64 Native Tools Command Prompt for VS"
    echo.
    echo  Find it in: Start Menu ^> Visual Studio ^> Developer Tools
    echo.
    pause
    exit /b 1
)

echo  Compiling main.cpp ...
echo.

cl /nologo /EHsc /O2 /W3 /DUNICODE /D_UNICODE main.cpp ^
   /Fe:ExerciseCounter.exe ^
   /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib ole32.lib

if %ERRORLEVEL% EQU 0 (
    echo.
    echo ============================================================
    echo   BUILD SUCCESSFUL!
    echo   Output: ExerciseCounter.exe
    echo ============================================================
    echo.
    :: Clean up intermediate files
    if exist main.obj del main.obj
) else (
    echo.
    echo  BUILD FAILED - check the errors above.
)

pause
