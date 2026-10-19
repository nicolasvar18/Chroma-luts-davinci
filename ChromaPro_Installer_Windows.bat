@echo off
setlocal
cd /d "%~dp0"

REM If compiled .exe exists in root or dist, launch it directly
if exist "ChromaPro_Installer.exe" (
    start "" "ChromaPro_Installer.exe"
    exit /b
)
if exist "dist\ChromaPro_Installer\ChromaPro_Installer.exe" (
    start "" "dist\ChromaPro_Installer\ChromaPro_Installer.exe"
    exit /b
)

REM Fallback to python runner
python installer_app.py
