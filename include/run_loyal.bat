@echo off
::color 0A
title Loyal Server

echo 警告：当前脚本会导致服务无法运行！目前已弃用

:: 自动注入 VS 环境变量 (注意替换成你自己的真实路径)
:: call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

:: 运行你的服务器
:: .\loyal.exe run app.loyal

pause