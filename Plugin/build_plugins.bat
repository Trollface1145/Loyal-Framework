@echo off
rem Build the example plugins for BOTH architectures:
rem   Plugin\<name>.dll      -> x64
rem   Plugin\<name>_x86.dll  -> x86
rem The host picks the build that matches its own bitness, so a 32-bit
rem Loyal.exe and a 64-bit Loyal.exe can share the same Plugin folder.
setlocal
set "ROOT=%~dp0.."
pushd "%ROOT%" || exit /b 1

if not exist "Plugin\build" mkdir "Plugin\build"

set "VC64=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set "VC32=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat"

echo [Plugin] Building x64 set: middleware.dll, debugger.dll, devpanel.dll
if exist "%VC64%" call "%VC64%" >nul
cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT "Plugin\middleware\middleware.cpp" /Fo"Plugin\build\\" /Fe"Plugin\middleware.dll"
if errorlevel 1 goto :fail
cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT "Plugin\debugger\debugger.cpp" /Fo"Plugin\build\\" /Fe"Plugin\debugger.dll"
if errorlevel 1 goto :fail
cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT "Plugin\devpanel\devpanel.cpp" /Fo"Plugin\build\\" /Fe"Plugin\devpanel.dll"
if errorlevel 1 goto :fail

echo [Plugin] Building x86 set: middleware_x86.dll, debugger_x86.dll, devpanel_x86.dll
if exist "%VC32%" (
    call "%VC32%" >nul
    cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT "Plugin\middleware\middleware.cpp" /Fo"Plugin\build\\" /Fe"Plugin\middleware_x86.dll"
    if errorlevel 1 goto :fail
    cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT "Plugin\debugger\debugger.cpp" /Fo"Plugin\build\\" /Fe"Plugin\debugger_x86.dll"
    if errorlevel 1 goto :fail
    cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT "Plugin\devpanel\devpanel.cpp" /Fo"Plugin\build\\" /Fe"Plugin\devpanel_x86.dll"
    if errorlevel 1 goto :fail
) else (
    echo [Plugin] vcvars32.bat not found, skipped the x86 set
)

echo [Plugin] Done. Plugin folder now holds both x64 and x86 builds.
echo [Plugin] DevPanel GUI: http://127.0.0.1:8140/   (set LOYAL_DEVPANEL_PORT to change)
popd
exit /b 0

:fail
echo [Plugin] Build failed.
popd
exit /b 1
