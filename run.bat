@echo off
if not exist "bin\DirectXGUI.exe" (
    echo [*] Binaries not found. Building project...
    call build.bat
)
echo [*] Launching DirectX 11 Table Viewer GUI...
start "" "bin\DirectXGUI.exe"
