@echo off
::color 0A
title Loyal 垃圾清理器

echo ===================================================
echo         Creative Gears - Loyal Cleaner
echo ===================================================
echo.

taskkill /F /IM loyal.exe >nul 2>&1

echo [INFO] 正在物理超度 Bin 编译产物目录...

if exist Bin (
    rd /s /q Bin
    echo [+] 已彻底删除: Bin 文件夹及所有 DLL/Cpp/Obj
) else (
    echo [-] Bin 文件夹本来就很干净。
)

echo.
echo ===================================================
echo [SUCCESS] 垃圾清理完毕！源码目录已恢复纯洁。
echo ===================================================
echo.
pause