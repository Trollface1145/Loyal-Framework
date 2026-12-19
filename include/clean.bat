@echo off
chcp 65001 >nul
::color 0A
title Loyal À¬»øÇåÀíÆ÷

echo ===================================================
echo         Creative Gears - Loyal Cleaner
echo ===================================================
echo.

taskkill /F /IM loyal.exe >nul 2>&1

echo [INFO] Cleaning up the Bin build output directory...

if exist Bin (
    rd /s /q Bin
    echo [+] Completely deleted: Bin folder and all DLL/Cpp/Obj files
) else (
    echo [-] The Bin folder is already pretty clean.
)

echo.
echo ===================================================
echo [SUCCESS] Trash cleanup complete! The source code directory has been restored to its original state.
echo ===================================================
echo.
pause