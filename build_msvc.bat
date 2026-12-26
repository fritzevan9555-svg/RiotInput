@echo off
REM Build with MSVC. Run from an "x64 Native Tools Command Prompt for VS 2022".
REM /SUBSYSTEM:WINDOWS  -> GUI app: no console window, double-click to run
REM /ENTRY:wWinMain...  -> the source defines wWinMain (wide), not ANSI WinMain;
REM                          without this the default WinMainCRTStartup fails to
REM                          link (LNK2019: unresolved WinMain).
REM /Gy + /OPT          -> dead-code strip: smallest binary, fewest artifacts
cl /nologo /O2 /W3 /MT /Gy src\main.cpp /Fe:"Razer Synapse.exe" /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup /OPT:REF,ICF user32.lib gdi32.lib
if %errorlevel%==0 (
    echo.
    echo Build OK: Razer Synapse.exe  ^(double-click to run^)
) else (
    echo Build FAILED.
)