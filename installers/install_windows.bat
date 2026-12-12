@echo off
setlocal enabledelayedexpansion

echo =========================================================================
echo               CHROMA PRO - INSTALADOR PARA DAVINCI RESOLVE
echo =========================================================================
echo.

set "SCRIPT_DIR=%~dp0"
set "BASE_DIR=%SCRIPT_DIR%.."
set "RESOLVE_LUT_DIR=%PROGRAMDATA%\Blackmagic Design\DaVinci Resolve\Support\LUT"
set "RESOLVE_SUPPORT_PD=%PROGRAMDATA%\Blackmagic Design\DaVinci Resolve\Support"
set "RESOLVE_SUPPORT_AD=%APPDATA%\Blackmagic Design\DaVinci Resolve\Support"
set "RESOLVE_SCRIPTS_COLOR_PD=%PROGRAMDATA%\Blackmagic Design\DaVinci Resolve\Fusion\Scripts\Color"
set "RESOLVE_SCRIPTS_UTIL_PD=%PROGRAMDATA%\Blackmagic Design\DaVinci Resolve\Fusion\Scripts\Utility"
set "RESOLVE_SCRIPTS_COLOR_AD=%APPDATA%\Blackmagic Design\DaVinci Resolve\Support\Fusion\Scripts\Color"
set "RESOLVE_SCRIPTS_UTIL_AD=%APPDATA%\Blackmagic Design\DaVinci Resolve\Support\Fusion\Scripts\Utility"
set "OFX_SYSTEM_DIR=%ProgramFiles%\Common Files\OFX\Plugins"

net session >nul 2>&1
if !errorlevel! neq 0 (
    echo [ERROR] Este instalador requiere permisos de Administrador para copiar
    echo         el plugin OpenFX en "%OFX_SYSTEM_DIR%" y los LUTs en "%PROGRAMDATA%".
    echo.
    echo         Haz clic derecho sobre install_windows.bat y elige "Ejecutar como administrador".
    echo.
    pause
    exit /b 1
)

echo [*] Configurando directorios de instalacion en DaVinci Resolve...
echo.

if not exist "%RESOLVE_LUT_DIR%" (
    mkdir "%RESOLVE_LUT_DIR%" 2>nul
)

set "TARGET_CHROMA_DIR=%RESOLVE_LUT_DIR%\ChromaPro"
echo [+] Instalando 51 Conversion LUTs, 65 Creative, 16 Movie References y 13 Finishing...

if exist "%BASE_DIR%\dist\DaVinci_Resolve_Pack\LUT\ChromaPro" (
    xcopy /E /I /Y /Q "%BASE_DIR%\dist\DaVinci_Resolve_Pack\LUT\ChromaPro" "%TARGET_CHROMA_DIR%" >nul
    echo [OK] LUTs instalados exitosamente en: "%TARGET_CHROMA_DIR%"
) else (
    echo [!] No se encontro dist\DaVinci_Resolve_Pack. Generando recursos...
    python "%BASE_DIR%\tools\package_bundle.py"
    xcopy /E /I /Y /Q "%BASE_DIR%\dist\DaVinci_Resolve_Pack\LUT\ChromaPro" "%TARGET_CHROMA_DIR%" >nul
)

if exist "%BASE_DIR%\dctl\Chroma_Pro.dctl" (
    copy /Y "%BASE_DIR%\dctl\Chroma_Pro.dctl" "%RESOLVE_LUT_DIR%\Chroma_Pro.dctl" >nul
    echo [OK] Plugin DCTL con aceleracion GPU instalado en: "%RESOLVE_LUT_DIR%\Chroma_Pro.dctl"
)

set "WORKFLOW_SRC=%BASE_DIR%\tools\ChromaPro_Studio_Workflow.py"
if not exist "%WORKFLOW_SRC%" set "WORKFLOW_SRC=%BASE_DIR%\dist\DaVinci_Resolve_Pack\Scripts\ChromaPro_Studio_Workflow.py"
if exist "%WORKFLOW_SRC%" (
    mkdir "%RESOLVE_SCRIPTS_COLOR_PD%" 2>nul
    mkdir "%RESOLVE_SCRIPTS_UTIL_PD%" 2>nul
    mkdir "%RESOLVE_SCRIPTS_COLOR_AD%" 2>nul
    mkdir "%RESOLVE_SCRIPTS_UTIL_AD%" 2>nul
    copy /Y "%WORKFLOW_SRC%" "%RESOLVE_SCRIPTS_COLOR_PD%\ChromaPro_Studio_Workflow.py" >nul
    copy /Y "%WORKFLOW_SRC%" "%RESOLVE_SCRIPTS_UTIL_PD%\ChromaPro_Studio_Workflow.py" >nul
    copy /Y "%WORKFLOW_SRC%" "%RESOLVE_SCRIPTS_COLOR_AD%\ChromaPro_Studio_Workflow.py" >nul
    copy /Y "%WORKFLOW_SRC%" "%RESOLVE_SCRIPTS_UTIL_AD%\ChromaPro_Studio_Workflow.py" >nul
    echo [OK] ChromaPro Studio Workflow instalado en Scripts\Color y Scripts\Utility
)

if exist "%BASE_DIR%\dist\ChromaPro.ofx.bundle\Contents\Win64\ChromaPro.ofx" (
    if not exist "%OFX_SYSTEM_DIR%" (
        mkdir "%OFX_SYSTEM_DIR%" 2>nul
    )
    if exist "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle" (
        rmdir /S /Q "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle"
    )
    xcopy /E /I /Y /Q "%BASE_DIR%\dist\ChromaPro.ofx.bundle" "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle" >nul
    if exist "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle\Contents\Win64\ChromaPro.ofx" (
        echo [OK] Bundle OpenFX instalado en: "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle"
        if exist "%RESOLVE_SUPPORT_PD%\OFXPluginCache.xml" del /F /Q "%RESOLVE_SUPPORT_PD%\OFXPluginCache.xml" >nul 2>&1
        if exist "%RESOLVE_SUPPORT_PD%\OFXPluginCacheV2.xml" del /F /Q "%RESOLVE_SUPPORT_PD%\OFXPluginCacheV2.xml" >nul 2>&1
        if exist "%RESOLVE_SUPPORT_AD%\OFXPluginCache.xml" del /F /Q "%RESOLVE_SUPPORT_AD%\OFXPluginCache.xml" >nul 2>&1
        if exist "%RESOLVE_SUPPORT_AD%\OFXPluginCacheV2.xml" del /F /Q "%RESOLVE_SUPPORT_AD%\OFXPluginCacheV2.xml" >nul 2>&1
    ) else (
        echo [ERROR] Fallo la copia del plugin OpenFX. Cierra DaVinci Resolve e intentalo de nuevo.
        pause
        exit /b 1
    )
) else (
    echo [ERROR] No se encontro dist\ChromaPro.ofx.bundle\Contents\Win64\ChromaPro.ofx
    pause
    exit /b 1
)

echo.
echo =========================================================================
echo                   INSTALACION COMPLETADA CON EXITO
echo =========================================================================
echo.
echo Como usar Chroma Pro en DaVinci Resolve:
echo 1. Reinicia DaVinci Resolve por completo.
echo 2. Plugin OpenFX: Color -> Effects -> OpenFX -> Filters -> Color -> Chroma Pro.
echo 3. LUTs y DCTL: Project Settings -> Color Management -> "Update Lists".
echo    Luego haz clic derecho en un nodo -> LUTs -> "ChromaPro" o DCTL -> "Chroma_Pro".
echo.
pause
