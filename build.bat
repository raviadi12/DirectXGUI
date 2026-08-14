@echo off
setlocal

echo ===================================================
echo  DirectX 11 Table Viewer + 3D Graph + Socket DB
echo ===================================================

where cl >nul 2>nul
if %errorlevel% neq 0 (
    echo [*] Setting up MSVC 64-bit build environment...
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
)

where cl >nul 2>nul
if %errorlevel% neq 0 (
    echo [ERROR] cl.exe compiler not found. Please verify Visual Studio C++ toolchain.
    exit /b 1
)

if not exist bin mkdir bin

taskkill /f /im db_server.exe /im DirectXGUI.exe >nul 2>nul

echo [*] Compiling Real-Time Database Engine [db_server.exe]...
cl.exe /nologo /O2 /W3 /std:c++17 /EHsc /utf-8 /DUNICODE /D_UNICODE ^
    src\db_server.cpp ^
    /Fe:bin\db_server.exe ^
    /Fo:bin\ ^
    /link ws2_32.lib user32.lib

if %errorlevel% neq 0 (
    echo [ERROR] db_server.exe build failed!
    exit /b 1
)

echo [*] Compiling DirectX 11 GUI + 3D Graph + GPU Sorter + GPU Generator + GPU Search [DirectXGUI.exe]...
cl.exe /nologo /O2 /W3 /std:c++17 /EHsc /utf-8 /DUNICODE /D_UNICODE ^
    /I third_party\imgui /I src ^
    src\main.cpp src\TableData.cpp src\SocketClient.cpp src\GraphRenderer.cpp src\GpuSorter.cpp src\GpuDataGen.cpp src\GpuSearch.cpp src\AsyncCsvLoader.cpp ^
    third_party\imgui\imgui.cpp ^
    third_party\imgui\imgui_draw.cpp ^
    third_party\imgui\imgui_tables.cpp ^
    third_party\imgui\imgui_widgets.cpp ^
    third_party\imgui\imgui_impl_win32.cpp ^
    third_party\imgui\imgui_impl_dx11.cpp ^
    /Fe:bin\DirectXGUI.exe ^
    /Fo:bin\ ^
    /link /SUBSYSTEM:WINDOWS /ENTRY:WinMainCRTStartup ^
    d3d11.lib dxgi.lib d3dcompiler.lib dwmapi.lib user32.lib gdi32.lib shell32.lib ws2_32.lib comdlg32.lib

if %errorlevel% equ 0 (
    echo ===================================================
    echo  [SUCCESS] All components built successfully!
    echo    1. bin\db_server.exe
    echo    2. bin\DirectXGUI.exe
    echo ===================================================
) else (
    echo [ERROR] DirectXGUI.exe build failed!
    exit /b 1
)
