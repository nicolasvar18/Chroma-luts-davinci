@echo off
setlocal enabledelayedexpansion

echo =========================================================================
echo               CHROMA PRO - INSTALADOR PARA DAVINCI RESOLVE
echo =========================================================================
echo.

set "SCRIPT_DIR=%~dp0"
set "BASE_DIR=%SCRIPT_DIR%.."
set "RESOLVE_LUT_DIR=%APPDATA%\Blackmagic Design\DaVinci Resolve\Support\LUT"
set "RESOLVE_SCRIPTS_COLOR=%APPDATA%\Blackmagic Design\DaVinci Resolve\Support\Fusion\Scripts\Color"
set "RESOLVE_SCRIPTS_UTIL=%APPDATA%\Blackmagic Design\DaVinci Resolve\Support\Fusion\Scripts\Utility"
set "OFX_SYSTEM_DIR=C:\Program Files\Common Files\OFX\Plugins"

echo [*] Configurando directorios de instalacion en DaVinci Resolve...
echo.

REM 1. Instalar coleccion completa de LUTs y DCTL (Acceso Inmediato en DaVinci Resolve)
if not exist "%RESOLVE_LUT_DIR%" (
    mkdir "%RESOLVE_LUT_DIR%" 2>nul
)

set "TARGET_CHROMA_DIR=%RESOLVE_LUT_DIR%\ChromaPro"
echo [+] Instalando 51 Conversion LUTs (Apple iPhone Log, Sony, Canon, ARRI, RED, etc.)...
echo [+] Instalando 65 Creative LUTs (Commercial, Ethereal Green, Cinema Warm...)...
echo [+] Instalando 16 Movie References + 13 Finishing Profiles...

if exist "%BASE_DIR%\dist\DaVinci_Resolve_Pack\LUT\ChromaPro" (
    xcopy /E /I /Y /Q "%BASE_DIR%\dist\DaVinci_Resolve_Pack\LUT\ChromaPro" "%TARGET_CHROMA_DIR%" >nul
    echo [OK] LUTs instalados exitosamente en:
    echo      "%TARGET_CHROMA_DIR%"
) else (
    echo [!] No se encontro dist\DaVinci_Resolve_Pack. Generando recursos...
    python "%BASE_DIR%\tools\package_bundle.py"
    xcopy /E /I /Y /Q "%BASE_DIR%\dist\DaVinci_Resolve_Pack\LUT\ChromaPro" "%TARGET_CHROMA_DIR%" >nul
)

REM 2. Instalar Chroma_Pro.dctl (Aceleracion GPU en tiempo real nativa)
if exist "%BASE_DIR%\dctl\Chroma_Pro.dctl" (
    copy /Y "%BASE_DIR%\dctl\Chroma_Pro.dctl" "%RESOLVE_LUT_DIR%\Chroma_Pro.dctl" >nul
    echo [OK] Plugin DCTL con aceleracion GPU instalado en:
    echo      "%RESOLVE_LUT_DIR%\Chroma_Pro.dctl"
)

REM 2b. Instalar Script de Flujo Multicapa ChromaPro_Studio_Workflow.py
set "WORKFLOW_SRC=%BASE_DIR%\tools\ChromaPro_Studio_Workflow.py"
if not exist "%WORKFLOW_SRC%" set "WORKFLOW_SRC=%BASE_DIR%\dist\DaVinci_Resolve_Pack\Scripts\ChromaPro_Studio_Workflow.py"
if exist "%WORKFLOW_SRC%" (
    mkdir "%RESOLVE_SCRIPTS_COLOR%" 2>nul
    mkdir "%RESOLVE_SCRIPTS_UTIL%" 2>nul
    copy /Y "%WORKFLOW_SRC%" "%RESOLVE_SCRIPTS_COLOR%\ChromaPro_Studio_Workflow.py" >nul
    copy /Y "%WORKFLOW_SRC%" "%RESOLVE_SCRIPTS_UTIL%\ChromaPro_Studio_Workflow.py" >nul
    echo [OK] ChromaPro Studio Workflow instalado en Scripts\Color y Scripts\Utility
)

REM 3. Intentar instalar OpenFX Bundle a nivel de sistema si existen permisos
if exist "%BASE_DIR%\dist\ChromaPro.ofx.bundle" (
    if not exist "%OFX_SYSTEM_DIR%" (
        mkdir "%OFX_SYSTEM_DIR%" 2>nul
    )
    xcopy /E /I /Y /Q "%BASE_DIR%\dist\ChromaPro.ofx.bundle" "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle" 2>nul
    if !errorlevel! equ 0 (
        echo [OK] Bundle OpenFX instalado en: "%OFX_SYSTEM_DIR%\ChromaPro.ofx.bundle"
    ) else (
        echo [i] Para registrar el plugin OpenFX en la libreria de efectos del sistema, ejecute este instalador como Administrador.
    )
)

echo.
echo =========================================================================
echo                   INSTALACION COMPLETADA CON EXITO
echo =========================================================================
echo.
echo Como usar Chroma Pro en DaVinci Resolve:
echo 1. Abre DaVinci Resolve y ve a Project Settings -> Color Management -> "Update Lists".
echo 2. En la pagina Color (Color Page), crea un nodo en tu clip (iPhone Apple Log, Sony, etc.).
echo 3. Haz clic derecho en el nodo -> DCTL -> Selecciona "Chroma_Pro".
echo    o bien ve al panel LUTs -> Carpeta "ChromaPro" para aplicar directamente cualquier LUT.
echo 4. En el panel de control del nodo tendras todos los sliders: Conversion, Look, Basic Adjustments,
echo    Black & White Point, Skin Tones, Film Grain y Halacion!
echo.
pause
