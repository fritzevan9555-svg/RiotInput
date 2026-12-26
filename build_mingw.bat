@echo off
REM Build with MinGW-w64 (must be on PATH).
REM -mwindows -> GUI app: no console window, double-click to run
REM -static   -> no runtime DLLs: the exe runs standalone
x86_64-w64-mingw32-g++ -O2 -s -static -municode -mwindows src\main.cpp -o "Razer Synapse.exe" -luser32 -lgdi32
if %errorlevel%==0 (
    echo.
    echo Build OK: Razer Synapse.exe  ^(double-click to run^)
) else (
    echo Build FAILED.
)