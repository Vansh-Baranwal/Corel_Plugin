@echo off
setlocal enabledelayedexpansion

set "VCVARS_DIR=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build"
if not exist "%VCVARS_DIR%\vcvars64.bat" (
    echo ERROR: Visual Studio VC build scripts not found at "%VCVARS_DIR%"
    exit /b 1
)

if not exist build\x64 mkdir build\x64
if not exist build\x86 mkdir build\x86
if not exist build\test mkdir build\test
if not exist dist\x64 mkdir dist\x64
if not exist dist\x86 mkdir dist\x86

set "SRCS=src\plugin_main.cpp src\outline_tool_state.cpp src\boundary_engine.cpp src\outline_dialog.cpp"
set "LIBS=ole32.lib oleaut32.lib user32.lib gdi32.lib gdiplus.lib comctl32.lib"
set "CFLAGS=/nologo /std:c++17 /O2 /W4 /EHsc /MT /DUNICODE /D_UNICODE"

echo === Building x64 CPG plugin ===
cmd /c "call "%VCVARS_DIR%\vcvars64.bat" >nul && cl %CFLAGS% /LD %SRCS% /Fe:dist\x64\ShapeOutlinePlugin.cpg /Fo:build\x64\ /link /DEF:src\plugin.def %LIBS%"
if !errorlevel! neq 0 exit /b !errorlevel!

echo === Building x86 CPG plugin ===
cmd /c "call "%VCVARS_DIR%\vcvarsamd64_x86.bat" >nul && cl %CFLAGS% /LD %SRCS% /Fe:dist\x86\ShapeOutlinePlugin.cpg /Fo:build\x86\ /link /DEF:src\plugin.def %LIBS%"
if !errorlevel! neq 0 exit /b !errorlevel!

echo === Building and running C++ unit and host tests ===
cmd /c "call "%VCVARS_DIR%\vcvars64.bat" >nul && cl %CFLAGS% tests\test_geometry.cpp /Fe:build\test_geometry.exe /Fo:build\test\"
if !errorlevel! neq 0 exit /b !errorlevel!

cmd /c "call "%VCVARS_DIR%\vcvars64.bat" >nul && cl %CFLAGS% tests\test_plugin_host.cpp src\boundary_engine.cpp /Fe:build\test_plugin_host.exe /Fo:build\test\ /link ole32.lib oleaut32.lib gdiplus.lib"
if !errorlevel! neq 0 exit /b !errorlevel!

build\test_geometry.exe
if !errorlevel! neq 0 exit /b !errorlevel!

build\test_plugin_host.exe
if !errorlevel! neq 0 exit /b !errorlevel!

echo === Build and all C++ tests succeeded ===
